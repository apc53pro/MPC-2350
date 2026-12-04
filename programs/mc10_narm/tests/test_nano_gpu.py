"""Capture real NARM Thumb submissions and check GPU heap and pass semantics."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

from player_arm import execute

PROJECT = Path(__file__).resolve().parents[1]
FRAME = """
#include "narm.tch"
#include "src/mc10_types.tc"
#include "src/mc10_gpu.tc"

uint atlas[16*16384];
uint pixels[2]={0x1ce003ffu,0x0000fcffu};
uint mask[1]={0xb8000000u};
uint sky[76800];
uint touched[10]={0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,0xfffu};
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
    for (i=0;i<5;++i) {
        mc_gpu_clear(0);
        if (i==1) sky[0]=0x00ffffffu;
        if (i==3) sky[1]=0x00ffffffu;
        if (i==4) {
            for(int y=16;y<32;++y)
                for(int x=16;x<48;++x) sky[y*320+x]=0x000000ffu;
        }
        mc_gpu_sky(sky,sky[319],touched);
        if (mc_gpu_present()) return 15;
    }
    return 0;
}
"""

RGB565_FRAME = """
#include "narm.tch"
#include "src/mc10_types.tc"
#include "src/mc10_gpu.tc"
uint pixels[4]={0x00010a65u,0x00007beeu,0x2ba717d2u,0x00006ca3u};
uint mask[1]={0xec000000u};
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


def upload_encoding(address, data):
    # The capture format for the optional FPGA/reference replay is the wire
    # protocol, with literal words. Firmware may choose shorter encodings.
    result = bytearray(pack(address, len(data)))
    for offset in range(0, len(data), 16):
        group = data[offset:offset+16]
        result.append((1 << (len(group)//2))-1)
        result.extend(group)
    return result


class Capture:
    def __init__(self, asset_base=0x790000, features=255, atlas_base=0x390000):
        self.memory = bytearray(0x800000)
        self.back = 1
        self.passes = []
        self.frames = []
        self.wire = bytearray()
        self.seq = 0
        self.features = features
        self.atlas_base = atlas_base
        self.depth_valid = True
        self.fences = 0
        self.pending = False
        self.depth_records = []
        self.atlas_bytes = 0
        self.asset_bytes = 0
        self.asset_base = asset_base
        self.colors = {}
        self.depths = {}
        self.samples = [(0,20), (2,20), (0,22), (2,22), (20,20),
                        (320,240), (400,340), (639,479), (0,0), (2,0), (36,36), (94,36)]

    def packet(self, opcode, payload):
        self.seq += 1
        self.wire.extend(struct.pack("<IBBHII", 0x5550474e, 0, 3, opcode, len(payload), self.seq))
        self.wire.extend(payload)

    def validate_pass(self, address):
        magic, back, clear, color, depth, table, count, reserved = read(self.memory, address, 8)
        assert (magic, back, count, reserved) == (0x3153504e, self.back, 300, 0)
        assert not (clear & 4) or (self.features & 0x100)
        assert clear & 2 or self.depth_valid
        if clear & 1:
            self.colors = dict.fromkeys(self.samples, color)
        if clear & 2:
            self.depths = dict.fromkeys(self.samples, depth)
        records = {}
        bins = []
        for tile in range(count):
            refs, size = read(self.memory, table + tile*8, 2)
            assert (refs == 0) == (size == 0)
            order = read(self.memory, refs, size)
            assert all(a < b for a,b in zip(order,order[1:])), order
            bins.append(order)
            for pointer in order:
                if pointer not in records:
                    header, = read(self.memory, pointer, 1)
                    assert (header >> 8) & 255 == 2
                    words = (80, 20, 22, 20)[header & 255]
                    records[pointer] = read(self.memory, pointer, words)
        for pointer, record in records.items():
            x0,y0,x1,y1 = record[8:12]
            assert 0 <= x0 < x1 <= 640 and 0 <= y0 < y1 <= 480
            required = {y*20+x for y in range(y0//32,(y1-1)//32+1)
                        for x in range(x0//32,(x1-1)//32+1)}
            assert {i for i, items in enumerate(bins) if pointer in items} == required
            assert record[4:8] == (0,0,640,480)
            if (record[0] & 255) == 0:
                x0q,y0q,x1q,y1q,x2q,y2q = record[20:26]
                assert (x1q-x0q)*(y2q-y0q) > (x2q-x0q)*(y1q-y0q)
                if record[0] & 0x20000:
                    self.depth_records.append(record)
        for x,y in self.samples:
            for pointer in bins[(y//32)*20+x//32]:
                self.sample(pointer, records[pointer], x, y)
        self.passes.append((clear, len(records)))
        self.depth_valid = not (clear & 4)

    def sample(self, pointer, r, x, y):
        x0,y0,x1,y1 = r[8:12]
        if not (x0 <= x < x1 and y0 <= y < y1):
            return
        flags, mode = r[:2]
        if flags & 255 == 0:
            for i in range(3):
                a,b,c,inclusive = struct.unpack_from("<iiiI", self.memory, pointer + 104 + i*16)
                if a*(x*16+8) + b*(y*16+8) + c < 1-inclusive:
                    return
        def plane(i):
            start, dx, dy = struct.unpack_from("<qqq", self.memory, pointer+152+i*24)
            return start + dx*(x-x0) + dy*(y-y0)
        depth = (min(0xffffff,max(0,round(plane(0)/65536)))
                 if flags & 255 == 0 else r[16])
        if flags & 0x20000 and depth >= self.depths[x,y]:
            return
        if mode & 0x40000:
            base,width,height,pitch = r[12:16]
            assert pitch == width*2 and base % 4 == 0
            if flags & 255 == 3:
                u,v = r[17]+x-x0,r[18]+y-y0
                assert 0 <= u < width and 0 <= v < height
            else:
                q = plane(4)
                assert 1<<29 <= q <= 1<<37
                u = min(width-1,max(0,(plane(5)<<10)//q))
                v = min(height-1,max(0,(plane(6)<<10)//q))
            color, = struct.unpack_from("<H",self.memory,base+v*pitch+u*2)
            if flags & 0x80000 and color == r[3]:
                return
        else:
            red,green,blue = r[2]&255,(r[2]>>8)&255,(r[2]>>16)&255
            color = ((red>>3)<<11)|((green>>2)<<5)|(blue>>3)
        if flags & 0x10000:
            self.colors[x,y] = color
        if flags & 0x40000:
            self.depths[x,y] = depth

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
                uc.mem_write(args[0],pack(0x20080300,0x800000,0x258000,1024,320,1048576,
                                         0,0,0,0,0,0,0,640,480,self.features))
            elif command == 0x100:
                result = self.back
            elif command == 3:
                assert not self.pending, "upload before the pass fence"
                dst,src,length = args
                assert 0x280000 <= dst <= 0x800000-length and 0 < length <= 956
                chunk = bytes(uc.mem_read(src,length))
                self.memory[dst:dst+length] = chunk
                if self.atlas_base <= dst < self.asset_base:
                    self.atlas_bytes += length
                if self.asset_base <= dst < 0x800000:
                    self.asset_bytes += length
                self.packet(3,upload_encoding(dst,chunk))
            elif command == 4:
                assert not self.pending, "new pass before the previous fence"
                self.validate_pass(args[0])
                self.pending = True
                self.packet(4,pack(*args))
            elif command == 6:
                assert self.pending
                self.fences += 1
                self.pending = False
                self.packet(6,pack(*args))
            elif command == 7:
                assert not self.pending and args[0] == self.back
                self.frames.append((self.colors.copy(),self.depths.copy(),self.atlas_bytes,self.asset_bytes))
                self.back ^= 1
                self.packet(7,pack(*args))
            else:
                raise AssertionError(command)
            uc.reg_write(UC_ARM_REG_R0,result)
            uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
        cpu.hook_add(UC_HOOK_CODE,hook,begin=entry,end=entry)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler",type=Path,required=True)
    parser.add_argument("--capture",type=Path)
    parser.add_argument("--baseline",type=Path)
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
                        "-O3","-DMC10_RGB565_ASSETS=1","-o",str(image)],check=True)
        native = Capture(asset_base=0x568000,features=511,atlas_base=0x528000)
        assert execute(image,native.install) == 0
        if options.baseline:
            backend=options.baseline.resolve().as_posix()
            source.write_text(FRAME.replace("src/mc10_gpu.tc",backend),encoding="utf-8")
            subprocess.run([str(options.compiler.resolve()),str(source),"-I",str(PROJECT),
                            "-O3","--legacy-float-literals","-o",str(image)],check=True)
            old=Capture()
            assert execute(image,old.install)==0
            assert old.depth_records==gpu.depth_records
    # The hand's depth clear is a D24 partition, not a second pass.
    assert [flags for flags,_ in gpu.passes] == [3,3,3,0,3,3,3,3,3], gpu.passes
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
    # A changed sky tile is re-sent whole (per-tile checksum, no shadow copy).
    assert [frame[3] - ui_bytes for frame in gpu.frames[3:]] == [0,512,512,1024,1024]
    assert [count for _,count in gpu.passes[-5:]] == [0,2,2,2,3]
    assert [gpu.frames[i][0][0,0] for i in range(3,8)] == [0,65535,65535,65535,65535]
    assert gpu.frames[6][0][2,0] == 65535
    assert gpu.frames[-1][0][36,36] == gpu.frames[-1][0][94,36] == 0xf800
    assert [frame[3] for frame in native.frames] == [16,16,16]
    # 32,768 tile references per pass in the RGB565 layout: 112 full-screen
    # rectangles (300 references each) split 109 + 3.
    assert native.passes == [(3,2),(3,2),(3,109),(0,3)]
    assert set(native.frames[-1][0].values()) == {rgb565(111)}
    for color, _, _, _ in native.frames[:2]:
        assert [color[p] for p in native.samples[:5]] == [0x0001,0x7bee,0x2ba7,0x6ca3,0x0821]
    if options.capture:
        options.capture.write_bytes(gpu.wire)
    print("Nano GPU Thumb passes: ordered bins, clipped keyed blit, perspective depth,"
          " pass fences, atlas and sprite reuse, RGB565, dirty sky tiles,"
          " capacity split and presentation PASS")


if __name__ == "__main__":
    main()
