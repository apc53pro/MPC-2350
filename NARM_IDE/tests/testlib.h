/* testlib.h: output for differential tests (ncc on NARM vs gcc on the PC).
 * Tests write text with out_*() and call out_done() at the end; the text
 * lands in /out.txt under the runner's root. */
#ifndef TESTLIB_H
#define TESTLIB_H

#ifndef __NARM__
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdbool.h>
static int narm_file_create(const char *p, unsigned st)
{
    FILE *f = fopen(p + 1, "wb");
    (void)st;
    if (!f) return 0;
    fclose(f);
    return 1;
}
static int narm_file_write(const char *p, const void *b, unsigned off, unsigned n, unsigned st)
{
    FILE *f = fopen(p + 1, "r+b");
    (void)st;
    if (!f) return -4;
    fseek(f, (long)off, SEEK_SET);
    fwrite(b, 1, n, f);
    fclose(f);
    return (int)n;
}
/* One open file is enough for the tests. */
static FILE *tlOpen;
static int narm_file_open(const char *p, unsigned flags, unsigned reserve)
{
    (void)reserve;
    tlOpen = fopen(p + 1, flags & 8 ? "w+b" : flags & 2 ? "r+b" : "rb");
    return tlOpen ? 8 : -3;
}
static int narm_file_read_open(int h, void *b, unsigned off, unsigned n)
{
    (void)h;
    fseek(tlOpen, (long)off, SEEK_SET);
    return (int)fread(b, 1, n, tlOpen);
}
static int narm_file_write_open(int h, const void *b, unsigned off, unsigned n)
{
    (void)h;
    fseek(tlOpen, (long)off, SEEK_SET);
    return (int)fwrite(b, 1, n, tlOpen);
}
static int narm_file_sync(int h) { (void)h; return fflush(tlOpen); }
static int narm_file_close(int h) { (void)h; return fclose(tlOpen); }
#endif

char tlBuf[65536];
int tlLen;

void out_c(int c)
{
    if (tlLen < 65535) tlBuf[tlLen++] = (char)c;
}

void out_s(char *s)
{
    while (*s) out_c(*s++);
}

void out_u(unsigned v)
{
    char t[12];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) out_c(t[--n]);
}

void out_i(int v)
{
    if (v < 0) { out_c('-'); out_u(0u - (unsigned)v); }
    else out_u((unsigned)v);
}

void out_x(unsigned v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) out_c("0123456789abcdef"[(v >> i) & 15u]);
}

void out_f(float f)
{
    unsigned u;
    memcpy(&u, &f, 4);
    out_x(u);
}

void out_nl() { out_c('\n'); }

/* label: value */
void show(char *label, int v) { out_s(label); out_s(": "); out_i(v); out_nl(); }
void showu(char *label, unsigned v) { out_s(label); out_s(": "); out_u(v); out_nl(); }
void showf(char *label, float v) { out_s(label); out_s(": "); out_f(v); out_nl(); }

int out_done()
{
    narm_file_create("/out.txt", 0);
    narm_file_write("/out.txt", tlBuf, 0, (unsigned)tlLen, 0);
    return 0;
}

#endif
