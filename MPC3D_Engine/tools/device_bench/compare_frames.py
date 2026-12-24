"""Replays two device_bench GPU traces through the Nano-20K-GPU oracle
(replay_frames.exe) and compares their presented frames pixel by pixel.
  python tools/device_bench/compare_frames.py before.gdcmd after.gdcmd [--png DIR]
Exit code 0 when every frame is identical.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parent
REPLAY = HERE.parents[1] / "out" / "bench" / "replay_frames.exe"


def frames(trace, directory):
    directory.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(REPLAY), str(trace), str(directory)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"oracle replay of {trace} failed ({r.returncode}): {r.stdout}{r.stderr}")
    out = []
    for raw in sorted(directory.glob("frame*.raw"), key=lambda p: int(p.stem[5:])):
        out.append(np.frombuffer(raw.read_bytes(), dtype="<u2").reshape(480, 640))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("before", type=Path)
    ap.add_argument("after", type=Path)
    ap.add_argument("--png", type=Path)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        a = frames(args.before, Path(tmp) / "a")
        b = frames(args.after, Path(tmp) / "b")
        if len(a) != len(b):
            print(f"frame counts differ: {len(a)} vs {len(b)}")
            sys.exit(1)
        bad = 0
        for i, (x, y) in enumerate(zip(a, b)):
            diff = int((x != y).sum())
            if diff:
                ys, xs = np.nonzero(x != y)
                print(f"frame {i}: {diff} pixels differ, within x {xs.min()}..{xs.max()} y {ys.min()}..{ys.max()}")
                bad += 1
            if args.png:
                from PIL import Image
                args.png.mkdir(parents=True, exist_ok=True)
                for tag, f in (("a", x), ("b", y)):
                    v = f.astype(np.uint32)
                    rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
                    Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"frame{i}_{tag}.png")
        print(f"{len(a)} oracle frames compared, {bad} differ")
        sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
