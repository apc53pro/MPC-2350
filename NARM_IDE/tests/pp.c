#include "testlib.h"
#define SQR(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CAT(a, b) a##b
#define STR(x) #x
#define XSTR(x) STR(x)
#define N 10
#define SUM(...) sum3(__VA_ARGS__)
#define EMPTY
#if N > 5 && defined(SQR)
#define BIG 1
#else
#define BIG 0
#endif
#ifdef NOPE
#error should not happen
#elif N == 10
#define TEN 1
#endif
#ifndef TEN
#define TEN 0
#endif
int sum3(int a, int b, int c) { return a + b + c; }
int CAT(my, func)() { return 77; }
int main()
{
    int xy = 5;
    show("sqr", SQR(3 + 1));
    show("max", MAX(MAX(1, 9), MAX(4, 2)));
    show("cat", CAT(x, y));
    out_s(STR(hello world)); out_nl();
    out_s(XSTR(N)); out_nl();
    show("sum", SUM(1, 2, 3));
    show("big", BIG);
    show("ten", TEN);
    show("func", myfunc());
    show("line", __LINE__ > 0);
    EMPTY show("empty", 1);
#if 0
    this is skipped
#endif
#if (3 * 4) % 5 == 2
    show("ppexpr", 1);
#endif
    return out_done();
}
