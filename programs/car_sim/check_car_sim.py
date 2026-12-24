"""Render DRIVE LAB frames through the Nano GPU oracle and measure them.

Builds car_sim.tc as a test build (-DCS_FRAMES=N with a scene, a scripted
driver and a camera), runs it as Thumb code under Unicorn with a 30 FPS
simulated clock, records its GPU commands, and replays them through the
firmware NanoGpu client and the Nano-20K-GPU oracle, which rejects any
invalid record. Writes the presented frames as PNGs and prints, per frame,
the records, tile references and bytes sent to the GPU, the glyph-mask and
HUD art bytes uploaded (and how many of them were uploaded before: must be 0), and with
--count the emulated Thumb instructions per frame and per stage.

  python programs/car_sim/check_car_sim.py --gpu <Nano-20K-GPU checkout>
      [--frames 4] [--scene 0] [--script 1] [--warmup 0] [--camera 0]
      [--png build/car_sim/frames] [--count] [--trace out.gdcmd]

Requires unicorn (build/mmbasic-gpu/python on PYTHONPATH), numpy and Pillow,
and the replay tool that tests/gpu/check_draw_sdk.py builds.
"""
import argparse
import math
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, \
    UC_ARM_REG_R2, UC_ARM_REG_R3

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "programs/mc10_narm/tests"))
sys.path.insert(0, str(ROOT / "tests/gpu"))
from player_arm import execute  # noqa: E402
import native_numeric_probe  # noqa: E402
from check_draw_sdk import build_replay, load_frames, f32  # noqa: E402

# GD_ASSETS: 160 mask slots followed by the dashboard and belt textures,
# including the power-of-two padding of both resident images.
MASK_BASE, MASK_END = 0x2F0000, 0x2F0000 + 160 * 1024 + (256 * 256 + 128 * 128) * 2


PROGRAM_PATH = "/car_sim.narm"                         # as narm_get_program_path reports it
VOICE_BYTES = 72                                       # struct NarmAudioVoice


class Machine:
    def __init__(self, count, back=1):
        self.back = back
        self.audio_table, self.audio_count = 0, 0
        self.clock_us = 1_000_000
        self.commands = []
        self.frame = dict(mask=0, again=0, records=0, refs=0, bytes=0, instructions=0, passes=0)
        self.frames = []
        self.uploaded = np.zeros(MASK_END - MASK_BASE, dtype=bool)
        self.count = count
        self.marks = []          # (instruction count, micros call index) per frame

    def setup(self, cpu, ctx):
        gpu_api, key_api, core_api = ctx + 0x200, ctx + 0x300, ctx + 0x100
        gpu, get, invoke, zero = ctx + 0x1C00, ctx + 0x1C20, ctx + 0x1C40, ctx + 0x1C60
        words = [(ctx + 8, core_api), (ctx + 52, key_api), (ctx + 56, gpu_api), (gpu_api + 8, gpu | 1),
                 (core_api + 28, get | 1), (core_api + 16, invoke | 1)]
        words += [(key_api + offset, zero | 1) for offset in range(8, 40, 4)]
        # Audio interface 2.0 (direct calls through ctx+60) and the file
        # interface (submit through ctx+64).
        audio_api, file_api = ctx + 0x400, ctx + 0x440
        a_status, a_voices, a_underruns, f_submit = ctx + 0x1C80, ctx + 0x1CA0, ctx + 0x1CC0, ctx + 0x1CE0
        words += [(ctx + 60, audio_api), (audio_api + 8, a_status | 1), (audio_api + 12, a_voices | 1),
                  (audio_api + 16, a_underruns | 1), (ctx + 64, file_api), (file_api + 8, f_submit | 1)]
        for address, value in words:
            cpu.mem_write(address, struct.pack("<I", value))
        for address in (gpu, get, invoke, zero, a_status, a_voices, a_underruns, f_submit):
            cpu.mem_write(address, b"\x70\x47")
        self.micros_log = []

        def present():
            self.back ^= 1
            self.frames.append(self.frame)
            self.frame = dict(mask=0, again=0, records=0, refs=0, bytes=0, instructions=0, passes=0)

        def hook(uc, address, _size, _data):
            cmd, ptr, nwords = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            result = 0
            if address == zero:
                result = 0
            elif address == get:
                result = {0x500: gpu_api, 0x100: key_api}[cmd]
            elif address == a_status:
                result = 3                     # runtime and output ready
            elif address == a_voices:
                table, count = cmd, ptr       # r1, r2
                assert count <= 64, count
                self.audio_table, self.audio_count = table, count
                result = 0
            elif address == a_underruns:
                result = 0
            elif address == f_submit:
                args = struct.unpack(f"<{nwords}I", bytes(uc.mem_read(ptr, nwords * 4)))
                result = self.file_service(uc, cmd, args)
            elif address == invoke:
                if cmd == 0x12:
                    result = native_numeric_probe.invoke(uc, ptr, nwords)
                elif cmd in (6, 7):
                    (bits,) = struct.unpack("<I", bytes(uc.mem_read(ptr, 4)))
                    value = struct.unpack("<f", struct.pack("<I", bits))[0]
                    out = f32(math.sin(value) if cmd == 6 else math.cos(value))
                    result = struct.unpack("<I", struct.pack("<f", out))[0]
                elif cmd == 1:
                    result = self.clock_us // 1000
                elif cmd == 2:
                    # micros: record the instruction count at each call so the
                    # stage costs can be split.
                    self.micros_log.append(self.instructions)
                    result = self.clock_us
                elif cmd in (0, 4, 9, 12):
                    result = self.core_service(uc, cmd, ptr)
                elif cmd == 0x11:
                    # narm_get_program_path(out, capacity, &storage): the SD root.
                    out_ptr, capacity, storage_ptr = struct.unpack("<3I", bytes(uc.mem_read(ptr, 12)))
                    path = PROGRAM_PATH.encode()
                    assert capacity > len(path), capacity
                    uc.mem_write(out_ptr, path + b"\0")
                    uc.mem_write(storage_ptr, struct.pack("<I", 1))
                    result = len(path)
                else:
                    raise AssertionError(f"unexpected core service {cmd:#x}")
            else:
                args = struct.unpack(f"<{nwords}I", bytes(uc.mem_read(ptr, nwords * 4))) if nwords else ()
                payload = struct.pack(f"<{nwords}I", *args)
                if cmd == 0x100:
                    result = self.back
                elif cmd in (3, 0x10B):  # WRITE_HEAP, WRITE_HEAP_DURING_PASS
                    dest, src, length = args
                    assert 0 < length <= 956 and 0x280000 <= dest < 0x800000, args
                    payload = struct.pack("<I", dest) + bytes(uc.mem_read(src, length))
                    self.frame["bytes"] += length
                    if MASK_BASE <= dest < MASK_END:
                        self.frame["mask"] += length
                        span = self.uploaded[dest - MASK_BASE:dest - MASK_BASE + length]
                        self.frame["again"] += int(span.sum())
                        span[:] = True
                    self.commands.append((cmd, payload))
                elif cmd in (7, 0x109):
                    assert args[0] == self.back, (args, self.back)
                    self.commands.append((7, payload))
                    self.clock_us += 33_333
                    present()
                elif cmd == 0x10A:
                    pass
                elif cmd == 8:                 # READ_MEMORY, for the menu's pointer
                    uc.mem_write(args[2], bytes(args[1]))
                else:
                    assert cmd in (4, 5, 6), hex(cmd)
                    if cmd == 4:
                        self.frame["passes"] += 1
                    self.commands.append((cmd, payload))
            uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, hook, begin=gpu, end=f_submit)
        self.instructions = 0
        if self.count:
            def tick(_uc, _a, _s, _d):
                self.instructions += 1
            cpu.hook_add(UC_HOOK_CODE, tick)

    def core_service(self, _uc, cmd, _ptr):
        """yield (0), sleep (4), has_focus (9), the next system event (12)."""
        return int(cmd == 9)

    @staticmethod
    def c_string(uc, address):
        out = bytearray()
        while len(out) < 512:
            b = bytes(uc.mem_read(address + len(out), 1))
            if b == b"\0":
                return out.decode()
            out += b
        raise AssertionError("unterminated path")

    def file_service(self, uc, command, args):
        """narm_file_size (5) and narm_file_read (6): no file exists (the sound
        bank is built into the program; the settings file is optional)."""
        data = None
        if command == 5:
            _, storage, size_out = args
            if data is None:
                return -2 & 0xFFFFFFFF
            uc.mem_write(size_out, struct.pack("<I", len(data)))
            return 0
        if command == 6:
            _, buffer, offset, length, storage = args
            if data is None:
                return -2 & 0xFFFFFFFF
            chunk = data[offset:offset + length]
            uc.mem_write(buffer, chunk)
            return len(chunk)
        raise AssertionError(f"unexpected file service {command:#x} ({path})")

    def check_voices(self, uc):
        """The registered voice table: every started voice must pass the
        firmware mixer's checks (else it would be rejected and go silent)."""
        if not self.audio_count:
            return 0, 0
        started = 0
        for i in range(self.audio_count):
            raw = bytes(uc.mem_read(self.audio_table + i * VOICE_BYTES, VOICE_BYTES))
            samples, frames, channels, loop_start, loop_end = struct.unpack_from("<5I", raw, 0)
            rate, gain_left, gain_right = struct.unpack_from("<3f", raw, 20)
            start, start_frame = struct.unpack_from("<2I", raw, 32)
            if start == 0:
                continue
            started += 1
            where = f"voice {i}"
            assert channels == 1 and 0 < frames <= (1 << 24) and samples % 2 == 0, where
            # The bank is const data: in the flash block, which the harness
            # maps from 0x100000 up to the data at 0x2000000.
            assert 0x100000 <= samples and samples + frames * 2 <= 0x2000000, (where, hex(samples))
            assert loop_end == 0 or loop_start < loop_end <= frames, where
            assert start_frame < frames, where
            assert 0.0 <= rate <= 8.0, (where, rate)
            assert 0.0 <= gain_left <= 4.0 and 0.0 <= gain_right <= 4.0, (where, gain_left, gain_right)
        return self.audio_count, started

    def rtl_trace(self):
        """The trace format of programs/mc10_narm/tools/rtl_replay: u32 type, a, b
        (+ data for uploads); PRESENT is type 0x108 (target, token)."""
        out = bytearray()
        for c, d in self.commands:
            if c in (3, 0x10B):
                dest = struct.unpack_from("<I", d)[0]
                out += struct.pack("<III", 3, dest, len(d) - 4) + d[4:]
            elif c == 4:
                out += struct.pack("<III", 4, struct.unpack_from("<I", d)[0], 0)
            elif c == 7:
                target, token = struct.unpack_from("<II", d)
                out += struct.pack("<III", 0x108, target, token)
        return bytes(out)

    def trace(self):
        return b"".join(struct.pack("<II", c, len(d)) + d for c, d in self.commands)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--frames", type=int, default=4)
    parser.add_argument("--scene", type=int, default=0)
    parser.add_argument("--script", type=int, default=1)
    parser.add_argument("--warmup", type=int, default=0)
    parser.add_argument("--camera", type=int, default=0)
    parser.add_argument("--stats", action="store_true", help="show the timing HUD")
    parser.add_argument("--png", type=Path, default=ROOT / "build/car_sim/frames")
    parser.add_argument("--tag", default="", help="PNG name prefix")
    parser.add_argument("--count", action="store_true", help="count Thumb instructions (slow)")
    parser.add_argument("--trace", type=Path, help="also write the GPU command trace here")
    parser.add_argument("--define", action="append", default=[], help="extra -D for the build")
    parser.add_argument("--replay", type=Path, help="an already built replay_frames tool")
    parser.add_argument("--first-back", type=int, default=1,
                        help="back buffer at start (0 for traces replayed on a fresh RTL core)")
    parser.add_argument("--rtl-trace", type=Path,
                        help="also write the trace for mc10_narm/tools/rtl_replay (GPU time on the RTL)")
    args = parser.parse_args()
    if args.count:
        args.stats = True   # the stage split needs the profiled (F3) frame
    out = ROOT / "build/car_sim"
    out.mkdir(parents=True, exist_ok=True)
    compiler = args.compiler.resolve()
    binary = out / "car_sim_frames.narm"
    defines = [f"-DCS_FRAMES={args.frames}", f"-DCS_SCENE={args.scene}", f"-DCS_SCRIPT={args.script}",
               f"-DCS_WARMUP={args.warmup}", f"-DCS_CAMERA={args.camera}"]
    defines += [f"-D{d}" for d in args.define]
    if args.stats:
        defines.append("-DCS_STATS_ON=1")
    subprocess.run([str(compiler), str(ROOT / "programs/car_sim/car_sim.tc"), "-O3", "--preemptive", *defines,
                    "-I", str(ROOT / "sdk"), "-I", str(compiler.parent), "-o", str(binary)], check=True)
    machine = Machine(args.count, args.first_back)
    cpus = []

    def setup(cpu, ctx):
        machine.setup(cpu, ctx)
        cpus.append(cpu)
    status = execute(binary, setup, budget=4_000_000_000)
    registered, started = machine.check_voices(cpus[0])
    print(f"audio: {registered} voices registered, {started} started, all valid for the mixer")
    assert status == 0, f"program returned {status}"
    trace = out / "car_sim.gdcmd"
    trace.write_bytes(machine.trace())
    if args.trace:
        args.trace.write_bytes(machine.trace())
    if args.rtl_trace:
        args.rtl_trace.write_bytes(machine.rtl_trace())
    replay = args.replay.resolve() if args.replay else build_replay(args.gpu.resolve(), out)
    raw = out / "raw"
    raw.mkdir(exist_ok=True)
    for old in raw.glob("frame*.raw"):
        old.unlink()
    result = subprocess.run([str(replay), str(trace), str(raw)], capture_output=True, text=True)
    assert result.returncode == 0, f"oracle replay failed ({result.returncode}): {result.stdout}{result.stderr}"
    frames = load_frames(raw)
    # An idle menu frame draws and presents nothing (test builds have no pointer).
    menu = any(d.startswith("CS_MENU=") for d in args.define)
    assert len(frames) == args.frames or (menu and 0 < len(frames) <= args.frames), (len(frames), args.frames)
    args.frames = len(frames)
    from PIL import Image
    args.png.mkdir(parents=True, exist_ok=True)
    for i, frame in enumerate(frames):
        v = frame.astype(np.uint32)
        rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
        Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"{args.tag}frame{i}.png")
    # Per-frame stats. The pipeline presents frame i during frame i+1's
    # submit, so uploads land in the next "present" bucket: report as sent.
    stats = machine.frames[:args.frames]
    for i, f in enumerate(stats):
        line = (f"frame {i}: {f['bytes']:6d} bytes sent, {f['passes']} pass(es), "
                f"masks {f['mask']:5d} bytes ({f['again']} again)")
        print(line)
    if args.count:
        # The normal world path also times the bins built inside cs_render.
        world = not any(d.split("=")[0] in ("CS_NO_OCCLUSION", "CS_MODEL_VIEW") for d in args.define)
        stride = 9 if world else 7
        log = machine.micros_log[1:]
        for i in range(args.frames):
            t = log[i * stride:i * stride + stride]
            if len(t) < stride:
                break
            prefix = t[3] - t[2] if world else 0
            logic, build = t[1] - t[0], t[-5] - t[1] - prefix
            bin_, bus = t[-4] - t[-5] + prefix, t[-3] - t[-4]
            print(f"frame {i}: Thumb instructions  logic {logic:9,d}  build {build:9,d}  "
                  f"bin {bin_:9,d}  bus calls {bus:7,d}")
    assert all(f["again"] == 0 for f in stats), "a glyph mask or HUD art uploaded again"
    print(f"PASS DRIVE LAB: {args.frames} frames valid in the oracle; no resident mask or art uploaded twice. "
          f"PNGs in {args.png}")


if __name__ == "__main__":
    main()
