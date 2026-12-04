// plane_setup_accuracy.c - compare demo9's binary32 plane setup with the exact
// rational setup, on the PC.
//
// Builds both setups from the demo's own demo_3d_engine9_gpu.tch for random
// projected triangles (near, mid and far depth; large, small and sliver
// shapes). Evaluates both planes, as the GPU does (seed plus whole-pixel
// steps), at every covered pixel centre. Reports the largest differences in
// the values the GPU produces: D24 depth codes, 8-bit Gouraud channel codes
// and their RGB565 outputs, and texel coordinates.
//
// Build and run from this directory (MSYS2 UCRT64 or MinGW gcc):
//   gcc -std=gnu17 -O2 -I.. -I../../../sdk -I../../../../Compiler_For_NARM
//       plane_setup_accuracy.c -lm -o plane_setup_accuracy
//   ./plane_setup_accuracy
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>

typedef unsigned int uint;
#include "narm.tch"

// The SDK's GPU calls are never made here.
int narm_gpu_submit(unsigned c, const unsigned *a, unsigned w) { (void)c; (void)a; (void)w; return -1; }
int narm_gpu_frame_ready(void) { return -1; }
int narm_gpu_try_present(unsigned t, unsigned k) { (void)t; (void)k; return -1; }
// narm.tch maps sin()/cos() to these, as the firmware does (sinf/cosf).
float narm_sin(float value) { return sinf(value); }
float narm_cos(float value) { return cosf(value); }

#include "demo_3d_engine9_gpu.tch"

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static double urand(void) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}

static long long plane_at(const uint *p, int i, int j) {
    long long seed = (long long)((unsigned long long)p[0] | ((unsigned long long)p[1] << 32));
    long long sx = (long long)((unsigned long long)p[2] | ((unsigned long long)p[3] << 32));
    long long sy = (long long)((unsigned long long)p[4] | ((unsigned long long)p[5] << 32));
    return seed + sx * i + sy * j;
}

// Round-to-nearest-even of a Q16 value to an integer code.
static long long rne16(long long v) {
    long long q = v >> 16, r = v & 0xffff;
    if (r > 0x8000 || (r == 0x8000 && (q & 1))) ++q;
    return q;
}

int main(void) {
    // Projection as demo_project(): m[12], m[13] focal; m[14], m[15] centre.
    // The demo projects in a 320x240 space and doubles to Q4 at 640x480.
    const float m14 = 160.0f, m15 = 120.0f, focal = 160.0f / 0.64f;
    long long maxDepth = 0, maxColor = 0, depthDiffPixels = 0, colorDiffPixels = 0;
    long long rgb565Diff = 0, pixels = 0, triangles = 0, rejectedExact = 0, rejectedF32 = 0;
    double maxTexel = 0.0; long long texelFloorDiff = 0, texPixels = 0, planesBuilt = 0;
    long long classPlanes[5] = {0}, classFallbacks[5] = {0};
    for (int t = 0; t < 60000; ++t) {
        // Camera-space vertices: a centre depth with some spread, clamped to
        // the demo's near/far planes; shape class by index.
        // Classes: 0 forced sliver, 1 mesh-like (well-shaped, random 3D
        // orientation, like sphere faces), 2..4 random vertices with small,
        // medium and large depth spread.
        int cls = t % 5;
        double zc = 0.1 * pow(1000.0, urand());
        double spread = cls == 2 ? 0.02 : cls == 3 ? 0.5 : 3.0;
        struct DemoVertex v[3];
        struct DemoProjected p[3];
        // Mesh-like: an equilateral triangle in a random plane.
        double cx3 = (urand() * 2.0 - 1.0) * 0.5 * zc, cy3 = (urand() * 2.0 - 1.0) * 0.4 * zc;
        double size = zc * (0.005 + 0.2 * urand());
        double u3[3] = {urand() - 0.5, urand() - 0.5, urand() - 0.5}, w3[3];
        double ul = sqrt(u3[0]*u3[0] + u3[1]*u3[1] + u3[2]*u3[2]);
        for (int i = 0; i < 3; ++i) u3[i] /= ul;
        double r3[3] = {urand() - 0.5, urand() - 0.5, urand() - 0.5};
        w3[0] = u3[1]*r3[2] - u3[2]*r3[1]; w3[1] = u3[2]*r3[0] - u3[0]*r3[2]; w3[2] = u3[0]*r3[1] - u3[1]*r3[0];
        double wl = sqrt(w3[0]*w3[0] + w3[1]*w3[1] + w3[2]*w3[2]);
        for (int i = 0; i < 3; ++i) w3[i] /= wl;
        for (int k = 0; k < 3; ++k) {
            double z = zc * (1.0 + spread * (urand() - 0.5));
            double sx = (urand() * 2.0 - 1.0) * 0.64 * z, sy = (urand() * 2.0 - 1.0) * 0.48 * z;
            if (cls == 1) {
                double th = 2.0943951 * k;
                sx = cx3 + size * (cos(th) * u3[0] + sin(th) * w3[0]);
                sy = cy3 + size * (cos(th) * u3[1] + sin(th) * w3[1]);
                z = zc + size * (cos(th) * u3[2] + sin(th) * w3[2]);
            }
            if (z < 0.1) z = 0.1;
            if (z > 100.0) z = 100.0;
            if (cls == 0 && k == 2) { sx = v[1].x * 1.0001 + 1e-4 * z; sy = v[1].y; } // sliver
            v[k].x = (float)sx; v[k].y = (float)sy; v[k].z = (float)z;
            v[k].a = (float)(urand() * 255.0); v[k].b = (float)(urand() * 255.0);
            v[k].c = (float)(urand() * 255.0);
            float iz = 1.0f / v[k].z;
            p[k].iz = iz;
            p[k].x = gd_min(10240, gd_max(0, demo_round_even((m14 + (focal * v[k].x) * iz) * 32.0f)));
            p[k].y = gd_min(7680, gd_max(0, demo_round_even((m15 - (focal * v[k].y) * iz) * 32.0f)));
        }
        int area = (p[1].x-p[0].x)*(p[2].y-p[0].y) - (p[2].x-p[0].x)*(p[1].y-p[0].y);
        if (!area) continue;
        if (area < 0) {
            struct DemoProjected tp = p[1]; p[1] = p[2]; p[2] = tp;
            struct DemoVertex tv = v[1]; v[1] = v[2]; v[2] = tv;
            area = -area;
        }
        int x0 = p[0].x, y0 = p[0].y;
        int left = (gd_min(x0, gd_min(p[1].x, p[2].x)) + 7) / 16;
        int top = (gd_min(y0, gd_min(p[1].y, p[2].y)) + 7) / 16;
        int right = (gd_max(x0, gd_max(p[1].x, p[2].x)) + 8) / 16;
        int bottom = (gd_max(y0, gd_max(p[1].y, p[2].y)) + 8) / 16;
        if (left >= right || top >= bottom) continue;
        int dx1 = p[1].x-x0, dy1 = p[1].y-y0, dx2 = p[2].x-x0, dy2 = p[2].y-y0;
        int sx = left*16 + 8 - x0, sy = top*16 + 8 - y0;

        // Exact and binary32 planes, built as demo_emit() builds them.
        uint ez[6], fz[6], ec[18], fc[18], et[18], ft[18];
        unsigned fallbackBefore = demoExactFallbacks;
        int okE = demo_plane(ez, demo_depth(p[0].iz), demo_depth(p[1].iz), demo_depth(p[2].iz),
                             dx1, dy1, dx2, dy2, sx, sy, area);
        int okF = demo_plane_f32(fz, demo_depth(p[0].iz), demo_depth(p[1].iz), demo_depth(p[2].iz),
                                 dx1, dy1, dx2, dy2, sx, sy, area);
        for (int ch = 0; ch < 3; ++ch) {
            float a0 = ch == 0 ? v[0].a : ch == 1 ? v[0].b : v[0].c;
            float a1 = ch == 0 ? v[1].a : ch == 1 ? v[1].b : v[1].c;
            float a2 = ch == 0 ? v[2].a : ch == 1 ? v[2].b : v[2].c;
            okE &= demo_plane(ec + 6*ch, demo_q16(a0), demo_q16(a1), demo_q16(a2),
                              dx1, dy1, dx2, dy2, sx, sy, area);
            okF &= demo_plane_f32(fc + 6*ch, demo_q16(a0), demo_q16(a1), demo_q16(a2),
                                  dx1, dy1, dx2, dy2, sx, sy, area);
        }
        // Texture q/U/V as in demo_emit(), with texture coordinates in cells.
        float k = 0.5f / demo_max3(p[0].iz, p[1].iz, p[2].iz);
        float q[3], U[3], V[3];
        float uu[3] = {(float)(urand()*8), (float)(urand()*8), (float)(urand()*8)};
        float vv[3] = {(float)(urand()*8), (float)(urand()*8), (float)(urand()*8)};
        float u0 = demo_repeat_origin(uu[0], uu[1], uu[2]), w0 = demo_repeat_origin(vv[0], vv[1], vv[2]);
        for (int i = 0; i < 3; ++i) {
            q[i] = k * p[i].iz * 2097152.0f;
            U[i] = (uu[i] - u0) * k * p[i].iz * 32768.0f;
            V[i] = (vv[i] - w0) * k * p[i].iz * 32768.0f;
        }
        int texOkE = demo_plane(et, demo_q16(q[0]), demo_q16(q[1]), demo_q16(q[2]), dx1, dy1, dx2, dy2, sx, sy, area) &&
                     demo_plane(et+6, demo_q16(U[0]), demo_q16(U[1]), demo_q16(U[2]), dx1, dy1, dx2, dy2, sx, sy, area) &&
                     demo_plane(et+12, demo_q16(V[0]), demo_q16(V[1]), demo_q16(V[2]), dx1, dy1, dx2, dy2, sx, sy, area);
        int texOkF = demo_plane_f32(ft, demo_q16(q[0]), demo_q16(q[1]), demo_q16(q[2]), dx1, dy1, dx2, dy2, sx, sy, area) &&
                     demo_plane_f32(ft+6, demo_q16(U[0]), demo_q16(U[1]), demo_q16(U[2]), dx1, dy1, dx2, dy2, sx, sy, area) &&
                     demo_plane_f32(ft+12, demo_q16(V[0]), demo_q16(V[1]), demo_q16(V[2]), dx1, dy1, dx2, dy2, sx, sy, area);
        planesBuilt += 7; // depth, three colours, q, U, V
        {
            // Class: forced sliver, else small / medium / large depth spread.
            classPlanes[cls] += 7;
            classFallbacks[cls] += demoExactFallbacks - fallbackBefore;
        }
        if (!okE) ++rejectedExact;
        if (!okF) ++rejectedF32;
        if (!okE || !okF) continue;
        ++triangles;

        // Covered pixel centres (exact edge functions in Q4).
        int xs[3] = {p[0].x, p[1].x, p[2].x}, ys[3] = {p[0].y, p[1].y, p[2].y};
        long long budget = 4000;
        for (int j = 0; top + j < bottom && budget > 0; ++j) {
            for (int i = 0; left + i < right && budget > 0; ++i) {
                long long cx = (left + i) * 16 + 8, cy = (top + j) * 16 + 8;
                int inside = 1;
                for (int e = 0; e < 3; ++e) {
                    int n = (e + 1) % 3;
                    long long ev = (long long)(xs[n]-xs[e]) * (cy-ys[e]) - (long long)(ys[n]-ys[e]) * (cx-xs[e]);
                    if (ev < 0) inside = 0;
                }
                if (!inside) continue;
                --budget; ++pixels;
                long long dz = llabs(rne16(plane_at(ez, i, j)) - rne16(plane_at(fz, i, j)));
                if (dz > maxDepth) {
                    maxDepth = dz;
                    if (getenv("WORST")) printf("worst dz=%lld t=%d area=%d v0=(%d,%d) v1=(%d,%d) v2=(%d,%d) z=%g %g %g codes=%lld %lld %lld px=(%d,%d) exact=%lld f32=%lld stepE=%lld,%lld stepF=%lld,%lld\n",
                        dz, t, area, xs[0], ys[0], xs[1], ys[1], xs[2], ys[2], v[0].z, v[1].z, v[2].z,
                        demo_depth(p[0].iz)>>16, demo_depth(p[1].iz)>>16, demo_depth(p[2].iz)>>16, left+i, top+j,
                        rne16(plane_at(ez, i, j)), rne16(plane_at(fz, i, j)),
                        plane_at(ez,1,0)-plane_at(ez,0,0), plane_at(ez,0,1)-plane_at(ez,0,0),
                        plane_at(fz,1,0)-plane_at(fz,0,0), plane_at(fz,0,1)-plane_at(fz,0,0));
                }
                if (dz) ++depthDiffPixels;
                int any = 0, any565 = 0;
                for (int ch = 0; ch < 3; ++ch) {
                    long long ce = rne16(plane_at(ec + 6*ch, i, j)), cf = rne16(plane_at(fc + 6*ch, i, j));
                    ce = ce < 0 ? 0 : ce > 255 ? 255 : ce;
                    cf = cf < 0 ? 0 : cf > 255 ? 255 : cf;
                    long long d = llabs(ce - cf);
                    if (d > maxColor) maxColor = d;
                    if (d) any = 1;
                    int shift = ch == 1 ? 2 : 3; // 6-bit green, 5-bit red/blue
                    if ((ce >> shift) != (cf >> shift)) any565 = 1;
                }
                colorDiffPixels += any; rgb565Diff += any565;
                if (texOkE && texOkF) {
                    // Texel coordinate = U/q scaled to texels (16 per cell).
                    double qe = (double)plane_at(et, i, j), qf = (double)plane_at(ft, i, j);
                    if (qe > 0 && qf > 0) {
                        double te = (double)plane_at(et+6, i, j) / qe * 1024.0;
                        double tf = (double)plane_at(ft+6, i, j) / qf * 1024.0;
                        double d = fabs(te - tf);
                        if (d > maxTexel) maxTexel = d;
                        if (floor(te) != floor(tf)) ++texelFloorDiff;
                        ++texPixels;
                    }
                }
            }
        }
    }
    printf("triangles %lld, covered pixels %lld (rejected: exact %lld, binary32 %lld)\n",
           triangles, pixels, rejectedExact, rejectedF32);
    printf("exact fallbacks: %u of %lld planes (%.3f%%)\n", demoExactFallbacks,
           planesBuilt, 100.0 * demoExactFallbacks / (planesBuilt ? planesBuilt : 1));
    const char *names[5] = {"forced slivers", "mesh-like", "random, spread 2%", "random, spread 50%", "random, spread 300%"};
    for (int c = 0; c < 5; ++c)
        printf("  %-22s fallbacks %.3f%%\n", names[c], 100.0 * classFallbacks[c] / (classPlanes[c] ? classPlanes[c] : 1));
    printf("depth: max %lld D24 codes; %.4f%% of pixels differ\n",
           maxDepth, 100.0 * depthDiffPixels / (pixels ? pixels : 1));
    printf("gouraud: max %lld of 255; %.4f%% of pixels differ in 8 bits, %.4f%% in RGB565\n",
           maxColor, 100.0 * colorDiffPixels / (pixels ? pixels : 1),
           100.0 * rgb565Diff / (pixels ? pixels : 1));
    printf("texture: max %.5f texel; %.4f%% of pixels pick another texel\n",
           maxTexel, 100.0 * texelFloorDiff / (texPixels ? texPixels : 1));
    return 0;
}
