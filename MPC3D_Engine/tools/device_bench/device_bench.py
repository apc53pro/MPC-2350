"""Offline device-cost benchmark for MPC3D games (a measuring tool, not the player).

Runs a game's real .narm (NARMCC output) as Thumb code under Unicorn with the
firmware services mocked, for a fixed number of frames with scripted keys,
and reports per frame:

  * CPU: Thumb instructions executed, split by function (NARMCC_MAP), and by
    where the code lives (SRAM vs PSRAM text), converted to time at 375 MHz
    with a simple cost model (see CpuModel);
  * host link: bytes sent to the GPU (uploads, passes, copies);
  * GPU: rendering clocks of every pass, from the Nano-20K-GPU clocked system
    model (tools/device_bench/gpu_cost.cpp), converted at the board's 58.5 MHz.

Nothing here is used by the editor or the PC player; play-in-editor stays
native. The numbers are estimates for comparing engine changes: the CPU model
does not simulate the RP2350's caches exactly.

  python tools/device_bench/device_bench.py projects/demo/build/demo.tc --frames 30 \
      --hold 1a:5:29 [--include projects/demo] [--json out.json] [--top 25]

Requires unicorn (MPC-2350_Firmware/build/mmbasic-gpu/python is added to
sys.path automatically), g++ (MSYS2) and a built Nano-20K-GPU checkout.
"""
import argparse
import bisect
import collections
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[1]
ROOT = ENGINE.parent
FIRMWARE = ROOT / "MPC-2350_Firmware"
if not FIRMWARE.is_dir():
    FIRMWARE = ROOT  # the engine is inside the firmware repository
COMPILER = ROOT / "Compiler_For_NARM" / "narmcc.exe"
sys.path.insert(0, str(ROOT / "Compiler_For_NARM" / "tools"))
import narm_image  # noqa: E402
DEFAULT_GPU = ROOT.parent / "Tang_Nano_20K_GPU" / "Nano-20K-GPU"
if not DEFAULT_GPU.is_dir():
    DEFAULT_GPU = ROOT.parents[1] / "Tang_Nano_20K_GPU" / "Nano-20K-GPU"
sys.path.insert(0, str(FIRMWARE / "build/mmbasic-gpu/python"))
sys.path.insert(0, str(FIRMWARE / "programs/mc10_narm/tests"))

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_BLOCK, UcError  # noqa: E402
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,  # noqa: E402
                               UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_SP,
                               UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_FPEXC)

CPU_HZ = 375_000_000
GPU_HZ = 58_500_000
# Effective upload rate measured on the board: demo_3d_engine9's 28 KB of encoded
# packets took 4.6 ms with DMA bursts at 18.75 MHz HCLK (GPU_CONTROL.md).
LINK_BYTES_PER_S = 28_000 / 0.0046


def encoded_size(data):
    """Bytes of a WRITE_HEAP body in the GPU's upload encoding (GPU_CONTROL.md)."""
    n = (len(data) + 3) // 4
    words = struct.unpack_from(f"<{n}I", data + bytes(4 * n - len(data)))
    size = (n + 3) // 4
    for w in words:
        s = w - (1 << 32) if w & 0x80000000 else w
        size += 0 if w == 0 else 1 if -128 <= s < 128 else 2 if -32768 <= s < 32768 else 4
    return size

TEXT, ARENA, CTX, STACK, STOP = 0x100000, 0x2000000, 0x3000000, 0x4000000, 0x3001000
FAST_TEXT, FAST_DATA = 0x20000000, 0x20040000
# Mock entry points inside the context page (each a BX LR).
CORE_API, KEY_API, MOUSE_API, FILE_API, AUDIO_API, GPU_API = (CTX + 0x100, CTX + 0x140, CTX + 0x180,
                                                              CTX + 0x1C0, CTX + 0x200, CTX + 0x240)
STUBS = CTX + 0x1C00
YIELD_FLAG = CTX + 0x1F00


def f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


def thumb_count(code):
    """Number of Thumb instructions in a basic block's bytes."""
    n = i = 0
    while i + 1 < len(code):
        hw = code[i] | code[i + 1] << 8
        i += 4 if (hw >> 11) in (0x1D, 0x1E, 0x1F) else 2
        n += 1
    return n


class FunctionMap:
    """Function names by address, from a NARMCC_MAP file and its image."""

    def __init__(self, path, image_path):
        image = narm_image.NarmImage(Path(image_path).read_bytes())
        place = narm_image.harness_placement(image)
        self.table = []
        for line in Path(path).read_text().splitlines():
            parts = line.split()
            kind = narm_image.MAP_SECTIONS.get(parts[0]) if len(parts) == 3 else None
            if kind in narm_image.CODE_SECTIONS:
                self.table.append((place[kind] + int(parts[1], 16), parts[2]))
        self.table.sort()
        self.keys = [a for a, _ in self.table]

    def lookup(self, address):
        i = bisect.bisect_right(self.keys, address) - 1
        return self.table[i][1] if i >= 0 else "?"


class Bench:
    def __init__(self, image_path, fmap, keys, frames, mouse=None):
        self.image = Path(image_path).read_bytes()
        self.fmap = fmap
        self.keys = keys              # list of (hid, from, to)
        self.frames = frames
        self.frame = 0
        self.commands = []            # GPU trace: (cmd, payload)
        self.back = 1
        self.instructions = 0
        self.fast_instructions = 0
        self.block_info = {}          # address -> (count, function, fast)
        self.per_frame = []
        self.current = collections.Counter()
        self.frame_start_instr = 0
        self.frame_start_fast = 0
        self.link_bytes = 0
        self.upload_bytes = 0
        self.random = 12345
        self.key_events = [(k, 1) for k, a, b in keys if a == 0]
        self.clock_reads = 0
        self.services = collections.Counter()
        self.done = False

    # --- loading (same layout rules as the firmware loader / player_arm.py) ---
    def load(self):
        image = self.image
        u32 = lambda o: struct.unpack_from("<I", image, o)[0]
        align = lambda n, a: (n + a - 1) & ~(a - 1)
        uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        uc.mem_map(ARENA, 0x1000000)
        uc.mem_map(CTX, 0x2000)
        uc.mem_map(STACK, 0x20000)
        self.loaded = narm_image.load_unicorn(uc, image, text=TEXT, data=ARENA, fast=FAST_DATA, code_sram=FAST_TEXT)
        uc.mem_write(STOP, b"\x70\x47")
        uc.reg_write(UC_ARM_REG_R9, ARENA)
        uc.reg_write(UC_ARM_REG_R10, CTX)
        self.uc = uc
        self.entry = self.loaded.entry
        self.install_services()

    # --- firmware service mocks ---
    def install_services(self):
        uc = self.uc
        w = lambda a, v: uc.mem_write(a, struct.pack("<I", v))
        stubs = {}
        names = ["invoke", "yield", "exit", "get_interface", "key_down", "key_poll", "key_dropped", "ps2_down",
                 "m_state", "m_poll", "m_motion", "m_cursor", "m_relative", "m_dropped",
                 "file_submit", "a_status", "a_submit", "a_active", "a_under", "a_starve", "gpu_submit"]
        for i, n in enumerate(names):
            stubs[n] = STUBS + 4 * i
            uc.mem_write(stubs[n], b"\x70\x47")
        self.stub_names = {a: n for n, a in stubs.items()}
        w(CTX + 8, CORE_API)
        w(CTX + 40, YIELD_FLAG)
        w(CTX + 52, KEY_API)
        w(CTX + 56, GPU_API)
        w(CTX + 60, AUDIO_API)
        w(CTX + 64, FILE_API)
        w(CORE_API, 32)
        w(CORE_API + 4, 1 | 22 << 16)
        w(CORE_API + 8, 0xFFFFFFFF)
        for off, n in ((16, "invoke"), (20, "yield"), (24, "exit"), (28, "get_interface")):
            w(CORE_API + off, stubs[n] | 1)
        for api, fns in ((KEY_API, ["key_down", "key_poll", "key_dropped", "ps2_down"]),
                         (MOUSE_API, ["m_state", "m_poll", "m_motion", "m_cursor", "m_relative", "m_dropped"]),
                         (FILE_API, ["file_submit"]),
                         (AUDIO_API, ["a_status", "a_submit", "a_active", "a_under", "a_starve"]),
                         (GPU_API, ["gpu_submit"])):
            w(api, 8 + 4 * len(fns))
            w(api + 4, 1 | 1 << 16 if api != GPU_API else 2)
            for i, n in enumerate(fns):
                w(api + 8 + 4 * i, stubs[n] | 1)
        uc.hook_add(UC_HOOK_CODE, self.service_hook, begin=STUBS, end=STUBS + 4 * len(names))

    def now_us(self):
        # Deterministic: 60 Hz frames, 1 us per clock read. Game logic (dt) and
        # the GPU trace then do not depend on how fast the code is.
        self.clock_reads += 1
        return self.frame * 16667 + self.clock_reads

    def key_held(self, hid):
        return any(k == hid and a <= self.frame <= b for k, a, b in self.keys)

    def service_hook(self, uc, address, _size, _data):
        name = self.stub_names[address]
        r1, r2, r3 = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
        result = 0
        self.services[name] += 1
        if name == "invoke":
            cmd, ptr, words = r1, r2, r3
            self.services[f"svc{cmd:#x}"] += 1
            if cmd == 0:
                result = 0
            elif cmd == 1:
                result = int(self.now_us() / 1000)
            elif cmd == 2:
                result = int(self.now_us())
            elif cmd == 3:
                self.random = (self.random * 1103515245 + 12345) & 0xFFFFFFFF
                result = self.random
            elif cmd == 4:
                result = 0
            elif cmd in (6, 7):
                (bits,) = struct.unpack("<I", bytes(uc.mem_read(ptr, 4)))
                value = struct.unpack("<f", struct.pack("<I", bits))[0]
                out = f32(math.sin(value) if cmd == 6 else math.cos(value))
                result = struct.unpack("<I", struct.pack("<f", out))[0]
            elif cmd == 9:
                result = 1
            elif cmd == 0xC:
                result = 0
            elif cmd == 0x11:
                result = -5
            elif cmd == 0x12:
                import native_numeric_probe
                result = native_numeric_probe.invoke(uc, ptr, words)
            else:
                result = -1
        elif name == "get_interface":
            result = {0x100: KEY_API, 0x101: MOUSE_API, 0x300: FILE_API, 0x700: AUDIO_API, 0x500: GPU_API}.get(r1, 0)
        elif name == "yield":
            result = 0
        elif name == "exit":
            self.done = True
            uc.emu_stop()
        elif name == "key_down":
            result = 1 if self.key_held(r1) else 0
        elif name == "key_poll":
            # Press and release events at the edges of each --hold range.
            result = 0
            if self.key_events:
                key, action = self.key_events.pop(0)
                uc.mem_write(r1, struct.pack("<HBBIHH", key, action, 0, 0, 0, 0))
                result = 1
        elif name == "m_poll":
            result = 0
        elif name == "m_state":
            uc.mem_write(r1, struct.pack("<iiII", 320, 240, 0, 3))
            result = 0
        elif name == "m_motion":
            uc.mem_write(r1, struct.pack("<iii", 0, 0, 0))
            result = 0
        elif name == "file_submit":
            result = -5          # no SD card: every file call fails like a missing file
        elif name == "a_status":
            result = 1
        elif name == "a_submit":
            result = 0
        elif name == "a_active":
            result = 0
        elif name == "gpu_submit":
            result = self.gpu(uc, r1, r2, r3)
        uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def gpu(self, uc, cmd, ptr, words):
        args = struct.unpack(f"<{words}I", bytes(uc.mem_read(ptr, words * 4))) if words else ()
        payload = struct.pack(f"<{words}I", *args)
        if cmd == 0x100:
            return self.back
        if cmd == 0x109:          # PRESENT_BEGIN: like PRESENT here; PRESENT_END returns 0
            cmd = 7
        if cmd in (3, 0x10B):     # WRITE_HEAP, WRITE_HEAP_DURING_PASS
            dest, src, length = args
            body = bytes(uc.mem_read(src, length))
            payload = struct.pack("<I", dest) + body
            self.link_bytes += encoded_size(body) + 12
            self.upload_bytes += length
        elif cmd in (4, 5, 6):
            self.link_bytes += 8 + 4 * words
        elif cmd == 7:
            self.link_bytes += 8 + 4 * words
            self.commands.append((cmd, payload))
            self.back ^= 1
            self.end_frame(uc)
            return 0
        elif cmd in (1, 2):
            return 0
        else:
            return 0
        self.commands.append((cmd, payload))
        return 0

    def queue_key_events(self):
        self.key_events = [(k, 1) for k, a, b in self.keys if a == self.frame] +                           [(k, 2) for k, a, b in self.keys if b + 1 == self.frame]

    def end_frame(self, uc):
        instr = self.instructions - self.frame_start_instr
        fast = self.fast_instructions - self.frame_start_fast
        self.per_frame.append({"frame": self.frame, "instructions": instr, "fast_instructions": fast,
                               "link_bytes": self.link_bytes, "upload_bytes": self.upload_bytes,
                               "functions": dict(self.current)})
        self.current = collections.Counter()
        self.frame_start_instr = self.instructions
        self.frame_start_fast = self.fast_instructions
        self.link_bytes = self.upload_bytes = 0
        self.frame += 1
        self.clock_reads = 0
        self.queue_key_events()
        if self.frame >= self.frames:
            self.done = True
            uc.emu_stop()

    def block_hook(self, uc, address, size, _data):
        info = self.block_info.get(address)
        if info is None:
            n = thumb_count(bytes(uc.mem_read(address, size)))
            fast = FAST_TEXT <= address < FAST_DATA
            info = (n, self.fmap.lookup(address) if self.fmap else "?", fast)
            self.block_info[address] = info
        n, fn, fast = info
        self.instructions += n
        if fast:
            self.fast_instructions += n
        self.current[fn] += n

    def run(self, budget=4_000_000_000):
        self.load()
        uc = self.uc
        uc.reg_write(UC_ARM_REG_SP, STACK + 0x1F000)
        uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        uc.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: u.emu_stop(), begin=STOP, end=STOP)
        uc.hook_add(UC_HOOK_BLOCK, self.block_hook, begin=TEXT, end=FAST_DATA + 0x100000)
        try:
            uc.emu_start(self.entry, STOP, count=budget)
        except UcError as e:
            pc = uc.reg_read(UC_ARM_REG_PC)
            raise RuntimeError(f"emulation fault {e} at {pc:#x} ({self.fmap.lookup(pc) if self.fmap else '?'}), "
                               f"frame {self.frame}") from None
        return self.per_frame

    def trace(self):
        return b"".join(struct.pack("<II", c, len(d)) + d for c, d in self.commands)


def build_gpu_cost(gpu, out):
    objects = ["setup", "renderer", "hw_mult18x18", "hw_bsram", "hw_tile_pipeline", "hw_perspective", "hw_texture",
               "hw_walker2d", "hw_blit", "hw_sdram", "hw_host_link", "hw_scanout", "hw_protocol",
               "hw_system_copy", "hw_system", "hw_reciprocal", "hw_fragment_pipeline"]
    exe = out / "gpu_cost.exe"
    src = HERE / "gpu_cost.cpp"
    deps = [src, FIRMWARE / "nano_gpu.cpp"] + [gpu / "build" / (o + ".o") for o in objects]
    if exe.exists() and all(exe.stat().st_mtime >= d.stat().st_mtime for d in deps):
        return exe
    subprocess.run(["g++", "-std=c++17", "-O2", "-I", str(FIRMWARE), "-I", str(gpu / "reference/include"),
                    str(src), str(FIRMWARE / "nano_gpu.cpp"), str(FIRMWARE / "font.cpp"),
                    *(str(gpu / "build" / (o + ".o")) for o in objects), "-o", str(exe)], check=True)
    return exe


def compile_game(source, includes, out, compiler=COMPILER, sdk=None, defines=()):
    out.mkdir(parents=True, exist_ok=True)
    narm = out / (Path(source).stem + ".narm")
    fmap = out / (Path(source).stem + ".map")
    if fmap.exists():
        fmap.unlink()
    cmd = [str(compiler), str(source), "-I", str(ENGINE / "engine"), "-I", str(sdk or FIRMWARE / "sdk"),
           "-I", str(COMPILER.parent)]
    for inc in includes:
        cmd += ["-I", str(inc)]
    cmd += [f"-D{d}" for d in defines]
    cmd += ["-O3", "--name", "BENCH", "--stack-bytes", "16384", "-o", str(narm)]
    env = dict(os.environ, NARMCC_MAP=str(fmap))
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stdout + r.stderr)
    return narm, fmap, r.stdout.strip()


def parse_hold(text):
    k, a, b = text.split(":")
    return int(k, 16), int(a), int(b)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", help="game .tc (compiled here) or .narm (with --map)")
    ap.add_argument("--map")
    ap.add_argument("--include", action="append", default=[])
    ap.add_argument("--frames", type=int, default=30)
    ap.add_argument("--skip", type=int, default=3, help="frames left out of averages (loading, uploads)")
    ap.add_argument("--hold", action="append", default=[], type=parse_hold, help="HID:FROM:TO (hex key)")
    ap.add_argument("--gpu", type=Path, default=DEFAULT_GPU)
    ap.add_argument("--no-gpu", action="store_true")
    ap.add_argument("--out", type=Path, default=ENGINE / "out" / "bench")
    ap.add_argument("--json", type=Path)
    ap.add_argument("--compiler", type=Path, default=COMPILER)
    ap.add_argument("--sdk", type=Path, help="draw SDK folder (default MPC-2350_Firmware/sdk)")
    ap.add_argument("-D", dest="define", action="append", default=[], help="NAME[=value] for NARMCC")
    ap.add_argument("--trace", type=Path, help="also save the GPU command trace here")
    ap.add_argument("--top", type=int, default=25)
    args = ap.parse_args()

    src = Path(args.source)
    if src.suffix == ".tc":
        includes = args.include or [src.parent.parent]
        narm, fmap, log = compile_game(src, includes, args.out, args.compiler, args.sdk, args.define)
        print(log)
    else:
        narm, fmap = src, Path(args.map) if args.map else None
    t0 = time.time()
    bench = Bench(narm, FunctionMap(fmap, narm) if fmap else None, args.hold, args.frames)
    frames = bench.run()
    print(f"emulated {len(frames)} frames, {bench.instructions / 1e6:.1f} M instructions in {time.time() - t0:.1f} s")

    gpu_frames = []
    if args.no_gpu and args.trace:
        args.trace.write_bytes(bench.trace())
    if not args.no_gpu:
        exe = build_gpu_cost(args.gpu.resolve(), args.out)
        trace = args.out / "trace.gdcmd"
        trace.write_bytes(bench.trace())
        if args.trace:
            args.trace.write_bytes(bench.trace())
        r = subprocess.run([str(exe), str(trace)], capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-3000:], r.stderr[-3000:])
            raise SystemExit(f"gpu_cost failed ({r.returncode})")
        for line in r.stdout.splitlines():
            if line.startswith("{"):
                gpu_frames.append(json.loads(line))
    report(bench, frames, gpu_frames, args)


def frame_period(cpu, link, gpu, frames=120, vblank=1000.0 / 60):
    """Average ms between displayed frames for the MPC3D frame loop:
    the CPU builds frame N+1 while the GPU renders N; the uploads of N+1 go to
    the other record bank during pass N and block the CPU; pass N+1 starts
    after them and after N's swap; a swap waits for vertical blank
    (GPU_CONTROL.md, frame pipelining)."""
    cpu_free = pass_start = pass_end = swap = 0.0
    swaps = []
    for _ in range(frames):
        # The bank is free once the pass before the previous one has ended,
        # which is when the previous one started.
        upload_end = max(cpu_free + cpu, pass_start) + link
        cpu_free = upload_end
        pass_start = max(upload_end, swap)
        pass_end = pass_start + gpu
        swap = math.ceil(pass_end / vblank - 1e-9) * vblank
        swaps.append(swap)
    half = swaps[len(swaps) // 2:]
    return (half[-1] - half[0]) / (len(half) - 1)


def report(bench, frames, gpu_frames, args):
    rows = []
    for i, f in enumerate(frames):
        cpu_ms = f["instructions"] * 1.25 / CPU_HZ * 1e3
        link_ms = f["link_bytes"] / LINK_BYTES_PER_S * 1e3
        g = gpu_frames[i] if i < len(gpu_frames) else {}
        gpu_ms = g.get("render_cycles", 0) / GPU_HZ * 1e3
        rows.append(dict(f, cpu_ms=cpu_ms, link_ms=link_ms, gpu_ms=gpu_ms, gpu=g))
    print(f"{'frame':>5} {'M instr':>8} {'SRAM%':>6} {'cpu ms':>7} {'link KB':>8} {'link ms':>7} "
          f"{'gpu ms':>7} {'passes':>6} {'records':>7} {'tex miss':>8}")
    for r in rows:
        g = r["gpu"]
        print(f"{r['frame']:>5} {r['instructions'] / 1e6:>8.2f} "
              f"{100 * r['fast_instructions'] / max(1, r['instructions']):>6.1f} {r['cpu_ms']:>7.2f} "
              f"{r['link_bytes'] / 1024:>8.1f} {r['link_ms']:>7.2f} {r['gpu_ms']:>7.2f} "
              f"{g.get('passes', 0):>6} {g.get('records', 0):>7} {g.get('texture_misses', 0):>8}")
    steady = rows[args.skip:] or rows
    avg = lambda k: sum(r[k] for r in steady) / len(steady)
    total = collections.Counter()
    for r in steady:
        total.update(r["functions"])
    instr = sum(total.values())
    print(f"\naverage over frames {steady[0]['frame']}..{steady[-1]['frame']}: cpu {avg('cpu_ms'):.2f} ms, "
          f"link {avg('link_ms'):.2f} ms, gpu {avg('gpu_ms'):.2f} ms; "
          f"{avg('instructions') / 1e6:.2f} M instr/frame")
    print(f"\ntop functions (instructions per frame, share):")
    for fn, n in total.most_common(args.top):
        print(f"  {n / len(steady) / 1e3:>9.1f} K  {100 * n / instr:5.1f}%  {fn}")
    if args.json:
        args.json.write_text(json.dumps({"frames": rows, "functions": {k: v / len(steady) for k, v in total.items()},
                                         "average": {k: avg(k) for k in ("cpu_ms", "link_ms", "gpu_ms",
                                                                         "instructions")}}, indent=1))


if __name__ == "__main__":
    main()
