#include "testlib.h"
struct Point { int x; int y; };
struct Rect { struct Point a; struct Point b; char name[8]; };
typedef struct Node { int value; struct Node *next; } Node;
union U { int i; unsigned char b[4]; float f; };
struct Mixed { char c; int i; short s; char d; };
enum Color { RED, GREEN = 5, BLUE, LAST = BLUE + 10 };

struct Rect gr = { { 1, 2 }, { 3, 4 }, "rect" };
struct Point gpts[3] = { { 10, 20 }, { 30, 40 }, { 50, 60 } };
Node nodes[4];
int garr[2][3] = { { 1, 2, 3 }, { 4, 5, 6 } };

int area(struct Rect *r) { return (r->b.x - r->a.x) * (r->b.y - r->a.y); }

int sum_list(Node *n)
{
    int s = 0;
    while (n) { s += n->value; n = n->next; }
    return s;
}

void move(struct Point *p, int dx, int dy) { p->x += dx; p->y += dy; }

int main()
{
    struct Rect r;
    struct Point p = { 7, 8 };
    struct Point q;
    int i;
    r.a.x = 0; r.a.y = 0; r.b.x = 5; r.b.y = 6;
    show("area", area(&r));
    show("garea", area(&gr));
    out_s(gr.name); out_nl();
    show("gpts", gpts[0].x + gpts[1].y + gpts[2].x);
    q = p;
    q.x++;
    show("copy", p.x * 100 + q.x);
    move(&q, 3, 4);
    show("move", q.x * 100 + q.y);
    for (i = 0; i < 4; i++) { nodes[i].value = i * 10; nodes[i].next = i < 3 ? &nodes[i + 1] : 0; }
    show("list", sum_list(nodes));
    show("list2", sum_list(&nodes[2]));
    union U u;
    u.i = 0x04030201;
    show("ub", u.b[0] + u.b[1] * 10 + u.b[3] * 100);
    u.f = 1.0f;
    showu("uf", (unsigned)u.i);
    show("mixed", sizeof(struct Mixed));
    show("rect", sizeof(struct Rect));
    show("enum", RED + GREEN * 10 + BLUE * 100 + LAST * 1000);
    enum Color c = BLUE;
    show("enumv", c);
    show("garr", garr[1][2] * 10 + garr[0][1]);
    int la[3][4];
    int j;
    for (i = 0; i < 3; i++) for (j = 0; j < 4; j++) la[i][j] = i * 4 + j;
    show("la", la[2][3] + la[1][0] * 100);
    struct Point *pp = gpts;
    pp++;
    show("pp", pp->x);
    show("pdiff", (int)(&gpts[2] - &gpts[0]));
    struct Point arr[2] = { { 1, 2 }, { 3 } };
    show("arr", arr[0].x + arr[0].y * 10 + arr[1].x * 100 + arr[1].y * 1000);
    struct Mixed m = { 'a', 1000, -3, 'z' };
    show("m", m.c + m.i + m.s + m.d);
    struct Rect r2 = gr;
    show("r2", r2.b.y);
    out_s(r2.name); out_nl();
    char *names[3];
    names[0] = "zero"; names[1] = "one"; names[2] = "two";
    out_s(names[2]); out_nl();
    return out_done();
}
