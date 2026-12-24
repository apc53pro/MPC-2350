#include "testlib.h"
int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
int many(int a, int b, int c, int d, int e, int f, int g) { return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7; }
int (*fp)(int);
int twice(int x) { return x * 2; }
int thrice(int x) { return x * 3; }
int apply(int (*f)(int), int v) { return f(v); }
int (*table[2])(int) = { twice, thrice };
int counter() { static int n = 0; return ++n; }

int classify(int v)
{
    switch (v) {
    case 0: return 100;
    case 1:
    case 2: return 200;
    case -5: return 300;
    case 1000: return 400;
    default: return 500;
    }
}

int fallthrough(int v)
{
    int r = 0;
    switch (v) {
    case 1: r += 1;
    case 2: r += 10; break;
    case 3: r += 100;
    default: r += 1000;
    }
    return r;
}

int main()
{
    int i, s;
    show("fib", fib(20));
    show("many", many(1, 2, 3, 4, 5, 6, 7));
    fp = twice;
    show("fp", fp(21));
    show("apply", apply(thrice, 5));
    show("table", table[0](4) + table[1](4));
    counter(); counter();
    show("static", counter());
    s = 0;
    for (i = 0; i < 10; i++) { if (i == 3) continue; if (i == 8) break; s += i; }
    show("for", s);
    s = 0; i = 0;
    while (1) { i++; if (i > 5) break; s += i; }
    show("while", s);
    s = 0; i = 0;
    do { s += i; i += 3; } while (i < 20);
    show("do", s);
    s = 0;
    for (i = 0; i < 5; i++) {
        int j;
        for (j = 0; j < 5; j++) {
            if (j > i) break;
            s += j;
        }
    }
    show("nested", s);
    show("sw", classify(0) + classify(2) + classify(-5) + classify(1000) + classify(7));
    show("ft", fallthrough(1) + fallthrough(2) * 2 + fallthrough(3) * 3 + fallthrough(9));
    i = 0;
again:
    i++;
    if (i < 10) goto again;
    show("goto", i);
    s = 0;
    for (i = 0; i < 3; i++) for (int k = 0; k < 3; k++) s += k;
    show("fordecl", s);
    int n = 0;
    for (;;) { if (++n == 7) break; }
    show("forever", n);
    s = 0;
    for (i = 0, n = 10; i < n; i++, n--) s++;
    show("comma", s);
    i = 5;
    s = i > 3 && i < 10 || i == 100;
    show("logic", s);
    s = 0;
    if (i) if (i > 10) s = 1; else s = 2;
    show("dangling", s);
    return out_done();
}
