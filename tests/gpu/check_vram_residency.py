"""Run Thumb draw loops and assert that warmed GPU assets stay resident."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "programs/mc10_narm/tests"))
from player_arm import execute

GLYPH_CASE = """
#include "narm.tch"
#define GD_MAX_RECORDS 2u
#include "narm_gpu_draw.tch"
uint glyph[2] = {0xf8101010u, 0x80000000u};
int main(void) {
    for (int frame=0; frame<4; ++frame) {
        if (frame == 2) glyph[0] ^= 0x80000000u;
        if (frame == 3) gpu_draw_invalidate_assets();
        gpu_draw_clear(0);
        for (int i=0; i<3; ++i) gpu_draw_mask(20*frame+10*i, 20, 5, 7, glyph, 2, 0xffffff);
        if (!gpu_draw_present_pointer(1+frame, 1, 1)) return 1;
    }
    return 0;
}
"""

PREVIEW_CASE = """
#define main unused_filemgr_main
#include "filemgr640.tc"
#undef main
int main(void) {
    initImagePalette();
    imageWidth=256; imageHeight=64; imageCacheRowBytes=128;
    imageCachePayloadBytes=8192; imageCacheReady=1; imageCenterX=128;
    invalidateImageBlocks();
    for (int frame=0; frame<5; ++frame) {
        if (frame == 1) imageCenterX += 20;
        if (frame == 2) imageScale = 384;
        if (frame == 3) imageScale = 128; // New mip level.
        if (frame == 4) imageScale = 256; // Reuse level 1.
        gpu_draw_clear(0);
        drawRenderableImage();
        if (imageDrawError || !gpu_draw_present()) return 1;
    }
    return 0;
}
"""


class Capture:
    def __init__(self):
        self.glyph_bytes = self.cursor_bytes = self.preview_bytes = self.file_reads = 0
        self.back = 1
        self.heap = bytearray(0x800000)
        self.frames = []
        self.preview_addresses = set()

    def setup(self, cpu, ctx):
        gpu_api, file_api = ctx+0x200, ctx+0x300
        gpu, file, get = ctx+0x1c00, ctx+0x1c10, ctx+0x1c20
        core_api = ctx+0x100
        for address, value in ((ctx+8, core_api), (ctx+56, gpu_api), (ctx+64, file_api),
                               (gpu_api+8, gpu|1), (file_api+8, file|1), (core_api+28, get|1)):
            cpu.mem_write(address, struct.pack("<I", value))
        for address in (gpu, file, get):
            cpu.mem_write(address, b"\x70\x47")

        def hook(uc, address, _size, _data):
            cmd, ptr, words = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            result = 0
            if address == get:
                result = {0x300: file_api, 0x500: gpu_api}[cmd]
            else:
                args = struct.unpack(f"<{words}I", uc.mem_read(ptr, words*4)) if words else ()
                if address == file:
                    assert cmd == 6 and len(args) == 5
                    uc.mem_write(args[1], bytes([0x42])*args[3])
                    self.file_reads += 1
                    result = args[3]
                elif cmd == 0x100:
                    result = self.back
                elif cmd in (3, 0x10B):
                    dest, src, length = args
                    self.heap[dest:dest+length] = uc.mem_read(src, length)
                    if 0x2f0000 <= dest < 0x600000:
                        self.glyph_bytes += length
                    elif 0x600000 <= dest < 0x7f8000:
                        self.preview_bytes += length
                        self.preview_addresses.add(dest & ~0x7fff)
                    elif dest == 0x7fff80:
                        self.cursor_bytes += length
                elif cmd == 8:
                    uc.mem_write(args[2], bytes(args[1]))
                elif cmd == 7:
                    assert args[0] == self.back
                    self.back ^= 1
                    self.frames.append((self.glyph_bytes, self.cursor_bytes,
                                        self.preview_bytes, self.file_reads))
                else:
                    assert cmd in (4, 5, 6), cmd
            uc.reg_write(UC_ARM_REG_R0, result)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, hook, begin=gpu, end=get)


def run(compiler, work, name, fixture, includes):
    source = work / f"{name}.tc"
    binary = source.with_suffix(".narm")
    source.write_text(fixture, encoding="utf-8")
    args = [str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-o", str(binary)]
    for path in includes:
        args.extend(("-I", str(path)))
    subprocess.run(args, check=True)
    capture = Capture()
    assert execute(binary, capture.setup) == 0
    return capture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as temp:
        work = Path(temp)
        includes = [compiler.parent, ROOT / "sdk"]
        glyph = run(compiler, work, "glyph", GLYPH_CASE, includes)
        assert glyph.frames == [(512,108,0,0),(512,108,0,0),(1024,108,0,0),(1536,216,0,0)]
        preview = run(compiler, work, "preview", PREVIEW_CASE,
                      [ROOT / "programs/filemgr", *includes])
        assert [frame[2] for frame in preview.frames] == [65536,65536,65536,98304,98304]
        assert [frame[3] for frame in preview.frames] == [2]*5
        assert all(preview.heap[addr:addr+4] == b"\x00\xf8\x15\x00" or
                   preview.heap[addr:addr+4] == b"\x00\xf8\x00\xf8"
                   for addr in preview.preview_addresses)
    print("PASS VRAM residency across glyph batches, redraws, pointer moves, pan, zoom and focus loss")


if __name__ == "__main__":
    main()
