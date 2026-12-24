/* Bit-fields: layout, signedness, read, write, compound assignment, ++/--,
 * initializers, unions, anonymous members. */
#include "testlib.h"

struct A { unsigned a : 3; unsigned b : 5; int c : 4; unsigned d : 20; };
struct B { char c; int x : 7; short s : 9; unsigned char u : 2; _Bool f : 1; };
struct C { int a : 3; int : 0; int b : 3; unsigned : 4; unsigned e : 4; };
struct D { unsigned short lo : 12; unsigned short hi : 12; char tail; };
struct E { unsigned full : 32; int sfull : 32; unsigned char k : 8; };
struct F { int tag; union { int i; float f; }; struct { short p; short q; }; };
union G { unsigned w; struct { unsigned lo : 16; unsigned hi : 16; } h; };

struct A ga = { 5, 17, -3, 1000000 };
struct B gb = { 'q', -50, 200, 3, 1 };
struct C gc = { .b = -2, .e = 9, .a = 1 };
struct A gaz = { .d = 77 };

void dump(struct A *p) { out_u(p->a); out_c(','); out_u(p->b); out_c(','); out_i(p->c); out_c(','); out_u(p->d); out_nl(); }

int main()
{
    show("sA", (int)sizeof(struct A));
    show("sB", (int)sizeof(struct B));
    show("sC", (int)sizeof(struct C));
    show("sD", (int)sizeof(struct D));
    show("sE", (int)sizeof(struct E));
    show("sF", (int)sizeof(struct F));
    dump(&ga);
    dump(&gaz);
    show("gb", gb.c + gb.x * 1000 + gb.s + gb.u * 7 + gb.f);
    show("gc", gc.a * 100 + gc.b * 10 + gc.e);

    struct A a = { 1, 2, 3, 4 };
    a.a = 9;            /* truncates to 1 */
    a.c = 7;
    a.c++;              /* wraps to -8 */
    a.b += 30;          /* 32 -> 0 */
    a.d = 0xFFFFF;
    dump(&a);
    show("asg", (a.c = 9));   /* value as stored: -7 */
    show("pre", ++a.a);
    show("post", a.a--);
    show("now", a.a);
    a.d -= 1;
    a.d >>= 4;
    dump(&a);
    show("mix", a.a + a.b * 2 - a.c);
    show("neg", a.c < 0);
    show("cmp", a.d > 60000u);
    unsigned w = 0;
    memcpy(&w, &a, 4);
    showu("raw", w);

    struct B b;
    memset(&b, 0, sizeof b);
    b.x = -1;
    b.s = -256;
    b.u = 5;
    b.f = 2;
    show("b", b.x * 1000 + b.s + b.u * 10 + b.f);

    struct D d = { 4095, 2049, 'z' };
    d.lo++;
    show("d", d.lo + d.hi + d.tail);

    struct E e = { 0xFFFFFFFFu, -5, 255 };
    showu("efull", e.full);
    show("esf", e.sfull);
    e.k += 3;
    show("ek", e.k);

    struct F f;
    f.tag = 1;
    f.i = 42;
    f.p = 3;
    f.q = 4;
    show("f", f.tag + f.i + f.p * 10 + f.q * 100);
    f.f = 1.5f;
    showf("ff", f.f);

    union G g;
    g.w = 0x12345678u;
    showu("glo", g.h.lo);
    g.h.hi = 0xABCD;
    showu("gw", g.w);

    int i;
    struct A arr[3] = { [1] = { .c = -1 } };
    for (i = 0; i < 3; i++) { arr[i].b = i * 11; arr[i].a += i; }
    for (i = 0; i < 3; i++) dump(&arr[i]);
    out_done();
    return 0;
}
