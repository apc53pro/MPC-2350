"""Verify MC10's single-precision GPU plane setup on compiled NARM Thumb.

World triangles use binary32 gradients shared across a clipped polygon instead
of the rasterization spec's exact rational equations. This test runs the real
mc_gpu_gradients/mc_gpu_triangle_3d code, decodes the emitted 320-byte
records and compares every plane with the exact rational plane through the
same snapped vertices and binary32 attribute values. At covered pixel centers
depth must stay within 8 D24 codes and U/q, V/q within 1/256 texel (measured
worst cases: 5.2 codes, 0.0007 texel).
mc_gpu_w64 must truncate exactly. One case in five is a thin sliver.

Usage: python test_nano_gpu_planes.py --compiler ..\\..\\..\\Compiler_For_NARM\\narmcc.exe
"""
import argparse
from fractions import Fraction
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from player_arm import execute

PROJECT = Path(__file__).resolve().parents[1]
CASES = 400
RESULTS = 0x5000000
f32 = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
bits = lambda v: struct.unpack('<I', struct.pack('<f', v))[0]
signed = lambda v: struct.unpack('<i', struct.pack('<I', v))[0]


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
            verts.append((x, y, [f32(depth*f32(1099511562240.0)), f32(qn*f32(137438953472.0)),
                                 f32(f32(u*qn)*f32(134217728.0)), f32(f32(v*qn)*f32(134217728.0))]))
        out.append(verts)
    return out


W64 = [f32(v) for v in (0.0, 1.0, -1.0, 2147483520.0, -2147483648.0, 3.0e9, -3.0e9,
                        1.2345678e12, -9.87654e15, 4.0e18, -4.0e18, 123.75, -123.75)]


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
uint w64_in[{len(W64)}]={{{','.join(str(bits(v)) for v in W64)}}};
int main(void)
{{
    uint *out=(uint *){RESULTS};
    struct MCGpuTexture tex; tex.address=0x400000; tex.width=16; tex.height=16; tex.keyed=0; tex.key=0;
    for (int i=0;i<{len(W64)};++i) mc_gpu_w64(&out[i*2],*((float *)&w64_in[i]));
    out=&out[64];
    for (int t=0;t<{len(cases)};++t)
    {{
        for (int k=0;k<3;++k)
        {{
            uint *c=&cases[(t*3+k)*6];
            mc_gpu_points[k].x=(int)c[0]; mc_gpu_points[k].y=(int)c[1];
            for (int a=0;a<4;++a) mc_gpu_attr[k*4+a]=*((float *)&c[2+a]);
        }}
        uint before=mc_gpu_count;
        out[t*81]=0;
        if (!mc_gpu_gradients(1,2,0)) continue;
        mc_gpu_triangle_3d(1,2,&tex,0,0xffffffu,0);
        if (mc_gpu_count==before) continue;
        uint *r=mc_gpu_current_record();
        out[t*81]=1;
        for (int w=0;w<80;++w) out[t*81+1+w]=r[w];
        if (mc_gpu_count>=64) {{ mc_gpu_count=0; mc_gpu_ref_count=0; }}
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
    return bytes(holder['uc'].mem_read(RESULTS, 64*4 + len(cases)*81*4))


def i64(words, k):
    return struct.unpack('<q', struct.pack('<II', words[k], words[k+1]))[0]


def check(cases, raw):
    for i, value in enumerate(W64):
        got = struct.unpack_from('<q', raw, i*8)[0]
        assert got == int(value), ('w64', value, got)
    rng = random.Random(7)
    emitted = samples = 0
    worst_depth = worst_texel = 0.0
    for t, verts in enumerate(cases):
        words = struct.unpack_from('<81I', raw, 64*4 + t*81*4)
        if not words[0]:
            continue
        emitted += 1
        r = words[1:]
        x0, y0, x1, y1 = (signed(v) for v in r[8:12])
        edges = [[signed(v) for v in r[26+e*4:30+e*4]] for e in range(3)]
        (ax, ay, fa), (bx, by, fb), (cx, cy, fc) = verts
        area = (bx-ax)*(cy-ay)-(by-ay)*(cx-ax)

        def exact(k, px, py):
            X, Y = px*16+8, py*16+8
            l1 = Fraction((X-ax)*(cy-ay)-(Y-ay)*(cx-ax), area)
            l2 = Fraction((bx-ax)*(Y-ay)-(by-ay)*(X-ax), area)
            a = Fraction(fa[k])
            return a + l1*(Fraction(fb[k])-a) + l2*(Fraction(fc[k])-a)

        pixels = [(x0, y0), (x1-1, y0), (x0, y1-1), (x1-1, y1-1)]
        pixels += [(rng.randrange(x0, x1), rng.randrange(y0, y1)) for _ in range(24)]
        for px, py in pixels:
            sx, sy = px*16+8, py*16+8
            if any(A*sx+B*sy+C < 0 or (A*sx+B*sy+C == 0 and not inc) for A, B, C, inc in edges):
                continue
            samples += 1
            value = [i64(r, base) + (px-x0)*i64(r, base+2) + (py-y0)*i64(r, base+4)
                     for base in (38, 62, 68, 74)]
            depth = float(abs(value[0] - exact(0, px, py))) / 65536
            q, qe = value[1], exact(1, px, py)
            # U_raw/q_raw = u * 2^-10, so the texel error is 1024 * |difference|.
            texel = max(float(abs(Fraction(value[k], q) - exact(k, px, py)/qe))*1024 for k in (2, 3))
            worst_depth = max(worst_depth, depth); worst_texel = max(worst_texel, texel)
            assert depth <= 8, ('depth codes', t, px, py, depth)
            assert texel <= 1/256, ('texel', t, px, py, texel)
    assert emitted > CASES*0.9 and samples > emitted*4, (emitted, samples)
    return emitted, samples, worst_depth, worst_texel


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    args = parser.parse_args()
    cases = triangles(random.Random(42))
    with tempfile.TemporaryDirectory(prefix='mc10-planes-', ignore_cleanup_errors=True) as directory:
        raw = run(args.compiler.resolve(), directory, cases)
    emitted, samples, depth, texel = check(cases, raw)
    print(f'{emitted} binary32 GPU triangles, {samples} covered samples: PASS; '
          f'worst {depth:.3f} D24 codes, {texel:.6f} texel')


if __name__ == '__main__':
    main()
