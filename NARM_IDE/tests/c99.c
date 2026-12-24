/* C99 features: designated initializers, compound literals, arrays sized by
 * their initializer, flexible array members, variable-length arrays,
 * __func__, K&R definitions, offsetof, hex floats, UCNs, main without a
 * return. */
#include "testlib.h"
#include <stddef.h>
#include <stdint.h>
#include <limits.h>

struct P { int x; int y; };
struct R { struct P a; struct P b; char name[8]; };
union U { int i; unsigned char b[4]; float f; };
struct Flex { int n; short d[]; };

struct P gp = { .y = 7, .x = 3 };
int garr[10] = { [2] = 5, [7] = 9, 10, [0] = 1 };
int gsz[] = { [4] = 1, 2 };
struct R gr = { .b.y = 4, .a = { 1, 2 }, .name = "rr", .b.x = 3 };
struct R grs[] = { [1].a.x = 11, [0] = { .name = "z" }, [2].b = { 5, 6 } };
union U gu = { .b = { 1, 2, 3, 4 } };
int *gcl = (int[]){ 10, 20, 30 };
struct P *gpp = &(struct P){ 8, 9 };
char gch[] = { "brace" };
double ghex = 0x1.8p3;
float ghexf = 0x.4p-2f;
const char *gucn = "\u00e9t\u00e9";

int sum_p(struct P *p) { return p->x * 10 + p->y; }
int sum_n(int n, int *v) { int s = 0; int i; for (i = 0; i < n; i++) s += v[i]; return s; }

int kr_add(a, b, c)
    int a;
    char *b;
    long c;
{
    return a + b[0] + (int)c;
}

int vla_sum(int n, int m)
{
    int a[n][m];
    int i;
    int j;
    int s = 0;
    for (i = 0; i < n; i++)
        for (j = 0; j < m; j++) a[i][j] = i * 100 + j;
    for (i = 0; i < n; i++) s += a[i][m - 1];
    return s + (int)sizeof(a) + (int)sizeof(a[0]);
}

int vla_loop(int n)
{
    int total = 0;
    int k;
    for (k = 1; k <= n; k++) {
        char buf[k * 64];
        int q;
        for (q = 0; q < k * 64; q++) buf[q] = (char)q;
        total += buf[k * 64 - 1];
        if (k == 3) continue;
        if (k == 1000) break;
    }
    return total;
}

int vla_param(int n, int v[n]) { return v[0] + v[n - 1]; }

typedef int Row[4];
int func_name_len(void) { return (int)sizeof(__func__) + __func__[0]; }

int main()
{
    int i;
    show("gp", gp.x * 100 + gp.y);
    for (i = 0; i < 10; i++) out_i(garr[i]), out_c(' ');
    out_nl();
    show("gsz", (int)(sizeof(gsz) / sizeof(gsz[0])) * 100 + gsz[4] * 10 + gsz[5]);
    show("gr", gr.a.x * 1000 + gr.a.y * 100 + gr.b.x * 10 + gr.b.y);
    out_s(gr.name); out_nl();
    show("grs", (int)(sizeof(grs) / sizeof(grs[0])) * 1000 + grs[1].a.x * 10 + grs[2].b.y);
    out_s(grs[0].name); out_nl();
    show("gu", gu.b[2]);
    show("gcl", gcl[0] + gcl[1] + gcl[2]);
    show("gpp", sum_p(gpp));
    show("gch", (int)sizeof(gch));
    show("hex", (int)ghex);
    showf("hexf", ghexf);
    { int ul = 0; while (gucn[ul]) ul++; show("ucn", ul); }

    /* locals */
    struct P lp = { .y = 2 };
    int la[] = { 4, 5, 6, [5] = 1 };
    char ls[] = "hello";
    char lb[] = { "hi" };
    struct R lr = { .name = { 'a', 'b' }, .b.x = -1 };
    union U lu = { .f = 1.0f };
    int lz[5] = { [1] = 3, [3] = 4 };
    show("lp", lp.x * 10 + lp.y);
    show("la", (int)sizeof(la) + la[2] + la[5] + la[4]);
    show("ls", (int)sizeof(ls) * 10 + (int)sizeof(lb));
    show("lr", lr.b.x + lr.name[1] + lr.a.y);
    showu("lu", lu.b[3]);
    for (i = 0; i < 5; i++) out_i(lz[i]);
    out_nl();

    /* compound literals */
    show("cl1", sum_p(&(struct P){ .x = 4, .y = 5 }));
    show("cl2", sum_n(4, (int[]){ 1, 2, 3, 4 }));
    show("cl3", ((struct P){ 6, 7 }).y);
    show("cl4", (int[]){ 9, 8, 7 }[1]);
    show("cl5", (int)sizeof((char[]){ 1, 2, 3, 4, 5 }));
    struct P cp = (struct P){ .y = 3, .x = 2 };
    show("cl6", cp.x + cp.y * 10);
    int *pl = (int[3]){ 0 };
    pl[1] = 5;
    show("cl7", pl[0] + pl[1] + pl[2]);
    for (i = 0; i < 3; i++) {
        int *q = (int[]){ i, i * 2 };
        out_i(q[0] + q[1]);
    }
    out_nl();

    /* flexible array member */
    union { struct Flex f; char raw[32]; } fx;
    fx.f.n = 3;
    for (i = 0; i < 3; i++) fx.f.d[i] = (short)(i + 40);
    show("flex", (int)sizeof(struct Flex) * 1000 + fx.f.d[2] + (int)offsetof(struct Flex, d));

    /* variable-length arrays */
    show("vla", vla_sum(3, 5));
    show("vloop", vla_loop(6));
    int vv[5] = { 1, 2, 3, 4, 5 };
    show("vparm", vla_param(5, vv));
    int n = 7;
    double dv[n];
    show("vsz", (int)sizeof(dv) + (int)sizeof(int[n][3]));
    Row rows[2] = { { 1, 2, 3, 4 }, [1][2] = 9 };
    show("rows", rows[0][3] + rows[1][2]);

    /* misc */
    show("kr", kr_add(1, "A", 2L));
    show("func", func_name_len());
    show("offs", (int)offsetof(struct R, b.y) + (int)offsetof(struct R, name[3]));
    show("lim", INT_MAX == 2147483647 && INT64_MIN < 0 && UINT16_MAX == 65535);
    show("int64", (int)(INT64_C(1) << 40 >> 38));
    out_done();
}
