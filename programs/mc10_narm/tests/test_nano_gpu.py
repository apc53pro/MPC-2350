"""Capture real NARM Thumb submissions and check GPU heap, records and pass semantics."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

from gpu_records import COLOR, DEPTH_TEST, DEPTH_WRITE, KEYED, SPRITE, TRIANGLE, records_of
from player_arm import execute

PROJECT = Path(__file__).resolve().parents[1]
FRAME = """
#include "narm.tch"
#include "src/mc10_types.tc"
#include "src/mc10_gpu.tc"

uint atlas[16*16384];
uint pixels[2]={0x1ce003ffu,0x0000fcffu};
uint mask[1]={0xb8000000u};
float camera[18]={1,0,0,0, 0,1,0,0, 0,0,1,0, 120,120,160,120,.05f,48};
float wall[20]={-1,1,2,0,0, 1,1,2,8,0, 1,-1,2,8,8, -1,-1,2,0,8};
float crossing[20]={-1,1,0.5f,0,0, 1,1,2,8,0, 1,-1,2,8,8, -1,-1,0.5f,0,8};

int main(void) {
#ifdef MC_GPU_HAS_UI_SKIP
    mc_gpu_ui_skip_enabled=0; /* exact pass contents; dirty tiles: tools/play_profile */
#endif
    int i;
    if (!mc_gpu_check()) return 10;
    for(i=0;i<1024;++i) atlas[i]=0x1c1c1c1cu;
    mc_gpu_invalidate_atlas(atlas);
    mc_gpu_clear(3);
    mc_gpu_world_quad(wall,atlas,0,256,256,0,camera,0xffffffu);
    mc_gpu_world_quad(crossing,atlas,0,256,256,0,camera,0xffffffu);
    if (mc_gpu_clear_depth()) return 11;
    mc_gpu_blit_masked(-1,10,3,2,pixels,mask);
    mc_gpu_rect(10,10,10,10,224);
    if (mc_gpu_present()) return 12;
    mc_gpu_clear(3);
    mc_gpu_world_quad(wall,atlas,0,256,256,0,camera,0xffffffu);
    mc_gpu_blit_masked(-1,10,3,2,pixels,mask);
    if (mc_gpu_present()) return 13;
    mc_gpu_clear(0);
    for(i=0;i<56;++i) mc_gpu_rect(0,0,319,239,(uint)i);
    if (mc_gpu_present()) return 14;
    return 0;
}
"""

RGB565_FRAME = """
#include "narm.tch"
#include "src/mc10_types.tc"
#include "src/mc10_gpu.tc"
uint pixels[4]={0x00010a65u,0x00007beeu,0x2ba717d2u,0x00006ca3u};
uint mask[1]={0xec000000u};
uint sky[256];
float camera[18]={1,0,0,0, 0,1,0,0, 0,0,1,0, 120,120,160,120,.05f,48};
float wall[20]={-1,1,2,0,0, 1,1,2,8,0, 1,-1,2,8,8, -1,-1,2,0,8};
int main(void) {
#ifdef MC_GPU_HAS_UI_SKIP
    mc_gpu_ui_skip_enabled=0; /* exact pass contents; dirty tiles: tools/play_profile */
#endif
    if (!mc_gpu_check()) return 2;
    for(int i=0;i<2;++i) {
        mc_gpu_clear(MC_GPU_COLOR565|0x0821u);
        mc_gpu_blit_masked(-1,10,3,2,pixels,mask);
        if(mc_gpu_present()) return 1;
    }
    mc_gpu_clear(0);
    for(int i=0;i<112;++i) mc_gpu_rect(0,0,319,239,(uint)i);
    if(mc_gpu_present()) return 3;
    /* The sky textures stay in the GPU: only the first frame sends them. */
    for (int i=0;i<256;++i) sky[i]=0xffffu;
    for (int i=0;i<3;++i) {
        mc_gpu_clear(0);
        mc_occ_reset();
        if (!mc_gpu_sky_begin(0)) return 15;
        if (!mc_gpu_sky_resident(0)) mc_gpu_sky_texture(0,256,1,sky,0);
        mc_gpu_world_quad(wall,(const uint *)0,0,256,1,MC_GPU_SKY_QUAD|MC_GPU_NO_DEPTH,camera,0xffffffu);
        if (mc_gpu_present()) return 16;
    }
    return 0;
}
"""


def pack(*words):
    return struct.pack(f"<{len(words)}I", *words)


def read(data, offset, count):
    return struct.unpack_from(f"<{count}I", data, offset)


def rgb565(color):
    r, g, b = (color >> 5)*255//7, (color >> 2 & 7)*255//7, (color & 3)*85
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


class Capture:
    def __init__(self, asset_base=0x790000, features=255, atlas_base=0x390000):
        self.memory = bytearray(0x800000)
        self.back = 1
        self.passes = []
        self.frames = []
        self.features = features
        self.atlas_base = atlas_base
        self.depth_valid = True
        self.fences = 0
        self.pending = False
        self.drawing = None  # the bank of the pass that may still be drawing
        self.strips = 0
        self.atlas_bytes = 0
        self.asset_bytes = 0
        self.asset_base = asset_base
        self.colors = {}
        self.depths = {}
        self.samples = [(0,20), (2,20), (0,22), (2,22), (20,20),
                        (320,240), (400,340), (639,479), (0,0), (2,0)]

    def validate_pass(self, address):
        (_, back, clear, color, depth, _, _, _), bins, records = records_of(self.memory, address)
        assert back == self.back
        assert not (clear & 4) or (self.features & 0x100)
        assert clear & 2 or self.depth_valid
        if clear & 1:
            self.colors = dict.fromkeys(self.samples, color)
        if clear & 2:
            self.depths = dict.fromkeys(self.samples, depth)
        for order in bins:
            assert all(a & 0x7fffff < b & 0x7fffff for a, b in zip(order, order[1:])), order
        for word, record in records.items():
            x0, y0, x1, y1 = record.box()
            assert 0 <= x0 < x1 <= 640 and 0 <= y0 < y1 <= 480 and not record.scissor
            box = {y*20+x for y in range(y0//32, (y1-1)//32+1) for x in range(x0//32, (x1-1)//32+1)}
            listed = {i for i, items in enumerate(bins) if word in items}
            # A triangle skips the tiles of its box that it cannot touch.
            assert listed == box if record.kind != TRIANGLE else listed <= box
            self.strips += record.strip
        for x, y in self.samples:
            listed = bins[(y//32)*20 + x//32]
            for word, record in records.items():
                if record.covers(x, y):
                    assert word in listed, ('a covered tile is not listed', x, y)
            for word in listed:
                self.sample(records[word], x, y)
        self.passes.append((clear, sum(1 + record.strip for record in records.values())))
        self.depth_valid = not (clear & 4)

    def sample(self, r, x, y):
        if not r.covers(x, y):
            return
        if r.depth:
            depth = min(0xffffff, max(0, round(r.plane('depth', x, y))))
            assert r.function == 1  # LEQUAL
            if r.state & DEPTH_TEST and depth > self.depths[x, y]:
                return
        if r.texture is not None:
            u, v = (int(t // 1) for t in r.texel(x, y))
            if r.kind == SPRITE:
                assert 0 <= u < r.width and 0 <= v < r.height
            u, v = min(r.width-1, max(0, u)), min(r.height-1, max(0, v))
            color, = struct.unpack_from("<H", self.memory, r.texture + v*r.pitch + u*2)
            if r.state & KEYED and color == r.key:
                return
        else:
            red, green, blue = r.color & 255, (r.color >> 8) & 255, r.color >> 16
            color = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        if r.state & COLOR:
            self.colors[x, y] = color
        if r.state & DEPTH_WRITE:
            self.depths[x, y] = depth

    def install(self, cpu, ctx):
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                                       UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        entry, table = ctx+0x1c00, ctx+0x200
        cpu.mem_write(entry,b"\x70\x47")
        cpu.mem_write(ctx+56,pack(table))
        cpu.mem_write(table+8,pack(entry|1))
        def hook(uc, address, size, data):
            command = uc.reg_read(UC_ARM_REG_R1)
            args = read(uc.mem_read(uc.reg_read(UC_ARM_REG_R2), uc.reg_read(UC_ARM_REG_R3)*4),0,
                        uc.reg_read(UC_ARM_REG_R3)) if uc.reg_read(UC_ARM_REG_R3) else ()
            result = 0
            if command == 1:
                uc.mem_write(args[0],pack(0x20080400,0x800000,0x258000,1024,100,1048576,
                                         0,0,0,0,0,0,0,640,480,self.features))
            elif command == 0x100:
                result = self.back
            elif command in (3, 0x10b):
                dst,src,length = args
                if command == 3:
                    assert not self.pending, "plain upload before the pass fence"
                else:
                    assert (dst-0x280000)//0x59000 not in (self.drawing, 2), "upload into a pass that is drawing"
                assert 0x280000 <= dst <= 0x800000-length and 0 < length <= 956
                chunk = bytes(uc.mem_read(src,length))
                self.memory[dst:dst+length] = chunk
                if self.atlas_base <= dst < self.asset_base:
                    self.atlas_bytes += length
                if self.asset_base <= dst < 0x800000:
                    self.asset_bytes += length
            elif command == 4:
                assert not self.pending, "new pass before the previous fence"
                self.validate_pass(args[0])
                self.pending = True
                self.drawing = (args[0]-0x280000)//0x59000
            elif command == 6:
                assert self.pending
                self.fences += 1
                self.pending = False
                self.drawing = None
            elif command == 7:
                assert not self.pending and args[0] == self.back
                self.frames.append((self.colors.copy(),self.depths.copy(),self.atlas_bytes,self.asset_bytes))
                self.back ^= 1
            else:
                raise AssertionError(command)
            uc.reg_write(UC_ARM_REG_R0,result)
            uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        cpu.hook_add(UC_HOOK_CODE,hook,begin=entry,end=entry)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler",type=Path,required=True)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mc10-gpu-") as temporary:
        source = Path(temporary)/"frame.tc"
        source.write_text(FRAME,encoding="utf-8")
        image = source.with_suffix(".narm")
        subprocess.run([str(options.compiler.resolve()),str(source),"-I",str(PROJECT),
                        "-O3","--legacy-float-literals","--stack-bytes","32768","-o",str(image)],check=True)
        gpu = Capture()
        assert execute(image,gpu.install) == 0
        current_gpu = Capture(features=511)
        assert execute(image,current_gpu.install) == 0
        source.write_text(RGB565_FRAME, encoding="utf-8")
        subprocess.run([str(options.compiler.resolve()),str(source),"-I",str(PROJECT),
                        "-O3","--legacy-float-literals","-DMC10_RGB565_ASSETS=1","-o",str(image)],check=True)
        native = Capture(asset_base=0x568000,features=511,atlas_base=0x528000)
        assert execute(image,native.install) == 0
    # The hand's depth clear is a D24 partition, not a second pass.
    assert [flags for flags,_ in gpu.passes] == [3,3,3,0], gpu.passes
    assert gpu.strips
    assert current_gpu.passes == gpu.passes
    assert current_gpu.frames == gpu.frames
    assert all(case.fences == len(case.passes) for case in (gpu,current_gpu,native))
    first, depth, uploaded, ui_bytes = gpu.frames[0]
    assert [first[p] for p in gpu.samples[:5]] == list(map(rgb565,[28,224,255,28,224])), first
    # World depth stays in [1/256,1]: no separate clear pass for the hand.
    assert first[320,240] == rgb565(28) and 0x10000 <= depth[320,240] < 0xffffff
    second, depth, reused, reused_ui = gpu.frames[1]
    assert second[320,240] == rgb565(28) and depth[320,240] < 0xffffff
    assert uploaded == reused == 8192
    assert ui_bytes == reused_ui == 16
    assert set(gpu.frames[2][0].values()) == {rgb565(55)}
    # 16 bytes of the keyed image and 256 sky texels, each sent once.
    assert [frame[3] for frame in native.frames] == [16,16,16,528,528,528]
    assert all(frame[0][320,240] == 0xffff for frame in native.frames[3:]), native.frames[3][0]
    # 12,288 tile references per pass (MC_GPU_REF_LIMIT): 112 full-screen
    # rectangles (300 references each) split 40 + 40 + 32.
    assert native.passes == [(3,2),(3,2),(3,40),(0,40),(0,32),(3,2),(3,2),(3,2)], native.passes
    assert set(native.frames[2][0].values()) == {rgb565(111)}
    for color, _, _, _ in native.frames[:2]:
        assert [color[p] for p in native.samples[:5]] == [0x0001,0x7bee,0x2ba7,0x6ca3,0x0821]
    print("Nano GPU Thumb passes: ordered bins, clipped keyed blit, perspective depth,"
          " pass fences, atlas and sprite reuse, RGB565, resident sky,"
          " capacity split and presentation PASS")


if __name__ == "__main__":
    main()
