/* wide.c: long long, unsigned long long and double. */
#include "testlib.h"

#ifndef __NARM__
typedef unsigned int uint;
typedef signed char int8;
typedef unsigned char uint8;
typedef short int16;
typedef unsigned short uint16;
static double narm_sqrt(double x) { return sqrt(x); }
static void narm_mul_u64(unsigned alo, unsigned ahi, unsigned blo, unsigned bhi, unsigned *lo, unsigned *hi)
{
    unsigned long long r = (((unsigned long long)ahi << 32) | alo) * (((unsigned long long)bhi << 32) | blo);
    *lo = (unsigned)r;
    *hi = (unsigned)(r >> 32);
}
#endif

void out_x64(unsigned long long v)
{
    out_x((unsigned)(v >> 32));
    out_c('_');
    out_x((unsigned)v);
}

void out_ull(unsigned long long v)
{
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + (int)(v % 10u)); v /= 10u; } while (v);
    while (n) out_c(t[--n]);
}

void out_ll(long long v)
{
    if (v < 0) { out_c('-'); out_ull(0ull - (unsigned long long)v); }
    else out_ull((unsigned long long)v);
}

void out_d(double d)
{
    unsigned long long u;
    memcpy(&u, &d, 8);
    out_x64(u);
}

void showll(char *label, long long v) { out_s(label); out_s(": "); out_ll(v); out_nl(); }
void showull(char *label, unsigned long long v) { out_s(label); out_s(": "); out_ull(v); out_s(" "); out_x64(v); out_nl(); }
void showd(char *label, double v) { out_s(label); out_s(": "); out_d(v); out_nl(); }

/* globals */
long long gll = -1234567890123LL;
unsigned long long gull = 0xFEDCBA9876543210ull;
double gd = 2.718281828459045;
long long garr[4] = { 1, -2, 3000000000LL, -4000000000LL };
double gdarr[3] = { 0.5, -1.25, 1e100 };
struct Mix { char c; long long x; int i; double d; } gmix = { 'a', 77LL, 5, 6.5 };
long long gzero;

/* calls: arguments are words, 64-bit ones take two */
long long add3(long long a, long long b, long long c) { return a + b + c; }
long long mixed(int a, long long b, int c, long long d, int e) { return a * 1000000LL + b * 1000LL + c * 100 + d * 10 + e; }
long long straddle(int a, int b, int c, long long d, int e) { return (long long)a + b + c + d + e; }
long long many(long long a, long long b, long long c, long long d, int e, long long f)
{
    return a - b + c - d + e - f;
}
double dmix(int a, double b, float c, double d) { return a + b * c - d; }
double dsum(double *v, int n) { double s = 0; int i; for (i = 0; i < n; i++) s += v[i]; return s; }
unsigned long long fact(unsigned n) { return n <= 1 ? 1ull : n * fact(n - 1); }
long long (*fp)(long long, long long, long long) = add3;
int narrow(long long v) { return (int)v; }

long long shl(long long a, int n) { return a << n; }
long long sar(long long a, int n) { return a >> n; }
unsigned long long shr(unsigned long long a, int n) { return a >> n; }

int cls(long long v)
{
    switch (v) {
    case 0: return 1;
    case -1: return 2;
    case 0x100000000LL: return 3;
    case -5000000000LL: return 4;
    case 42: return 5;
    default: return 0;
    }
}

int main()
{
    long long a = 123456789012345LL, b = -987654321LL;
    unsigned long long ua = 18000000000000000000ull, ub = 7;
    int i;

    /* literal types */
    show("sz3e9", (int)sizeof(3000000000));
    show("szhex", (int)sizeof(0xFFFFFFFF));
    show("szhex9", (int)sizeof(0x100000000));
    show("szll", (int)sizeof(1LL));
    show("szd", (int)sizeof(1.0));
    show("szf", (int)sizeof(1.0f));
    show("szmix", (int)sizeof(struct Mix));
    showll("big", 3000000000);
    showull("ullmax", 0xFFFFFFFFFFFFFFFFull);

    /* arithmetic */
    showll("add", a + b);
    showll("sub", a - b);
    showll("mul", a * b);
    showll("div", a / b);
    showll("mod", a % b);
    showll("divn", -a / 7);
    showll("modn", -a % 7);
    showull("udiv", ua / ub);
    showull("umod", ua % ub);
    showull("umul", ua * 3);
    showull("uadd", ua + ua);
    showll("neg", -a);
    showll("not", ~a);
    showll("and", a & b);
    showll("or", a | b);
    showll("xor", a ^ b);
    showll("mulsmall", (long long)-3 * 4);
    showll("carry", 0xFFFFFFFFLL + 1);
    showll("borrow", 0x100000000LL - 1);

    /* shifts by every count */
    for (i = 0; i < 64; i += 7) {
        showll("shl", shl(0x123456789ABCDEFLL, i));
        showll("sar", sar(-0x123456789ABCDEFLL, i));
        showull("shr", shr(0xF23456789ABCDEF1ull, i));
    }
    showll("shl32", shl(5, 32));
    showll("sar32", sar(-5, 32));
    showull("shr63", shr(0x8000000000000000ull, 63));
    showll("shlc", 1LL << 40);
    showll("sarc", -1099511627776LL >> 3);

    /* comparisons */
    show("lt", a < b);
    show("gt", a > b);
    show("le", b <= b);
    show("ge", a >= b);
    show("eq", a == 123456789012345LL);
    show("ne", a != b);
    show("eqhi", 0x100000001LL == 0x200000001LL);
    show("ult", ua < ub);
    show("ugt", ua > ub);
    show("sneg", -1LL < 0);
    show("uneg", (unsigned long long)-1LL > 0);
    show("ltlo", 0x100000000LL < 0x1FFFFFFFFLL);

    /* conversions */
    showll("fromint", (long long)-5);
    showll("fromuns", (long long)4000000000u);
    show("tochar", (int)(char)0x1234567890ABLL);
    show("toshort", (int)(short)-0x1234567890ABLL);
    show("toint", narrow(0x7FFFFFFFFFFFLL));
    show("tobool", (int)(_Bool)0x100000000LL);
    show("tobool0", (int)(_Bool)gzero);
    showf("tofloat", (float)a);
    showf("ufloat", (float)ua);
    showd("todouble", (double)a);
    showd("udouble", (double)ua);
    showll("fromdouble", (long long)-12345678901.75);
    showull("ufromdouble", (unsigned long long)1.8e19);
    showll("fromfloat", (long long)1e12f);
    show("dtoint", (int)-3.99);
    showu("dtouns", (unsigned)3999999999.5);
    showf("dtofloat", (float)0.1);
    showd("ftodouble", (double)0.1f);
    showd("itodouble", (double)-7);
    showd("utodouble", (double)4000000000u);
    show("dtobool", (int)(_Bool)0.5);
    show("negzero", -0.0 ? 1 : 0);

    /* double arithmetic */
    double x = 1.5, y = -0.25, z;
    showd("dadd", x + y);
    showd("dsub", x - y);
    showd("dmul", x * y);
    showd("ddiv", x / y);
    showd("dneg", -x);
    showd("third", 1.0 / 3.0);
    showd("pt3", 0.1 + 0.2);
    showd("sqrt2", narm_sqrt(2.0));
    showd("sqrtm", sqrt(x * 8));
    show("dlt", x < y);
    show("dgt", x > y);
    show("dle", x <= 1.5);
    show("dge", y >= 0);
    show("deq", x == 1.5);
    show("dne", x != 1.5);
    z = x - x;
    z = z / z;              /* NaN at run time */
    show("naneq", z == z);
    show("nanne", z != z);
    show("nanlt", z < 1.0);
    show("nanbool", z ? 1 : 0);
    float f = 2.5f;
    showd("fmix", f * x);
    showf("fll", f * 3LL);
    show("fltll", f < 3LL);
    showd("dint", x * 3);
    showd("dll", x + a);
    showd("big", 1e300 * 1e10);
    showd("tiny", 1e-300 / 1e10);

    /* literals */
    showd("pi", 3.141592653589793);
    showd("e23", 6.02214076e23);
    showd("em10", 1e-10);
    showd("small", 2.5e-3);
    showd("long", 0.333333333333333314829616256247);
    showd("dot5", .5);
    showd("exp", 12e3);
    showf("f01", 0.1f);

    /* ++, --, compound assignment */
    long long c = 0xFFFFFFFFLL;
    showll("postinc", c++);
    showll("after", c);
    showll("predec", --c);
    c--;
    showll("dec", c);
    gll++;
    showll("gll", gll);
    garr[2]++;
    garr[3]--;
    showll("garr2", garr[2]);
    showll("garr3", garr[3]);
    long long *pl = &garr[1];
    (*pl)--;
    showll("viaptr", *pl);
    showll("postptr", (*pl)++);
    gmix.x += 1000000000000LL;
    showll("member", gmix.x);
    double d = 1.25;
    d++;
    showd("dinc", d);
    showd("dpost", d--);
    showd("ddec", d);
    gdarr[1] += 2;
    showd("gdarr", gdarr[1]);
    c = 100;
    c += 5; showll("addeq", c);
    c -= 200; showll("subeq", c);
    c *= -3000000000LL; showll("muleq", c);
    c /= 7; showll("diveq", c);
    c %= 1000; showll("modeq", c);
    c <<= 33; showll("shleq", c);
    c >>= 3; showll("shreq", c);
    c &= 0xFF00FF00FF00LL; showll("andeq", c);
    c |= 1; showll("oreq", c);
    c ^= -1; showll("xoreq", c);
    int n = 10;
    n += 2.75;
    show("intdouble", n);
    n *= 2LL;
    show("intll", n);
    d = 2;
    d *= n;
    showd("dmuleq", d);
    gdarr[0] /= 4;
    showd("gdiveq", gdarr[0]);
    *pl += 0x100000000LL;
    showll("ptreq", *pl);

    /* calls */
    showll("add3", add3(1, 2LL, 3000000000LL));
    showll("mixed", mixed(1, 2, 3, 4, 5));
    showll("straddle", straddle(1, 2, 3, 0x500000000LL, 6));
    showll("many", many(10, 20, 30, 40, 50, 60));
    showd("dmix", dmix(2, 1.5, 2.0f, 0.25));
    showd("dsum", dsum(gdarr, 2));
    showull("fact20", fact(20));
    showll("fp", fp(a, b, 1));
    showll("gll", gll);
    showull("gull", gull);
    showd("gd", gd);
    showd("gmixd", gmix.d);
    show("gmixi", gmix.i);

    /* switch, ?:, logic */
    show("cls0", cls(0));
    show("cls1", cls(-1));
    show("cls2", cls(0x100000000LL));
    show("cls3", cls(-5000000000LL));
    show("cls4", cls(42));
    show("cls5", cls(43));
    showll("cond", a > 0 ? a : b);
    showd("condd", x > 0 ? x : y);
    show("and", a && b);
    show("or", gzero || 0.0);
    show("notll", !gzero);
    show("notd", !y);
    if (0x100000000LL) show("ifll", 1);
    if (0.5) show("ifd", 1);
    long long cnt = 0;
    for (c = 5000000000LL; c < 5000000005LL; c++) cnt += c;
    showll("loop", cnt);

    /* pointers and long long */
    int arr[4] = { 10, 20, 30, 40 };
    long long idx = 2;
    show("ptrll", *(arr + idx));
    show("idxll", arr[idx + 1]);

    /* new type names and builtins */
    uint u8 = 250u;
    int8 s8 = (int8)200;
    uint8 b8 = (uint8)300;
    int16 s16 = (int16)40000;
    uint16 u16 = (uint16)70000;
    show("uint", (int)u8);
    show("int8", s8);
    show("uint8", b8);
    show("int16", s16);
    show("uint16", u16);
    unsigned lo, hi;
    narm_mul_u64(0x89ABCDEFu, 0x01234567u, 0xFEDCBA98u, 0x76543210u, &lo, &hi);
    out_x(hi); out_x(lo); out_nl();
    return out_done();
}
