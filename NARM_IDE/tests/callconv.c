/* Structs passed and returned by value, variadic functions with stdarg.h. */
#include "testlib.h"
#include <stdarg.h>

struct P { int x; int y; };
struct C { char a; char b; char c; };
struct Big { int v[20]; double d; };
struct M { char tag; double d; long long q; };

struct P mkp(int x, int y) { struct P p; p.x = x; p.y = y; return p; }
struct P addp(struct P a, struct P b) { struct P r = { a.x + b.x, a.y + b.y }; return r; }
int dot(struct P a, struct P b) { return a.x * b.x + a.y * b.y; }
struct C mkc(char a) { struct C c = { a, (char)(a + 1), (char)(a + 2) }; return c; }
int csum(int k, struct C c, int z) { return k + c.a + c.b + c.c + z; }
int mixed(int a, double d, struct P p, long long q, struct C c) { return a + (int)d + p.x + p.y + (int)q + c.c; }

struct Big mkbig(int base)
{
    struct Big b;
    int i;
    for (i = 0; i < 20; i++) b.v[i] = base + i;
    b.d = base * 0.5;
    return b;
}
int bigsum(struct Big b, int extra)
{
    int s = extra;
    int i;
    for (i = 0; i < 20; i++) s += b.v[i];
    b.v[0] = 999;            /* a copy: the caller's stays */
    return s + (int)b.d;
}
struct Big bump(struct Big b) { b.v[19] += 100; return b; }

struct M mkm(void) { struct M m = { 'm', 2.25, 1LL << 40 }; return m; }

int sum_ints(int n, ...)
{
    va_list ap;
    int s = 0;
    va_start(ap, n);
    while (n-- > 0) s += va_arg(ap, int);
    va_end(ap);
    return s;
}

double sum_mixed(const char *fmt, ...)
{
    va_list ap;
    double s = 0;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt == 'i') s += va_arg(ap, int);
        else if (*fmt == 'd') s += va_arg(ap, double);
        else if (*fmt == 'l') s += (double)va_arg(ap, long long);
        else if (*fmt == 'p') { struct P p = va_arg(ap, struct P); s += p.x * 10 + p.y; }
        else if (*fmt == 's') { char *t = va_arg(ap, char *); while (*t) s += *t++; }
    }
    va_end(ap);
    return s;
}

int vsum(int n, va_list ap) { int s = 0; while (n-- > 0) s += va_arg(ap, int); return s; }
int fwd(int n, ...)
{
    va_list ap;
    va_list cp;
    int r;
    va_start(ap, n);
    va_copy(cp, ap);
    r = vsum(n, ap) * 1000 + vsum(n, cp);
    va_end(cp);
    va_end(ap);
    return r;
}

struct P varstruct(int n, ...)
{
    va_list ap;
    struct P r = { 0, 0 };
    va_start(ap, n);
    while (n-- > 0) { struct P p = va_arg(ap, struct P); r = addp(r, p); }
    va_end(ap);
    return r;
}

long long last_wide(char c, long long w, ...)
{
    va_list ap;
    va_start(ap, w);
    long long x = va_arg(ap, long long);
    va_end(ap);
    return w + x + c;
}

int main()
{
    struct P a = mkp(3, 4);
    struct P b = { 10, 20 };
    show("mkp", a.x * 10 + a.y);
    show("addp", addp(a, b).y);
    show("dot", dot(a, b));
    show("nest", dot(addp(a, a), mkp(1, 1)));
    struct P c = addp(addp(a, b), addp(b, a));
    show("chain", c.x + c.y);
    show("mkc", mkc('A').c);
    show("csum", csum(1, mkc('a'), 2));
    show("mixed", mixed(1, 2.5, a, 1000000000000LL >> 20, mkc(5)));
    struct Big g = mkbig(7);
    show("big", bigsum(g, 1));
    show("bigv0", g.v[0]);
    show("bump", bump(g).v[19] + bump(bump(g)).v[19]);
    showf("bigd", (float)mkbig(3).d);
    struct M m = mkm();
    show("mkm", m.tag + (int)(m.d * 4) + (int)(m.q >> 36));
    struct P arr[2] = { mkp(1, 2), mkp(3, 4) };
    show("arr", dot(arr[0], arr[1]));
    struct P (*fp)(struct P, struct P) = addp;
    show("fptr", fp(a, b).x);
    a = mkp(a.y, a.x);  /* source and destination overlap */
    show("swap", a.x * 10 + a.y);

    show("ints", sum_ints(5, 1, 2, 3, 4, 5));
    show("ints0", sum_ints(0));
    show("mix", (int)sum_mixed("idlps", 7, 1.5, 300000000000LL - 299990000000LL, b, "ab", 99));
    float f = 2.75f;
    show("fprom", (int)(sum_mixed("dd", f, 0.25f) * 100));
    show("fwd", fwd(4, 1, 2, 3, 4));
    struct P vs = varstruct(3, a, b, mkp(100, 200));
    show("vs", vs.x * 1000 + vs.y);
    show("lw", (int)last_wide(1, 1LL << 33, 5LL) - (1 << 30) * 8);
    out_done();
    return 0;
}
