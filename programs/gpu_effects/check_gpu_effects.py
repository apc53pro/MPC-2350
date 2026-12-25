"""Render GPU EFFECTS frames with the GPU's reference renderer and check them.

Builds gpu_effects.tc for a few frames, runs it as Thumb code under Unicorn,
and draws its recorded GPU commands with tests/gpu/replay_effects.cpp. Checks:
  * the demo's own check strip: it must fail on wrong memory contents and pass
    on the pixels the reference renderer drew;
  * switching each effect off changes the picture;
  * images upload once;
  * without the effects feature bit the demo draws only a solid message.

  python programs/gpu_effects/check_gpu_effects.py --gpu <Nano-20K-GPU checkout>
      [--start 3.0] [--png build/gpu-effects/png]

The checkout must support the effects word and have its reference objects
built. Requires unicorn (build/mmbasic-gpu/python on PYTHONPATH), numpy, Pillow.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "programs/neon_drive"))
import check_neon_drive as neon  # noqa: E402
from check_draw_sdk import OBJECTS, load_frames  # noqa: E402

FRAMES = 3


class Machine(neon.Machine):
    def __init__(self, features, frame=None):
        super().__init__(False)
        self.features = features
        self.screen = None if frame is None else frame.tobytes()
        self.reads = 0

    def reply(self, cmd, args):
        if cmd == 1:
            return bytes(60) + struct.pack("<I", self.features)
        self.reads += 1
        address, length, _ = args
        if self.screen is None:
            return bytes(length)
        at = address - (self.back ^ 1) * 0x96000  # The frame just presented.
        assert 0 <= at and at + length <= len(self.screen), hex(address)
        return self.screen[at:at + length]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--start", type=float, default=3.0, help="animation time of the first frame")
    parser.add_argument("--png", type=Path, default=ROOT / "build/gpu-effects/png")
    args = parser.parse_args()
    gpu, compiler, out = args.gpu.resolve(), args.compiler.resolve(), ROOT / "build/gpu-effects"
    out.mkdir(parents=True, exist_ok=True)
    args.png.mkdir(parents=True, exist_ok=True)
    replay = out / "replay_effects.exe"
    subprocess.run(["g++", "-std=c++17", "-O2", "-static", "-I", str(gpu / "reference/include"),
                    str(ROOT / "tests/gpu/replay_effects.cpp"),
                    *(str(gpu / "build" / (o + ".o")) for o in OBJECTS), "-o", str(replay)], check=True)

    def build(name, on):
        binary = out / f"{name}.narm"
        subprocess.run([str(compiler), str(ROOT / "programs/gpu_effects/gpu_effects.tc"), "-O3",
                        f"-DFX_FRAMES={1 if name == 'unsupported' else FRAMES}", f"-DFX_T0={args.start!r}f", f"-DFX_ON={on}", "-I", str(ROOT / "sdk"),
                        "-I", str(compiler.parent), "-o", str(binary)], check=True, capture_output=True)
        return binary

    def run(name, binary, machine):
        status = neon.execute(binary, machine.setup, budget=2_000_000_000)
        trace, raw = out / f"{name}.gdcmd", out / name
        trace.write_bytes(machine.trace())
        raw.mkdir(exist_ok=True)
        for old in raw.glob("frame*.raw"):
            old.unlink()
        result = subprocess.run([str(replay), str(trace), str(raw)], capture_output=True, text=True)
        assert result.returncode == 0, f"{name}: {result.stdout[-300:]}{result.stderr}"
        passes = [line.split()[1:] for line in result.stdout.splitlines()]
        frames = load_frames(raw)
        from PIL import Image
        for i, frame in enumerate(frames):
            v = frame.astype(np.uint32)
            rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
            Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"{name}{i}.png")
        return status, frames, passes

    variants = {"all": 15, "no_water": 14, "no_glow": 13, "no_shadow": 11, "no_fog": 7, "unsupported": 15}
    with ThreadPoolExecutor() as pool:
        binaries = dict(zip(variants, pool.map(lambda v: build(*v), variants.items())))
    blank = Machine(0x3FF)
    status, frames, passes = run("all", binaries["all"], blank)
    assert status == 11 and blank.reads == 1, f"the strip must fail on zeros: {status}"
    machine = Machine(0x3FF, frames[0])
    status, frames, passes = run("all", binaries["all"], machine)
    assert len(frames) == FRAMES, len(frames)
    assert status == 0 and machine.reads == 2, f"the strip fails: {status}"
    assert not any(machine.reuploads), f"images uploaded again: {machine.reuploads}"
    for name, binary in list(binaries.items())[1:-1]:
        _, other, _ = run(name, binary, Machine(0x3FF))
        changed = int(np.count_nonzero(other[0][100:440] != frames[0][100:440]))
        print(f"{name}: {changed} pixels differ")
        assert changed > 1000, f"{name} changes nothing"
    old = Machine(0x1FF)
    _, message, _ = run("unsupported", binaries["unsupported"], old)
    assert old.reads == 0 and len(np.unique(message[0])) == 2, "expected only the solid message"
    print(f"passes {len(passes)}, records {[len(p) for p in passes]}, words {[sum(int(r.split(':')[0]) for r in p) for p in passes]}")
    print(f"PASS GPU EFFECTS: strip matches, images stay resident. PNGs in {args.png}")


if __name__ == "__main__":
    main()
