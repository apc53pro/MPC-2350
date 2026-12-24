"""Verify MC10's single-precision GPU plane setup on compiled NARM Thumb.

World triangles use binary32 gradients shared across a clipped polygon instead
of the rasterization spec's exact rational equations. This test runs the real
mc_gpu_gradients/mc_gpu_fan code, decodes the emitted records and compares every plane with the exact rational plane through the
same snapped vertices and binary32 attribute values. At covered pixel centers
depth must stay within 8 D24 codes and U/q, V/q within 1/256 texel. The
steep planes of triangles less than 3 pixels thick amplify the rounding: their
depth may be 32 codes off and U, V 1/64 texel. One case in five is such a sliver.

Usage: python test_nano_gpu_planes.py --compiler ..\\..\\..\\Compiler_For_NARM\\narmcc.exe
"""
import argparse
import math
from fractions import Fraction
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from gpu_records import Record
from player_arm import execute

PROJECT = Path(__file__).resolve().parents[1]
CASES = 400
RESULTS = 0x5000000
f32 = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
bits = lambda v: struct.unpack('<I', struct.pack('<f', v))[0]


def triangles(rng):
    out = []
    while len(out) < CASES:
        pts = [(rng.randrange(0, 10241), rng.randrange(0, 7681)) for _ in range(3)]
        if len(out) % 5 == 0:
            x, y = pts[0]
            pts[1] = (min(10240, x + rng.randrange(1, 3000)), min(7680, y + rng.randrange(0, 40)))
            pts[2] = (min(10240, x + rng.randrange(0, 3000)), min(7680, y + rng.randrange(1, 40)))
        (ax, ay), (bx, by), (cx, cy) = pts
        if (bx-ax)*(cy-ay)-(by-ay)*(cx-ax) == 0:
            continue
        qs = [f32(rng.uniform(1/64, 0.5)) for _ in range(3)]
        qk = f32(0.5/max(qs))
        verts = []
        for (x, y), q in zip(pts, qs):
            depth, u, v = (f32(rng.uniform(lo, hi)) for lo, hi in ((0, 1), (0, 256), (0, 256)))
            qn = f32(q*qk)
            verts.append((x, y, [f32(depth*f32(4294967040.0)), f32(qn*f32(8589934592.0)),
                                 f32(f32(u*qn)*f32(8388608.0)), f32(f32(v*qn)*f32(8388608.0))]))
        out.append(verts)
    return out


def fixture(path, cases):
    words = []
    for verts in cases:
        for x, y, attr in verts:
            words += [x, y] + [bits(a) for a in attr]
    path.write_text(f"""
#include "narm.tch"
#define MC10_RGB565_ASSETS 1
#define MC10_NANO_GPU 1
#include "src/mc10_types.tc"
#include "src/mc10_gpu.tc"
uint cases[{len(words)}]={{{','.join(str(w) for w in words)}}};
int main(void)
{{
    uint *out=(uint *){RESULTS};
    struct MCGpuTexture tex; tex.address=0x400000; tex.width=16; tex.height=16; tex.keyed=0; tex.key=0;
    struct MCGpuLook look; mc_gpu_quad_look(&look,&tex,0,0xffffffu,0);
    for (int t=0;t<{len(cases)};++t)
    {{
        for (int k=0;k<3;++k)
        {{
            uint *c=&cases[(t*3+k)*6];
            mc_gpu_points[k].x=(int)c[0]; mc_gpu_points[k].y=(int)c[1];
            for (int a=0;a<4;++a) mc_gpu_attr[k*4+a]=*((float *)&c[2+a]);
        }}
        uint before=mc_gpu_count;
        out[t*20]=0;
        if (!mc_gpu_gradients(1,2,0)) continue;
        mc_gpu_fan(1,1,&look);
        if (mc_gpu_count==before) continue;
        uint n=(mc_gpu_bounds[mc_gpu_count-1]>>9)&31u;
        uint *r=(mc_gpu_set_ui==1?mc_gpu_ui_records+mc_gpu_record_words:mc_gpu_stage+mc_gpu_stage_used)-n;
        out[t*20]=n;
        for (uint w=0;w<n;++w) out[t*20+1+w]=r[w];
        if (mc_gpu_count>=8) {{ mc_gpu_count=0; mc_gpu_ref_count=0; mc_gpu_stage_used=0; mc_gpu_record_words=0; }}
    }}
    return mc_gpu_error;
}}
""", encoding='utf-8')


def run(compiler, directory, cases):
    source = Path(directory)/'planes.tc'
    fixture(source, cases)
    image = source.with_suffix('.narm')
    subprocess.run([str(compiler), str(source), '-I', str(PROJECT), '-O3', '--legacy-float-literals',
                    '--stack-bytes', '32768', '-o', str(image)], check=True, capture_output=True)
    holder = {}

    def setup(uc, ctx):
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC
        uc.mem_map(RESULTS, 0x100000)
        holder['uc'] = uc
        api, gpu = ctx+0x100, ctx+0x200

        def hook(offset, result):
            entry = ctx+offset
            uc.mem_write(entry, b'\x70\x47')

            def dispatch(u, address, size, data):
                u.reg_write(UC_ARM_REG_R0, result(u))
                u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
            uc.hook_add(UC_HOOK_CODE, dispatch, begin=entry, end=entry)
            return entry | 1

        uc.mem_write(ctx+8, struct.pack('<I', api))
        uc.mem_write(api+16, struct.pack('<I', hook(0x1400, lambda u: 0)))
        uc.mem_write(ctx+0x1700, b'\x00\x20\x70\x47')
        uc.mem_write(api+20, struct.pack('<I', ctx+0x1701))
        uc.mem_write(api+28, struct.pack('<I', ctx+0x1701))
        uc.mem_write(ctx+56, struct.pack('<I', gpu))
        # BACK_TARGET returns buffer 1; every other GPU command succeeds.
        uc.mem_write(gpu+8, struct.pack('<I', hook(
            0x1500, lambda u: 1 if u.reg_read(UC_ARM_REG_R1) == 0x100 else 0)))

    assert execute(image, setup) == 0
    return bytes(holder['uc'].mem_read(RESULTS, len(cases)*20*4))


def check(cases, raw):
    emitted = samples = 0
    worst = [0.0, 0.0]; worst_texel = 0.0
    for t, verts in enumerate(cases):
        words = struct.unpack_from('<20I', raw, t*20*4)
        if not words[0]:
            continue
        emitted += 1
        rng = random.Random(t)  # the samples do not depend on other triangles
        r = Record(words[1:1+words[0]])
        assert r.points[2] == verts[0][:2] and r.function == 1
        x0, y0, x1, y1 = r.box()
        (ax, ay, fa), (bx, by, fb), (cx, cy, fc) = verts
        area = (bx-ax)*(cy-ay)-(by-ay)*(cx-ax)
        longest = max(math.hypot(bx-ax, by-ay), math.hypot(cx-bx, cy-by), math.hypot(cx-ax, cy-ay))
        thin = abs(area)/longest < 3*16  # vertices are in 1/16 pixel

        def exact(k, px, py):
            X, Y = px*16+8, py*16+8
            l1 = Fraction((X-ax)*(cy-ay)-(Y-ay)*(cx-ax), area)
            l2 = Fraction((bx-ax)*(Y-ay)-(by-ay)*(X-ax), area)
            a = Fraction(fa[k])
            return a + l1*(Fraction(fb[k])-a) + l2*(Fraction(fc[k])-a)

        pixels = [(x0, y0), (x1-1, y0), (x0, y1-1), (x1-1, y1-1)]
        pixels += [(rng.randrange(x0, x1), rng.randrange(y0, y1)) for _ in range(100)]
        for px, py in pixels:
            if not r.covers(px, py):
                continue
            samples += 1
            # D24.8 depth; U and V in texels are 1024 times their share of q.
            depth = float(abs(r.plane('depth', px, py) - exact(0, px, py) / 256))
            qe = exact(1, px, py)
            texel = max(float(abs(value - exact(k, px, py)*1024/qe)) for k, value in zip((2, 3), r.texel(px, py)))
            worst[thin] = max(worst[thin], depth); worst_texel = max(worst_texel, texel)
            assert depth <= (32 if thin else 8), ('depth codes', t, px, py, depth)
            assert texel <= (1/64 if thin else 1/256), ('texel', t, px, py, texel)
    assert emitted > CASES*0.9 and samples > emitted*4, (emitted, samples)
    return emitted, samples, worst, worst_texel


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    args = parser.parse_args()
    cases = triangles(random.Random(42))
    with tempfile.TemporaryDirectory(prefix='mc10-planes-', ignore_cleanup_errors=True) as directory:
        raw = run(args.compiler.resolve(), directory, cases)
    emitted, samples, depth, texel = check(cases, raw)
    print(f'{emitted} binary32 GPU triangles, {samples} covered samples: PASS; '
          f'worst {depth[0]:.3f} D24 codes ({depth[1]:.3f} in triangles under 3 pixels), {texel:.6f} texel')


if __name__ == '__main__':
    main()
