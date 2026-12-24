#include "testlib.h"
char gbuf[32] = "hello";
char *gp = gbuf + 1;
char *msgs[] = { "alpha", "beta", "gamma" };
int vals[] = { 3, 1, 4, 1, 5, 9, 2, 6 };
int *pv = &vals[2];
int strlen2(char *s) { int n = 0; while (*s++) n++; return n; }
void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
void sort(int *v, int n)
{
    int i, j;
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) if (v[j] < v[i]) swap(&v[i], &v[j]);
}
int main()
{
    int i;
    out_s(gbuf); out_nl();
    out_s(gp); out_nl();
    out_s(msgs[1]); out_nl();
    show("nmsgs", sizeof(vals) / sizeof(vals[0]));
    show("pv", *pv + pv[1]);
    show("len", strlen2(msgs[2]));
    sort(vals, 8);
    for (i = 0; i < 8; i++) out_i(vals[i]);
    out_nl();
    char loc[16] = "abc";
    loc[3] = 'd';
    loc[4] = 0;
    out_s(loc); out_nl();
    char loc2[] = "xyz";
    show("loc2", sizeof(loc2));
    int arr[5] = { 1, 2 };
    show("arr", arr[0] + arr[1] + arr[2] + arr[4]);
    int *p = arr;
    *p++ = 10;
    *p = 20;
    show("p", arr[0] + arr[1]);
    p += 2;
    show("pdiff", (int)(p - arr));
    unsigned char bytes[4];
    unsigned *wp = (unsigned *)bytes;
    *wp = 0x11223344u;
    show("bytes", bytes[0] + bytes[3]);
    char *s = "string";
    show("idx", s[3]);
    show("idx2", "lit"[1]);
    memset(arr, 0, sizeof(arr));
    show("memset", arr[0] + arr[4]);
    memcpy(gbuf, "copy!", 6);
    out_s(gbuf); out_nl();
    memmove(gbuf + 1, gbuf, 5);
    out_s(gbuf); out_nl();
    int **pp = &p;
    **pp = 42;
    show("pp", arr[2]);
    void *vp = arr;
    show("vp", ((int *)vp)[2]);
    show("null", p != 0);
    return out_done();
}
