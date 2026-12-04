"""Dump real MC10 frames for the Nano GPU frame benchmark.

Runs the production renderer on the host (tests/world_render_fixture.c) over
MC10/saves/New World with interactive face culling, and writes, per camera:
u32 quad count, 18 camera floats, 22 words per quad (20 vertex floats, light
variant, masked) and one tint key per quad (0 atlas, <64 static slot, else
dynamic recipe key). The fixture's biome is constant, so dynamic tint keys
repeat more than in a real world.

Usage (from programs/mc10_narm/tests): python ../tools/gpu_frame_bench/dump_frames.py OUT_DIR
"""
import ctypes as C
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tests'))
from test_world_render import fixture, PROJECT
from test_render_cache import trace, integer

VIEWS = [(0, 0), (90, 0), (180, 25), (270, 10), (45, -30), (0, 60)]


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory)/'renderer_under_test.tc').write_text(
            '#include "'+(PROJECT/'src/mc10_render.tc').as_posix()+'"\n')
        lib = fixture(Path(directory), 'dump', '-DMC10_INTERACTIVE=1')
        assert lib.fixture_rebuild() == 0
        integer(lib, 'mc_render_cull_mode').value = 1
        for yaw, pitch in VIEWS:
            stream = trace(lib, yaw, pitch, .5, 1)[0]
            n = len(stream)//88
            tints = bytes((C.c_uint32*65536).in_dll(lib, 'fixture_tint_trace'))[:n*4]
            camera = bytes((C.c_float*18).in_dll(lib, 'mc_render_camera'))
            (out/f'frame_{yaw}_{pitch}.bin').write_bytes(struct.pack('<I', n)+camera+stream+tints)
            print(f'view {yaw},{pitch}: {n} quads', flush=True)


if __name__ == '__main__':
    main()
