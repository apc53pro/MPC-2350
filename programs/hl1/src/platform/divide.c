// Double division. The compiler library's version has a jump table of fixed
// addresses, which a program loaded at any address cannot use.
// Rounds to nearest even; denormal numbers count as zero.
#include <stdint.h>

double __aeabi_ddiv(double a, double b) {
    union { double d; uint64_t u; } x = {a}, y = {b}, z;
    uint64_t sign = (x.u ^ y.u) & 1ull << 63, one = 1ull << 52, infinite = 0x7ffull << 52;
    int ex = (int)(x.u >> 52) & 0x7ff, ey = (int)(y.u >> 52) & 0x7ff;
    uint64_t n = (x.u & (one - 1)) | one, d = (y.u & (one - 1)) | one, q = 0;
    if ((ex == 0x7ff && (n != one || ey == 0x7ff)) || (ey == 0x7ff && d != one) || (!ex && !ey)) {
        z.u = infinite | one >> 1;                      // not a number
        return z.d;
    }
    if (ex == 0x7ff || !ey) { z.u = sign | infinite; return z.d; }
    if (!ex || ey == 0x7ff) { z.u = sign; return z.d; }
    int e = ex - ey + 1023;
    if (n < d) { n <<= 1; --e; }
    for (int i = 0; i < 54; ++i) {                      // 53 bits and one to round with
        q <<= 1;
        if (n >= d) { n -= d; q |= 1; }
        n <<= 1;
    }
    q = (q >> 1) + (q & 1 & ((q >> 1) | (n != 0)));
    if (q == one << 1) { q >>= 1; ++e; }
    z.u = sign | (e >= 0x7ff ? infinite : e <= 0 ? 0 : (uint64_t)e << 52 | (q & (one - 1)));
    return z.d;
}
