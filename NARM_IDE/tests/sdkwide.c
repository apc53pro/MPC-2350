/* sdkwide.c: the SDK's 64-bit triangle setup math (narm_gpu_draw.tch,
 * narm_gpu_triangle.tch), copied verbatim, on random inputs. */
#include "testlib.h"

#ifndef __NARM__
typedef unsigned int uint;
#endif
#define GD_HOT

/* ---- from narm_gpu_draw.tch ---- */
GD_HOT int gd_round_even(float value) {
    // Callers keep values in the signed 32-bit range.
    int integer = (int)value;
    float remainder = value - (float)integer;
    if (remainder > 0.5f || (remainder == 0.5f && (integer & 1))) ++integer;
    if (remainder < -0.5f || (remainder == -0.5f && (integer & 1))) --integer;
    return integer;
}

GD_HOT long long gd_q16(float value) {
    // Split before scaling; |value| < 2^31.
    int integer = (int)value;
    return (long long)integer * 65536 + gd_round_even((value - (float)integer) * 65536.0f);
}

GD_HOT void gd_store64(uint *p, long long value) {
    unsigned long long bits = (unsigned long long)value;
    p[0] = (uint)bits;
    p[1] = (uint)(bits >> 32);
}

GD_HOT int gd_round_remainder(int base, int remainder, int area) {
    int magnitude = remainder < 0 ? -remainder : remainder;
    if (magnitude * 2 > area || (magnitude * 2 == area && (base & 1)))
        return remainder < 0 ? -1 : 1;
    return 0;
}

GD_HOT long long gd_step(long long quotient, int remainder, int area) {
    int extra = (remainder * 16) / area;
    int tail = remainder * 16 - extra * area;
    return quotient * 16 + extra + gd_round_remainder(extra, tail, area);
}

GD_HOT long long gd_divide(long long value, int area) {
    int low = (int)value;
    if ((long long)low == value) return low / area;
    return value / area;
}

GD_HOT int gd_plane_exact(uint *p, long long a, long long b, long long c,
                          int dx1, int dy1, int dx2, int dy2, int sx, int sy, int area) {
    long long nx = (b - a) * dy2 - (c - a) * dy1;
    long long ny = (c - a) * dx1 - (b - a) * dx2;
    long long qx = gd_divide(nx, area);
    long long qy = gd_divide(ny, area);
    long long limit = 140737488355328ll; // 2^47
    if (qx <= -limit || qx >= limit || qy <= -limit || qy >= limit) return 0;
    int rx = (int)(nx - qx * area);
    int ry = (int)(ny - qy * area);
    long long n = (long long)rx * sx + (long long)ry * sy;
    int q = (int)gd_divide(n, area);
    long long seed = a + qx * sx + qy * sy + q;
    seed += gd_round_remainder((int)seed, (int)(n - (long long)q * area), area);
    gd_store64(p, seed);
    gd_store64(p + 2, gd_step(qx, rx, area));
    gd_store64(p + 4, gd_step(qy, ry, area));
    return 1;
}

GD_HOT float gd_i64_float(long long value) {
    return (float)(int)(value >> 24) * 16777216.0f + (float)(int)(value & 0xffffff);
}

GD_HOT long long gd_w_get(const uint *w) {
    return (long long)(((unsigned long long)(uint)w[1] << 32) | (unsigned long long)w[0]);
}

GD_HOT void gd_w_q16(uint *w, float value) {
    int integer = (int)value;
    int fraction = gd_round_even((value - (float)integer) * 65536.0f);
    uint lo = (uint)integer << 16;
    uint sum = lo + (uint)fraction;
    w[0] = sum;
    w[1] = (uint)(integer >> 16) + (fraction < 0 ? 0xffffffffu : 0u) + (sum < lo ? 1u : 0u);
}

/* ---- from narm_gpu_triangle.tch ---- */
void gd_put_i64(uint *dst, long long value) {
    unsigned long long bits = (unsigned long long)value;
    dst[0] = (uint)bits;
    dst[1] = (uint)(bits >> 32);
}

long long gd_div_nearest(long long n, long long d) {
    long long q = n / d;
    long long r = n % d;
    if (r < 0) r = -r;
    if (r * 2 > d || (r * 2 == d && (q & 1))) q += n < 0 ? -1 : 1;
    return q;
}

void gd_plane(uint *p, int a, int b, int c, int dx1, int dy1, int dx2, int dy2,
              int sx, int sy, int area) {
    long long nx = (long long)(b - a) * dy2 - (long long)(c - a) * dy1;
    long long ny = (long long)dx1 * (c - a) - (long long)dx2 * (b - a);
    gd_put_i64(p, (long long)a * 65536 + gd_div_nearest((nx * sx + ny * sy) * 65536, area));
    gd_put_i64(p + 2, gd_div_nearest(nx * 1048576, area));
    gd_put_i64(p + 4, gd_div_nearest(ny * 1048576, area));
}

/* ---- driver ---- */
unsigned rs = 0x2545F491u;
unsigned rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
int rint_(int bits) { return (int)(rnd() >> (32 - bits)) - (1 << (bits - 1)); }

unsigned hash;
void mix(unsigned v) { hash = (hash ^ v) * 16777619u; }

int main()
{
    uint p[6];
    uint w[2];
    int i, j;
    int exact = 0;
    hash = 2166136261u;
    for (i = 0; i < 1500; i++) {
        long long a = (long long)rint_(30) * 1024;
        a += rint_(10);
        long long b = (long long)rint_(30) * 1024;
        b += rint_(10);
        long long c = (long long)rint_(30) * 1024;
        c += rint_(10);
        int dx1 = rint_(13), dy1 = rint_(13), dx2 = rint_(13), dy2 = rint_(13);
        int sx = (int)(rnd() % 16u), sy = (int)(rnd() % 16u);
        int area = (int)(rnd() % 78643200u) + 1;
        if (i % 3 == 0) area = (int)(rnd() % 1000u) + 1;
        for (j = 0; j < 6; j++) p[j] = 0;
        int ok = gd_plane_exact(p, a, b, c, dx1, dy1, dx2, dy2, sx, sy, area);
        exact += ok;
        mix((unsigned)ok);
        for (j = 0; j < 6; j++) mix(p[j]);
        int pa = rint_(16);
        int pb = rint_(16);
        int pc = rint_(16);
        int e1 = rint_(11);
        int e2 = rint_(11);
        int e3 = rint_(11);
        int e4 = rint_(11);
        int psx = (int)(rnd() % 512u);
        int psy = (int)(rnd() % 512u);
        int parea = (int)(rnd() % 300000u) + 1;
        gd_plane(p, pa, pb, pc, e1, e2, e3, e4, psx, psy, parea);
        for (j = 0; j < 6; j++) mix(p[j]);
        float v = (float)rint_(20);
        v += (float)(rnd() % 65536u) / 65536.0f;
        long long q = gd_q16(v);
        gd_w_q16(w, v);
        mix((unsigned)(gd_w_get(w) == q));
        mix((unsigned)q);
        mix((unsigned)(q >> 32));
        long long big = (long long)rint_(23) << 32;
        big |= rnd();
        float fv = gd_i64_float(big);
        unsigned fb;
        memcpy(&fb, &fv, 4);
        mix(fb);
        if (i % 100 == 0) { out_s("i "); out_i(i); out_s(" hash "); out_x(hash); out_nl(); }
    }
    show("exact", exact);
    out_s("final "); out_x(hash); out_nl();
    return out_done();
}
