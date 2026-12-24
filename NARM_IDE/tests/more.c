#include "testlib.h"
typedef int (*Fn)(int);
struct Ops { int scale; int (*f)(int); Fn g; };
struct Fwd;
struct Holder { struct Fwd *p; int n; };
struct Fwd { int v; };
struct WithArr { int n; char tag[6]; short s[3]; };

int inc(int x) { return x + 1; }
int dbl(int x) { return x * 2; }
struct Ops gops = { 3, inc, dbl };
int vals[6] = { 10, 20, 30, 40, 50, 60 };
int *gpv = vals + 3;
char gbuf[8] = "abcdefg";
char *gch = &gbuf[2];
char names[3][8] = { "a", "bb", "ccc" };
struct WithArr gwa = { 2, "tag", { 7, -8, 9 } };

int sum6(int a, int b, int c, int d, int e, int f) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f; }
float fsum5(float a, float b, float c, float d, float e) { return a + b * 2 + c * 3 + d * 4 + e * 5; }
char trunc_c(int v) { return v; }
unsigned char trunc_uc(int v) { return v; }
short trunc_s(int v) { return v; }
int seq(int *p) { return (*p)++; }

int big_frame(int k)
{
    char buf[5000];
    int tail[10];
    int i;
    for (i = 0; i < 5000; i++) buf[i] = (char)(i * k);
    for (i = 0; i < 10; i++) tail[i] = buf[i * 499] + i;
    int s = 0;
    for (i = 0; i < 10; i++) s += tail[i];
    return s;
}

int fact(int n) { if (n <= 1) return 1; return n * fact(n - 1); }

int main()
{
    struct Ops ops;
    struct Ops *po = &ops;
    ops.scale = 5;
    ops.f = dbl;
    ops.g = inc;
    show("fp1", ops.f(4) + po->g(4) + gops.f(1) + gops.g(10));
    show("fp2", (*ops.f)(7));
    Fn arr[2];
    arr[0] = inc; arr[1] = dbl;
    show("fparr", arr[1](arr[0](4)));
    show("nest", sum6(inc(1), dbl(2), sum6(1, 1, 1, 1, 1, 1), 4, inc(dbl(3)), 6));
    showf("fsum5", fsum5(1.5f, 2.0f, -1.0f, 0.25f, 10.0f));
    show("trc", trunc_c(300) + trunc_uc(300) * 1000);
    show("trs", trunc_s(70000));
    int idx = 1;
    vals[idx++] += 5;
    show("sidefx", vals[1] * 100 + idx);
    int k = 0;
    int r = seq(&k) + seq(&k) * 10;
    show("seq", r * 100 + k);
    show("gpv", *gpv + gpv[-1]);
    out_s(gch); out_nl();
    out_s(names[2]); out_s(names[1]); out_nl();
    show("wa", gwa.n + gwa.s[1] + gwa.tag[0]);
    struct WithArr lwa = { 4, "loc", { 1, 2, 3 } };
    struct WithArr *pw = &lwa;
    pw->s[2] += 10;
    out_s(pw->tag); out_nl();
    show("lwa", pw->s[2] + lwa.n);
    char lnames[2][4] = { "xy", "z" };
    out_s(lnames[0]); out_s(lnames[1]); out_nl();
    show("bigframe", big_frame(3));
    show("fact", fact(10));
    _Bool b = 5;
    show("bool", b);
    b = 0;
    show("bool0", b);
    bool b2 = vals[0] > 5;
    show("bool2", b2);
    show("implicit", later(6));
    struct Fwd fw;
    struct Holder h;
    fw.v = 99;
    h.p = &fw;
    show("fwd", h.p->v);
    unsigned u = 1000;
    show("ucmp", u > 999u);
    show("ucmp2", u < 70000u);
    int neg = -2147483647 - 1;
    show("neg", neg == (int)0x80000000);
    int sh = 5;
    show("varshift", (1 << sh) + (256 >> sh) + (-256 >> sh));
    unsigned char uc = 200;
    show("ucpromo", uc * 2);
    show("ucneg", -uc);
    char esc[] = "\t\"\\101\x42";
    show("esc", esc[0] + esc[1] + esc[2] + esc[3] + esc[4] + (int)sizeof(esc));
    int i = 0, s = 0;
    do { i++; if (i == 2) continue; s += i; } while (i < 5);
    show("docont", s);
    s = 0;
    for (i = 0; i < 6; i++) {
        switch (i) {
        case 1: continue;
        case 3: s += 100; break;
        default: s += i;
        }
        s += 1000;
    }
    show("swloop", s);
    static int st[4] = { 1, 2, 3, 4 };
    st[2] += 10;
    show("static", st[2] + st[3]);
    struct Ops o2;
    o2 = *po;
    show("structcopy", o2.f(o2.scale));
    *po = gops;
    show("structcopy2", po->scale);
    int x = 10;
    int *px = &x;
    *px += 5;
    *px <<= 1;
    show("derefop", x);
    show("ternfn", (x > 5 ? dbl : inc)(10));
    show("sizeofs", sizeof x + sizeof(vals) + sizeof vals[0] + sizeof(struct WithArr));
    return out_done();
}

int later(int x) { return x * 7; }
