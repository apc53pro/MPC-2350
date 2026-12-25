"""Render NEON DRIVE frames through the Nano GPU oracle and check residency.

Builds neon_drive.tc with -DND_FRAMES=N, runs it as Thumb code under Unicorn
(30 FPS simulated clock, no keys), records its GPU commands, and replays them
through the firmware NanoGpu client and the Nano-20K-GPU oracle, which rejects
any invalid record. Writes the presented frames as PNGs and prints, per frame,
the emulated Thumb instructions and the bytes uploaded into the image area.
After the first frame only the plasma's 16 changed rows (2048 bytes) may
upload.

  python programs/neon_drive/check_neon_drive.py --gpu <Nano-20K-GPU checkout>
      [--frames 6] [--png build/neon/frames] [--count]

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

IMAGE_BASE, IMAGE_END = 0x300000, 0x7FFF00  # 64 mask cache entries


class Machine:
    def __init__(self, count):
        self.back = 1
        self.clock = 1000
        self.commands = []
        self.image_bytes = [0]
        self.reuploads = [0]
        self.uploaded = np.zeros(IMAGE_END - IMAGE_BASE, dtype=bool)
        self.instructions = [0]
        self.count = count

    def setup(self, cpu, ctx):
        gpu_api, key_api, core_api = ctx + 0x200, ctx + 0x300, ctx + 0x100
        gpu, get, invoke, zero = ctx + 0x1C00, ctx + 0x1C20, ctx + 0x1C40, ctx + 0x1C60
        words = [(ctx + 8, core_api), (ctx + 52, key_api), (ctx + 56, gpu_api), (gpu_api + 8, gpu | 1),
                 (core_api + 28, get | 1), (core_api + 16, invoke | 1)]
        words += [(key_api + offset, zero | 1) for offset in range(8, 40, 4)]
        for address, value in words:
            cpu.mem_write(address, struct.pack("<I", value))
        for address in (gpu, get, invoke, zero):
            cpu.mem_write(address, b"\x70\x47")

        def present():
            self.back ^= 1
            self.clock += 33
            self.image_bytes.append(0)
            self.reuploads.append(0)
            self.instructions.append(0)

        def hook(uc, address, _size, _data):
            cmd, ptr, nwords = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            result = 0
            if address == zero:
                result = 0
            elif address == get:
                result = {0x500: gpu_api, 0x100: key_api}[cmd]
            elif address == invoke:
                if cmd == 0x12:
                    result = native_numeric_probe.invoke(uc, ptr, nwords)
                elif cmd in (6, 7):
                    (bits,) = struct.unpack("<I", bytes(uc.mem_read(ptr, 4)))
                    value = struct.unpack("<f", struct.pack("<I", bits))[0]
                    out = f32(math.sin(value) if cmd == 6 else math.cos(value))
                    result = struct.unpack("<I", struct.pack("<f", out))[0]
                elif cmd == 1:
                    result = self.clock
                elif cmd == 2:
                    result = self.clock * 1000
                elif cmd == 9:
                    result = 1          # Focused
                elif cmd in (4, 12):
                    result = 0          # Sleep; no system event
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
                    if IMAGE_BASE <= dest < IMAGE_END:
                        self.image_bytes[-1] += length
                        span = self.uploaded[dest - IMAGE_BASE:dest - IMAGE_BASE + length]
                        self.reuploads[-1] += int(span.sum())
                        span[:] = True
                    self.commands.append((cmd, payload))
                elif cmd in (7, 0x109):
                    assert args[0] == self.back, (args, self.back)
                    self.commands.append((7, payload))
                    present()
                elif cmd == 0x10A:
                    pass
                elif cmd in (1, 8):  # GET_CAPS, READ_MEMORY
                    uc.mem_write(args[-1], self.reply(cmd, args))
                else:
                    assert cmd in (4, 5, 6), hex(cmd)
                    self.commands.append((cmd, payload))
            uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, hook, begin=gpu, end=zero)
        if self.count:
            def tick(_uc, _a, _s, _d):
                self.instructions[-1] += 1
            cpu.hook_add(UC_HOOK_CODE, tick)

    def reply(self, cmd, args):
        raise AssertionError(f"unexpected GPU query {cmd:#x}")

    def trace(self):
        return b"".join(struct.pack("<II", c, len(d)) + d for c, d in self.commands)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--frames", type=int, default=6)
    parser.add_argument("--png", type=Path, default=ROOT / "build/neon/frames")
    parser.add_argument("--count", action="store_true", help="count Thumb instructions (slow)")
    parser.add_argument("--start", type=float, default=0.0, help="animation time of the first frame")
    args = parser.parse_args()
    out = ROOT / "build/neon"
    out.mkdir(parents=True, exist_ok=True)
    compiler = args.compiler.resolve()
    binary = out / "neon_drive_frames.narm"
    subprocess.run([str(compiler), str(ROOT / "programs/neon_drive/neon_drive.tc"), "-O3",
                    f"-DND_FRAMES={args.frames}", f"-DND_T0={args.start!r}f", "-I", str(ROOT / "sdk"), "-I", str(compiler.parent),
                    "-o", str(binary)], check=True)
    machine = Machine(args.count)
    status = execute(binary, machine.setup, budget=2_000_000_000)
    assert status == 0, f"demo returned {status}"
    trace = out / "neon_drive.gdcmd"
    trace.write_bytes(machine.trace())
    replay = build_replay(args.gpu.resolve(), out)
    raw = out / "raw"
    raw.mkdir(exist_ok=True)
    for old in raw.glob("frame*.raw"):
        old.unlink()
    result = subprocess.run([str(replay), str(trace), str(raw)], capture_output=True, text=True)
    assert result.returncode == 0, f"oracle replay failed ({result.returncode}): {result.stdout}{result.stderr}"
    frames = load_frames(raw)
    assert len(frames) == args.frames, len(frames)
    from PIL import Image
    args.png.mkdir(parents=True, exist_ok=True)
    for i, frame in enumerate(frames):
        v = frame.astype(np.uint32)
        rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
        Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"frame{i}.png")
    uploads = machine.image_bytes[:args.frames]
    again = machine.reuploads[:args.frames]
    for i in range(args.frames):
        line = f"frame {i}: image uploads {uploads[i]:6d} bytes, {again[i]:5d} of them again"
        if args.count:
            line += f", {machine.instructions[i]:9,d} Thumb instructions"
        print(line)
    # Only the plasma's 16 changed rows (2048 bytes) upload again; the other
    # images upload once, on first use (a caption when it first appears).
    assert all(u in (0, 2048) for u in again), "an unchanged image uploaded again"
    print(f"PASS NEON DRIVE: {args.frames} frames valid in the oracle; after frame 0 only the "
          f"plasma's changed rows upload. PNGs in {args.png}")


if __name__ == "__main__":
    main()
