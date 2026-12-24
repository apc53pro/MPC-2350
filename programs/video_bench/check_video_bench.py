"""Check VIDEO BENCH offline: logic, arithmetic and GPU commands.

Runs video_bench.narm as Thumb code under Unicorn with the firmware services
mocked (MPC3D_Engine/tools/device_bench). The mock link, GPU copy and SD card
take time from a simple, known cost model, so the numbers the program prints
can be checked against the model:

  * WRITE_HEAP: PACKET_US per packet plus encoded bytes at WIRE_MBPS;
  * COPY_RECT: COPY_MBPS of pixel bytes;
  * PRESENT: waits for the next 60 Hz vertical blank;
  * SD: SD_CALL_US per call plus bytes at SD_READ_MBPS / SD_WRITE_MBPS, and
    SD_SEEK_US per 32 KB cluster before the offset (a cluster-chain walk).

These are not predictions for the board. With --gpu, the recorded GPU
commands are also replayed through the firmware client and the Nano GPU
oracle, which rejects invalid commands, and the screens are saved as PNGs.
As of 2026-12-07 that replay cannot start: the firmware client speaks GPU
protocol 0.3 and the C++ reference model in Nano-20K-GPU/reference is still
0.2, so replay_frames exits 3 in NanoGpu::begin for any trace.

  python programs/video_bench/check_video_bench.py [--gpu <Nano-20K-GPU checkout>] [--png DIR]
"""
import argparse
import importlib.util
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[1]
ROOT = FIRMWARE.parent
COMPILER = ROOT / "Compiler_For_NARM" / "narmcc.exe"
spec = importlib.util.spec_from_file_location("device_bench", ROOT / "MPC3D_Engine/tools/device_bench/device_bench.py")
db = importlib.util.module_from_spec(spec)
spec.loader.exec_module(db)
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, \
    UC_ARM_REG_LR, UC_ARM_REG_PC  # noqa: E402

PACKET_US = 20.0
WIRE_MBPS = 18.75
COPY_MBPS = 100.0
SD_CALL_US = 300.0
SD_READ_MBPS = 1.5
SD_WRITE_MBPS = 1.0
SD_SEEK_US = 2.0
VBLANK_US = 1e6 / 60

FRAME_BASE, FRAME_BYTES = 0x400000, 614400
SDK_END = 0x370000           # SDK tables, records and mask cache end here


class VideoBench(db.Bench):
    def __init__(self, image):
        super().__init__(image, None, [], 1 << 30)
        self.t = 0.0
        self.files = {}
        self.log_written = False
        self.packets = []         # (dest, length, encoded) of every WRITE_HEAP
        self.copies = []
        self.presents = 0
        self.heap = bytearray(0x800000)
        self.fb = [bytearray(FRAME_BYTES), bytearray(FRAME_BYTES)]
        self.errors = []

    def now_us(self):
        self.t += 0.2
        return int(self.t)

    def block_hook(self, uc, address, size, data):
        before = self.instructions
        super().block_hook(uc, address, size, data)
        self.t += (self.instructions - before) * 1.25 / 375.0

    def key_held(self, hid):
        return hid == 0x29 and self.log_written     # Escape once the log is saved

    def end_frame(self, uc):
        self.presents += 1

    def gpu(self, uc, cmd, ptr, words):
        args = struct.unpack(f"<{words}I", bytes(uc.mem_read(ptr, words * 4))) if words else ()
        if cmd == 1:
            caps = bytearray(64)
            caps[0], caps[1], caps[2], caps[3] = 0, 4, 8, 20
            struct.pack_into("<I", caps, 24, 50_400_000)
            uc.mem_write(args[0], bytes(caps))
            return 0
        if cmd in (3, 0x10B):
            dest, src, length = args
            body = bytes(uc.mem_read(src, length))
            enc = db.encoded_size(body)
            if not (0 < length <= 956 and 0x280000 <= dest and dest + length <= 0x800000):
                self.errors.append(f"bad WRITE_HEAP {args}")
            self.packets.append((dest, length, enc))
            self.heap[dest:dest + length] = body
            self.t += PACKET_US + (enc + 12) / WIRE_MBPS
        elif cmd == 5:
            a = args
            kind, src_target, target, sx, sy, dx, dy, w, h, base, iw, ih, pitch = a[:13]
            self.copies.append(a)
            if kind == 1:
                if (sx, sy, dx, dy, w, h, iw, ih, pitch) != (0, 0, 0, 0, 640, 480, 640, 480, 1280) \
                        or base != FRAME_BASE or target != self.back:
                    self.errors.append(f"unexpected heap COPY {a}")
                self.fb[target][:] = self.heap[base:base + FRAME_BYTES]
                self.t += w * h * 2 / COPY_MBPS
        elif cmd == 6:
            pass
        elif cmd == 7:
            self.t = (int(self.t // VBLANK_US) + 1) * VBLANK_US
        return super().gpu(uc, cmd, ptr, words)

    def service_hook(self, uc, address, size, data):
        if self.stub_names[address] != "file_submit":
            return super().service_hook(uc, address, size, data)
        cmd, ptr, words = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
        args = struct.unpack(f"<{words}I", bytes(uc.mem_read(ptr, words * 4)))
        path = lambda a: bytes(uc.mem_read(a, 64)).split(b"\0")[0].decode()
        result = 0
        if cmd == 0:
            result = 1
        elif cmd == 1:
            result = 1 if path(args[0]) in self.files else 0
        elif cmd == 3:
            result = 1 if self.files.pop(path(args[0]), None) is not None else 0
        elif cmd == 5:
            p = path(args[0])
            if p in self.files:
                uc.mem_write(args[2], struct.pack("<I", len(self.files[p])))
            else:
                result = -4
        elif cmd in (6, 7):
            p, buf, off, n = path(args[0]), args[1], args[2], args[3]
            assert args[4] == 1, "storage must be SD"
            self.t += SD_CALL_US + (off // 32768) * SD_SEEK_US
            if cmd == 6:
                data_ = self.files.get(p)
                if data_ is None:
                    result = -4
                else:
                    chunk = bytes(data_[off:off + n])
                    uc.mem_write(buf, chunk)
                    result = len(chunk)
                    self.t += n / SD_READ_MBPS
            else:
                f = self.files.setdefault(p, bytearray())
                if off > len(f):
                    result = -6
                else:
                    f[off:off + n] = bytes(uc.mem_read(buf, n))
                    result = n
                    self.t += n / SD_WRITE_MBPS
                    if p.endswith("VIDBENCH.TXT"):
                        self.log_written = True
        else:
            result = -1
        uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))


def number(log, pattern):
    m = re.search(pattern, log)
    assert m, f"missing {pattern!r} in log"
    return float(m.group(1))


def near(label, got, want, tol):
    ok = abs(got - want) <= tol * max(abs(want), 1e-9)
    print(f"  {'ok  ' if ok else 'FAIL'} {label}: printed {got:g}, model {want:.4g}")
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, help="Nano-20K-GPU checkout: replay through the oracle")
    parser.add_argument("--png", type=Path, default=FIRMWARE / "build/video_bench")
    args = parser.parse_args()
    out = FIRMWARE / "build/video_bench"
    out.mkdir(parents=True, exist_ok=True)
    binary = out / "video_bench.narm"
    subprocess.run([str(COMPILER), str(HERE / "video_bench.tc"), "-O2", "--name", "VIDEO BENCH",
                    "-I", str(FIRMWARE / "sdk"), "-I", str(COMPILER.parent), "-o", str(binary)],
                   check=True, capture_output=True)
    bench = VideoBench(binary)
    bench.run(budget=3_000_000_000)
    from unicorn.arm_const import UC_ARM_REG_PC
    returned = bench.uc.reg_read(UC_ARM_REG_PC) == db.STOP
    assert bench.done or returned, "program did not exit"
    assert bench.uc.reg_read(UC_ARM_REG_R0) == 0, "main returned an error"
    log = bytes(bench.files.get("/VIDBENCH.TXT", b"")).decode()
    print(log)
    ok = not bench.errors
    for e in bench.errors[:10]:
        print("  FAIL", e)
    assert "/VIDBENCH.BIN" not in bench.files, "test file not deleted"

    # Uploads stay clear of the SDK's GPU memory, except the SDK's own.
    raw = [p for p in bench.packets if p[0] >= SDK_END]
    ok &= all(d >= FRAME_BASE for d, _, _ in raw)
    random_runs = [p for p in raw if 0x500000 <= p[0] < 0x600000]
    lit = sum(e for _, _, e in random_runs[:1097]) / sum(n for _, n, _ in random_runs[:1097])
    print(f"  random data encodes at {lit:.4f} bytes per byte (literal = 1.0625)")
    ok &= abs(lit - 1.0625) < 0.002

    # Model values for what the program should print.
    def upload_us(chunk, ratio):
        total = 1048576
        packets = -(-total // chunk)
        return packets * (PACKET_US + 12 / WIRE_MBPS) + total * ratio / WIRE_MBPS
    t956 = upload_us(956, 1.0625)
    ok &= near("random 956 B MB/s", number(log, r"RANDOM\s+956 B\s+([\d.]+) MB/S"), 1048576 / t956, 0.02)
    ok &= near("random 128 B MB/s", number(log, r"RANDOM\s+128 B\s+([\d.]+) MB/S"),
               1048576 / upload_us(128, 1.0625), 0.02)
    ok &= near("fit us/packet", number(log, r"FIT: ([\d.]+) US/PACKET"), PACKET_US + 12 / WIRE_MBPS, 0.03)
    ok &= near("fit byte rate MB/s", number(log, r"BYTES AT ([\d.]+) MB/S"), WIRE_MBPS / 1.0625, 0.03)
    ok &= near("copy ms", number(log, r"COPY: ([\d.]+) MS/FRAME"), FRAME_BYTES / COPY_MBPS / 1000, 0.02)
    frame_up = sum(-(-n // 956) for n in [61440] * 10) * (PACKET_US + 12 / WIRE_MBPS) + FRAME_BYTES * 1.0625 / WIRE_MBPS
    ok &= near("frame upload ms", number(log, r"UPLOAD ([\d.]+) MS"), frame_up / 1000, 0.02)
    ok &= near("no-vsync fps", number(log, r"CEILING: ([\d.]+) FPS"), 1e6 / (frame_up + FRAME_BYTES / COPY_MBPS), 0.02)
    ok &= near("SD write MB/s", number(log, r"WRITE 64 KB\s+([\d.]+) MB/S"),
               4194304 / sum(SD_CALL_US + (o // 32768) * SD_SEEK_US + 65536 / SD_WRITE_MBPS
                             for o in range(0, 4194304, 65536)), 0.02)
    for kb in (4, 16, 64):
        c = kb * 1024
        model = 4194304 / sum(SD_CALL_US + (o // 32768) * SD_SEEK_US + c / SD_READ_MBPS
                              for o in range(0, 4194304, c))
        ok &= near(f"SD read {kb} KB MB/s", number(log, rf"READ {kb} KB\s+([\d.]+) MB/S"), model, 0.02)
    ok &= near("4 KB read at end, us", number(log, r"AT END (\d+) US"),
               SD_CALL_US + (4194304 - 4096) // 32768 * SD_SEEK_US + 4096 / SD_READ_MBPS, 0.02)

    # The copied picture is the program's test strip, repeated ten times.
    fb = bench.fb[bench.copies[-1][2]]
    ok &= all(fb[i * 61440:(i + 1) * 61440] == fb[:61440] for i in range(10))
    try:
        import numpy as np
        from PIL import Image
        v = np.frombuffer(bytes(fb), dtype="<u2").reshape(480, 640).astype(np.uint32)
        rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
        args.png.mkdir(parents=True, exist_ok=True)
        Image.fromarray(rgb.astype(np.uint8)).save(args.png / "raw_frame.png")
    except ImportError:
        pass

    if args.gpu:
        sys.path.insert(0, str(FIRMWARE / "tests/gpu"))
        from check_draw_sdk import build_replay, load_frames
        trace = out / "video_bench.gdcmd"
        trace.write_bytes(bench.trace())
        replay = build_replay(args.gpu.resolve(), out)
        rawdir = out / "raw"
        rawdir.mkdir(exist_ok=True)
        for old in rawdir.glob("frame*.raw"):
            old.unlink()
        r = subprocess.run([str(replay), str(trace), str(rawdir)], capture_output=True, text=True)
        print(f"  oracle replay: exit {r.returncode}")
        if r.returncode:
            print(r.stdout[-2000:], r.stderr[-2000:])
            ok = False
        else:
            import numpy as np
            from PIL import Image
            frames = load_frames(rawdir)
            print(f"  {len(frames)} presented frames replayed")
            for i in sorted({0, len(frames) - 1, *range(len(frames) - 24, len(frames) - 20)}):
                if 0 <= i < len(frames):
                    v = frames[i].astype(np.uint32)
                    rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
                    Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"screen{i}.png")
    print(f"{'PASS' if ok else 'FAIL'} VIDEO BENCH: {bench.presents} presents, "
          f"{len(bench.packets)} uploads, {len(bench.copies)} copies, {bench.instructions:,} Thumb instructions")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
