#!/usr/bin/env python3
"""Check that depth survives a draw SDK pass that does not use it.

A frame flushed into several passes keeps its depth between them. A middle
pass with no depth-tested records (a HUD, glyphs, rectangles) still loads the
stored depth; it must store it again, not DISCARD it. Otherwise the next
pass loads depth that is no longer valid, and the GPU faults (on the board:
GPU OFFLINE, write timeout). Two flushes after 3D in one frame happen, for
example, when the glyph mask cache evicts twice during a HUD.

The frame: a near red triangle (depth tested), flush; a green rectangle (no
depth), flush; a far blue triangle overlapping the red one, present. The
oracle must accept the frame, and red must stay in front where they overlap.

  python tests/gpu/check_draw_sdk_depth_passes.py --gpu <Nano-20K-GPU checkout>
      [--compiler ../Compiler_For_NARM/narmcc.exe]
"""
import argparse
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_draw_sdk as base  # noqa: E402

ROOT = base.ROOT

PROGRAM = r"""
#include "narm.tch"
#include "narm_gpu_draw.tch"
struct GpuDrawVertex tv[3];
#define RW (NARM_GPU_COLOR_WRITE | NARM_GPU_DEPTH_TEST | NARM_GPU_DEPTH_WRITE)

void set_vertex(struct GpuDrawVertex *v, int x, int y, uint z) {
    v->x = x * 16; v->y = y * 16; v->z = z << 8; v->rgb = 0u; v->u = 0.0f; v->v = 0.0f; v->q = 1.0f;
}

int main(void) {
    gpu_draw_clear(0x000000u);
    // Pass 1: a near red triangle, depth tested and written.
    set_vertex(&tv[0], 100, 100, 1000u); set_vertex(&tv[1], 300, 100, 1000u); set_vertex(&tv[2], 100, 300, 1000u);
    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], RW, NARM_GPU_SHADE_FLAT, 0x0000ffu, 0, 0u, 0u)) return 2;
    gpu_draw_flush();
    // Pass 2: no depth-tested records.
    gpu_draw_rect(10, 10, 49, 49, 0x00ff00u);
    gpu_draw_flush();
    // Pass 3: a far blue triangle overlapping the red one.
    set_vertex(&tv[0], 180, 120, 8000000u); set_vertex(&tv[1], 420, 120, 8000000u); set_vertex(&tv[2], 180, 360, 8000000u);
    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], RW, NARM_GPU_SHADE_FLAT, 0xff0000u, 0, 0u, 0u)) return 3;
    if (!gpu_draw_present()) return 4;
    return 0;
}
"""

RED, GREEN, BLUE, BLACK = 0xF800, 0x07E0, 0x001F, 0x0000


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True, help="Nano-20K-GPU checkout with built oracle objects")
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    args = parser.parse_args()
    out = ROOT / "build/draw-sdk-depth"
    frames_dir = out / "frames"
    frames_dir.mkdir(parents=True, exist_ok=True)
    for old in frames_dir.glob("frame*.raw"):
        old.unlink()
    compiler = args.compiler.resolve()
    source = out / "draw_sdk_depth_passes.tc"
    binary = source.with_suffix(".narm")
    source.write_text(PROGRAM, encoding="utf-8")
    subprocess.run([str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-I", str(compiler.parent),
                    "-I", str(ROOT / "sdk"), "-o", str(binary)], check=True, capture_output=True)
    capture = base.Capture()
    status = base.execute(binary, capture.setup, budget=50_000_000)
    assert status == 0, f"test program failed with code {status}"
    passes = sum(1 for cmd, _ in capture.commands if cmd == 4)   # NARM_GPU_SUBMIT_PASS
    trace = out / "draw_sdk_depth_passes.gdcmd"
    trace.write_bytes(capture.trace())
    replay = base.build_replay(args.gpu.resolve(), out)
    result = subprocess.run([str(replay), str(trace), str(frames_dir)], capture_output=True, text=True)
    if result.returncode != 0:
        print(f"FAIL: the oracle rejected the frame ({result.returncode}): {result.stdout}{result.stderr}".strip())
        sys.exit(1)
    frames = base.load_frames(frames_dir)
    assert len(frames) == 1, len(frames)
    f = frames[0]
    checks = [((150, 200), RED, "red, near, in front of blue"), ((150, 350), BLUE, "blue alone"),
              ((30, 30), GREEN, "the rectangle"), ((400, 500), BLACK, "the clear color")]
    failures = [f"({y},{x}) {what}: {f[y, x]:#06x}, expected {want:#06x}"
                for (y, x), want, what in checks if f[y, x] != want]
    if failures:
        print("FAIL: " + "; ".join(failures))
        sys.exit(1)
    print(f"PASS draw SDK depth across passes: {passes} passes in one frame, depth kept through a pass without depth")


if __name__ == "__main__":
    main()
