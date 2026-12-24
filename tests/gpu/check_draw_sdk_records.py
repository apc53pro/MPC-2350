#!/usr/bin/env python3
"""Check that a large record limit never overruns the GPU's record area.

Frame data alternates between two banks, each with its own record area. A
program may raise GD_MAX_RECORDS far above what fits there: the SDK must then
split the frame into passes, and must not upload a record over the next bank,
the marker record or the assets behind it.

The frame draws 160 x 120 cells of 4 x 4 pixels, each its own colour, as
rectangle records (12 bytes each: 230,400 bytes in all), with and without
part of the staging in on-chip SRAM. The test checks every upload's range,
that the frame needed more than one pass, and every pixel in the oracle.

  python tests/gpu/check_draw_sdk_records.py --gpu <Nano-20K-GPU checkout>
      [--compiler ../Compiler_For_NARM/narmcc.exe] [--replay build/draw-sdk/replay_frames.exe]
"""
import argparse
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_draw_sdk as base  # noqa: E402

ROOT = base.ROOT
BANKS, BANK_BYTES, LISTS, MARKER, MARKER_BYTES = 0x280000, 229344, 4096, 0x2EFFC0, 12

PROGRAM = r"""
#include "narm.tch"
#define GD_MAX_RECORDS 20000u
#define GD_MAX_REFS 20000u
%s
#include "narm_gpu_draw.tch"
int main(void) {
    gpu_draw_clear(0x000000u);
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 160; ++x)
            gpu_draw_rect(x * 4, y * 4, x * 4 + 3, y * 4 + 3, (uint)x | ((uint)(y * 2) << 8) | ((uint)((x ^ y) & 31) << 19));
    if (!gpu_draw_present()) return 4;
    return 0;
}
"""
VARIANTS = {"records in PSRAM": "",
            "hot records and references": "#define GD_HOT_RECORD_WORDS 1000u\n#define GD_HOT_REFS 300u"}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--replay", type=Path)
    args = parser.parse_args()
    out = ROOT / "build/draw-sdk-records"
    frames_dir = out / "frames"
    frames_dir.mkdir(parents=True, exist_ok=True)
    compiler = args.compiler.resolve()
    expected = np.zeros((480, 640), dtype=np.uint16)
    for y in range(120):
        for x in range(160):
            rgb = x | ((y * 2) << 8) | (((x ^ y) & 31) << 19)
            r, g, b = rgb & 255, rgb >> 8 & 255, rgb >> 16 & 255
            expected[y * 4:y * 4 + 4, x * 4:x * 4 + 4] = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
    failures = []
    for name, defines in VARIANTS.items():
        for old in frames_dir.glob("frame*.raw"):
            old.unlink()
        source = out / "draw_sdk_records.tc"
        binary = source.with_suffix(".narm")
        source.write_text(PROGRAM % defines, encoding="utf-8")
        subprocess.run([str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-I", str(compiler.parent),
                        "-I", str(ROOT / "sdk"), "-o", str(binary)], check=True, capture_output=True)
        capture = base.Capture()
        status = base.execute(binary, capture.setup, budget=400_000_000)
        assert status == 0, f"test program failed with code {status}"
        passes = sum(1 for cmd, _ in capture.commands if cmd == 4)
        over = 0
        for cmd, payload in capture.commands:
            if cmd in base.WRITES:
                dest = struct.unpack_from("<I", payload)[0]
                end = dest + len(payload) - 4
                starts = [BANKS, BANKS + BANK_BYTES, MARKER, MARKER + MARKER_BYTES]
                if dest < 0x7fff00 and (dest >= starts[3] or any(dest < at < end for at in starts)):
                    over += 1
        if over:
            failures.append(f"{name}: {over} uploads outside their area")
        if passes < 2:
            failures.append(f"{name}: {passes} pass(es) for 230,400 bytes of records")
        trace = out / "draw_sdk_records.gdcmd"
        trace.write_bytes(capture.trace())
        replay = args.replay.resolve() if args.replay else base.build_replay(args.gpu.resolve(), out)
        result = subprocess.run([str(replay), str(trace), str(frames_dir)], capture_output=True, text=True)
        if result.returncode != 0:
            failures.append(f"{name}: the oracle rejected the frame: {result.stdout}{result.stderr}".strip())
            continue
        wrong = int(np.count_nonzero(base.load_frames(frames_dir)[-1] != expected))
        if wrong:
            failures.append(f"{name}: {wrong} wrong pixels")
        print(f"{name}: {passes} passes")
    if failures:
        print("FAIL: " + "; ".join(failures))
        sys.exit(1)
    print("PASS draw SDK record area: no upload leaves the record area; every pixel matches")


if __name__ == "__main__":
    main()
