#!/usr/bin/env python3
"""Check that the draw SDK bins triangles exactly and joins fans into strips.

A triangle's bounding box can cover many tiles the triangle never touches:
a long diagonal sliver's box is the whole screen. Each such reference costs
the GPU a reference and record fetch and the start of its setup, only to be
rejected there. The SDK must keep a triangle only in the tiles the GPU's own
tile test can pass (each edge evaluated at the window corner where it is
largest), and must never drop a tile the triangle covers. Two triangles of a
fan share one strip record, binned by the outline of both.

The frame draws flat triangles on black: a thin sliver across the screen, a
large right triangle, a triangle reaching past the right edge, a tiny one
inside a tile, and a pentagon as a fan of three. From the frame's uploads (tile table, lists,
records) the test checks:

  * every reference passes the GPU's tile test (none is wasted);
  * every tile in which a triangle covers a pixel centre references it;
  * the oracle's pixels: each triangle's colour well inside it, black well
    outside.

  python tests/gpu/check_draw_sdk_binning.py --gpu <Nano-20K-GPU checkout>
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
GD_TABLE = 0x280020

# Q4 vertices (x, y) of each triangle and its 0xBBGGRR colour. Vertices sit
# off pixel centres (+3/16) so no edge passes exactly through a centre.
TRIANGLES = [
    (((3 * 16 + 3, 5 * 16 + 3), (636 * 16 + 3, 470 * 16 + 3), (630 * 16 + 3, 474 * 16 + 3)), 0x0000ff),
    (((40 * 16 + 3, 200 * 16 + 3), (40 * 16 + 3, 440 * 16 + 3), (330 * 16 + 3, 440 * 16 + 3)), 0x00ff00),
    (((450 * 16 + 3, 40 * 16 + 3), (900 * 16 + 3, 90 * 16 + 3), (470 * 16 + 3, 190 * 16 + 3)), 0xff0000),
    (((500 * 16 + 3, 300 * 16 + 3), (509 * 16 + 3, 302 * 16 + 3), (503 * 16 + 3, 309 * 16 + 3)), 0xffff00),
]
PENTAGON = [(p * 16 + 3, q * 16 + 3) for p, q in ((200, 40), (330, 30), (400, 120), (300, 190), (190, 150))]
TRIANGLES += [((PENTAGON[0], PENTAGON[i], PENTAGON[i + 1]), 0xff00ff) for i in (1, 2, 3)]
RECORDS = 6  # The pentagon takes a strip and a triangle.

PROGRAM_HEAD = r"""
#include "narm.tch"
#include "narm_gpu_draw.tch"
int main(void) {
    gpu_draw_clear(0x000000u);
"""
PROGRAM_TAIL = r"""
    if (!gpu_draw_present()) return 4;
    return 0;
}
"""


def program():
    lines = []
    for (a, b, c), rgb in TRIANGLES:
        lines.append(f"    gpu_draw_vertex_triangle({a[0]}, {a[1]}, 256u, {b[0]}, {b[1]}, 256u, "
                     f"{c[0]}, {c[1]}, 256u, NARM_GPU_COLOR_WRITE, 0x{rgb:06x}u, 0);")
    return PROGRAM_HEAD + "\n".join(lines) + PROGRAM_TAIL


def edges(xs, ys):
    """(a, b, c) per edge of a convex outline, positive inside, for
    E = a*x + b*y + c in Q4."""
    area = (xs[1] - xs[0]) * (ys[2] - ys[0]) - (ys[1] - ys[0]) * (xs[2] - xs[0])
    s = 1 if area > 0 else -1
    out = []
    n = len(xs)
    for i in range(n):
        ax, ay, bx, by = xs[i], ys[i], xs[(i + 1) % n], ys[(i + 1) % n]
        out.append((-(by - ay) * s, (bx - ax) * s, s * ((by - ay) * ax - (bx - ax) * ay)))
    return out


def tile_test(es, x0, y0, x1, y1):
    """The GPU's tile test: every edge, at the window's pixel centre where it
    is largest, is not negative (window = pixels x0..x1-1, y0..y1-1)."""
    cx0, cx1, cy0, cy1 = x0 * 16 + 8, (x1 - 1) * 16 + 8, y0 * 16 + 8, (y1 - 1) * 16 + 8
    return all(a * (cx1 if a > 0 else cx0) + b * (cy1 if b > 0 else cy0) + c >= 0 for a, b, c in es)


def coverage(es, x0, y0, x1, y1):
    px, py = np.meshgrid(np.arange(x0, x1) * 16 + 8, np.arange(y0, y1) * 16 + 8)
    inside = np.ones(px.shape, bool)
    for a, b, c in es:
        inside &= a * px + b * py + c >= 0
    return inside


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True, help="Nano-20K-GPU checkout with built oracle objects")
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--replay", type=Path, help="an already built replay_frames tool (a fresh build "
                        "currently fails at gpu.begin; build/draw-sdk/replay_frames.exe works)")
    args = parser.parse_args()
    out = ROOT / "build/draw-sdk-binning"
    frames_dir = out / "frames"
    frames_dir.mkdir(parents=True, exist_ok=True)
    for old in frames_dir.glob("frame*.raw"):
        old.unlink()
    compiler = args.compiler.resolve()
    source = out / "draw_sdk_binning.tc"
    binary = source.with_suffix(".narm")
    source.write_text(program(), encoding="utf-8")
    subprocess.run([str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-I", str(compiler.parent),
                    "-I", str(ROOT / "sdk"), "-o", str(binary)], check=True, capture_output=True)
    capture = base.Capture()
    status = base.execute(binary, capture.setup, budget=50_000_000)
    assert status == 0, f"test program failed with code {status}"

    mem = {}
    for cmd, payload in capture.commands:
        if cmd in base.WRITES:
            dest = struct.unpack_from("<I", payload)[0]
            for k in range(0, len(payload) - 4, 4):
                mem[dest + k] = struct.unpack_from("<I", payload, 4 + k)[0]
    word = lambda a: mem.get(a, 0)
    failures = []
    refs = {}            # tile-list entry -> set of tiles
    for t in range(300):
        lst, count = word(GD_TABLE + t * 8), word(GD_TABLE + t * 8 + 4)
        for k in range(count):
            rec = word(lst + 4 * k)
            if word(rec & 0x7fffff) >> 24 & 3 == 0:
                refs.setdefault(rec, set()).add(t)
    if len(refs) != RECORDS:
        failures.append(f"{len(refs)} triangle records referenced, expected {RECORDS}")
    wasted = missing = total = 0
    for rec, tiles in refs.items():
        strip = word(rec & 0x7fffff) >> 26 & 1
        words = rec >> 24
        if words != 4 + strip:
            failures.append(f"a flat triangle record has {words} words")
        # A strip's triangles are (0, 1, 2) and (1, 2, 3): its outline is 0, 1, 3, 2.
        v = [word((rec & 0x7fffff) + 4 + 4 * i) for i in ((0, 1, 3, 2) if strip else range(3))]
        xs, ys = [p & 0x3fff for p in v], [p >> 16 & 0x3fff for p in v]
        es = edges(xs, ys)
        left, right = max(0, min(xs) + 7 >> 4), min(640, max(xs) + 8 >> 4)
        top, bottom = max(0, min(ys) + 7 >> 4), min(480, max(ys) + 8 >> 4)
        for t in range(300):
            tx, ty = t % 20, t // 20
            x0, x1 = max(left, tx * 32), min(right, tx * 32 + 32)
            y0, y1 = max(top, ty * 32), min(bottom, ty * 32 + 32)
            nonempty = x0 < x1 and y0 < y1
            if t in tiles:
                total += 1
                if not nonempty or not tile_test(es, x0, y0, x1, y1):
                    wasted += 1
            elif nonempty and coverage(es, x0, y0, x1, y1).any():
                missing += 1
    if wasted:
        failures.append(f"{wasted} of {total} references fail the GPU's tile test (wasted)")
    if missing:
        failures.append(f"{missing} tiles covered by a triangle have no reference to it (lost pixels)")

    trace = out / "draw_sdk_binning.gdcmd"
    trace.write_bytes(capture.trace())
    replay = args.replay.resolve() if args.replay else base.build_replay(args.gpu.resolve(), out)
    result = subprocess.run([str(replay), str(trace), str(frames_dir)], capture_output=True, text=True)
    if result.returncode != 0:
        print(f"FAIL: the oracle rejected the frame ({result.returncode}): {result.stdout}{result.stderr}".strip())
        sys.exit(1)
    frames = base.load_frames(frames_dir)
    f = frames[-1]
    image = np.zeros((480, 640), dtype=np.int64) - 1          # -1: not decided (near an edge)
    solid = np.zeros((480, 640), bool)
    for (a, b, c), rgb in TRIANGLES:
        xs, ys = [a[0], b[0], c[0]], [a[1], b[1], c[1]]
        es = edges(xs, ys)
        px, py = np.meshgrid(np.arange(640) * 16 + 8, np.arange(480) * 16 + 8)
        inside, outside = np.ones(px.shape, bool), np.zeros(px.shape, bool)
        for ea, eb, ec in es:
            d = (ea * px + eb * py + ec) / np.hypot(ea, eb)    # Q4 distance to the edge
            inside &= d >= 24                                  # 1.5 pixels inside every edge
            outside |= d <= -24
        r, g, bl = rgb & 0xff, (rgb >> 8) & 0xff, (rgb >> 16) & 0xff
        image[inside] = ((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3)
        solid |= ~outside
    image[~solid] = 0
    decided = image >= 0
    wrong = int(np.count_nonzero(f[decided] != image[decided]))
    if wrong:
        failures.append(f"{wrong} pixels differ from the expected triangles")
    if failures:
        print("FAIL: " + "; ".join(failures))
        sys.exit(1)
    print(f"PASS draw SDK binning: {total} references, none wasted, no covered tile missed; "
          f"{int(decided.sum())} pixels match")


if __name__ == "__main__":
    main()
