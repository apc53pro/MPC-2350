// Exact double division and square root in integers. The compiler's versions either flush tiny numbers to zero or need
// a C library; Java wants every bit right. x, y, z: 1 sign bit, 11 of exponent (biased by 1023), 52 of fraction.
#include <stdint.h>
#include <string.h>
#ifdef HOST_TEST
#define __aeabi_ddiv board_ddiv
#define sqrt board_sqrt
#endif
double __aeabi_ddiv(double, double);
double sqrt(double);

#define SIGN (1ull << 63)
#define ONE (1ull << 52)                            // the leading 1 of a normal number
#define INFINITE (2047ull << 52)
#define NOT_A_NUMBER (INFINITE | 1ull << 51)
static uint64_t bits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
static double number_of(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }

// Fraction with its leading 1 at bit 52, and the exponent that goes with it, also for denormal numbers.
static uint64_t unpack(uint64_t u, int *exponent) {
    uint64_t f = u & (ONE - 1);
    *exponent = (int)(u >> 52 & 2047);
    if (*exponent) return f | ONE;
    int k = __builtin_clzll(f) - 11;
    *exponent = 1 - k;
    return f << k;
}
// f has its leading 1 at bit 55: three bits more than fit, the last one set if anything nonzero follows.
static double pack(uint64_t sign, int exponent, uint64_t f) {
    if (exponent <= 0) {
        int down = 1 - exponent;
        f = down > 57 ? 1 : f >> down | ((f & ((1ull << down) - 1)) != 0);
        exponent = 0;
    }
    uint64_t rest = f & 7;
    f >>= 3;
    f += rest > 4 || (rest == 4 && (f & 1));
    if (!exponent) return number_of(sign | f);      // a carry into bit 52 makes the smallest normal number, as it should
    if (f >> 53) { f >>= 1; ++exponent; }
    return number_of(exponent >= 2047 ? sign | INFINITE : sign | (uint64_t)exponent << 52 | (f & (ONE - 1)));
}

double __aeabi_ddiv(double a, double b) {
    uint64_t x = bits(a), y = bits(b), sign = (x ^ y) & SIGN;
    x &= ~SIGN; y &= ~SIGN;
    if (x > INFINITE || y > INFINITE || (x == INFINITE && y == INFINITE) || (!x && !y)) return number_of(NOT_A_NUMBER);
    if (x == INFINITE || !y) return number_of(sign | INFINITE);
    if (!x || y == INFINITE) return number_of(sign);
    int ex, ey;
    uint64_t n = unpack(x, &ex), d = unpack(y, &ey), q = 0;
    int e = ex - ey + 1023;
    if (n < d) { n <<= 1; --e; }
    for (int i = 0; i < 55; ++i) {
        q <<= 1;
        if (n >= d) { n -= d; q |= 1; }
        n <<= 1;
    }
    return pack(sign, e, q << 1 | (n != 0));
}

double sqrt(double a) {
    uint64_t x = bits(a);
    if (!(x & ~SIGN) || x == INFINITE) return a;
    if (x > INFINITE) return number_of(NOT_A_NUMBER);       // also everything negative
    int e;
    uint64_t f = unpack(x, &e), rest = 0, root = 0;
    e -= 1023;
    if (e & 1) { f <<= 1; --e; }
    for (int at = 52; at > 52 - 2 * 55; at -= 2) {          // two bits of f for each bit of the root
        rest = rest << 2 | (at >= 0 ? f >> at & 3 : 0);
        uint64_t next = root << 2 | 1;
        root <<= 1;
        if (rest >= next) { rest -= next; root |= 1; }
    }
    return pack(0, e / 2 + 1023, root << 1 | (rest != 0));
}
#ifdef HOST_TEST
#undef __aeabi_ddiv
#undef sqrt
#endif
