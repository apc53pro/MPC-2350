// The few C library functions that the VM and the compiler use. newlib's own are not position independent.
#include <stddef.h>
#include <stdint.h>

typedef uint32_t __attribute__((may_alias)) Word;
#define ALIGNED(a, b) ((((uintptr_t)(a) | (uintptr_t)(b)) & 3) == 0)

void *memcpy(void *restrict to, const void *restrict from, size_t n) {
    unsigned char *d = to;
    const unsigned char *s = from;
    if (ALIGNED(d, s)) {
        for (; n >= 16; n -= 16, d += 16, s += 16) {
            uint32_t a = ((const Word *)s)[0], b = ((const Word *)s)[1], c = ((const Word *)s)[2], e = ((const Word *)s)[3];
            ((Word *)d)[0] = a; ((Word *)d)[1] = b; ((Word *)d)[2] = c; ((Word *)d)[3] = e;
        }
        for (; n >= 4; n -= 4, d += 4, s += 4) *(Word *)d = *(const Word *)s;
    }
    while (n--) *d++ = *s++;
    return to;
}
void *memmove(void *to, const void *from, size_t n) {
    unsigned char *d = to;
    const unsigned char *s = from;
    if ((uintptr_t)d - (uintptr_t)s >= n) {         // forwards is safe, also when to lies below from
        if (ALIGNED(d, s)) for (; n >= 4; n -= 4, d += 4, s += 4) *(Word *)d = *(const Word *)s;
        while (n--) *d++ = *s++;
        return to;
    }
    if (ALIGNED(d, s)) {
        while (n & 3) { --n; d[n] = s[n]; }
        while (n) { n -= 4; *(Word *)(d + n) = *(const Word *)(s + n); }
    }
    while (n--) d[n] = s[n];
    return to;
}
void *memset(void *to, int value, size_t n) {
    unsigned char *d = to;
    uint32_t word = (unsigned char)value * 0x01010101u;
    for (; n && ((uintptr_t)d & 3); --n) *d++ = (unsigned char)value;
    for (; n >= 16; n -= 16, d += 16) { ((Word *)d)[0] = word; ((Word *)d)[1] = word; ((Word *)d)[2] = word; ((Word *)d)[3] = word; }
    for (; n >= 4; n -= 4, d += 4) *(Word *)d = word;
    while (n--) *d++ = (unsigned char)value;
    return to;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; --n, ++x, ++y) if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s) { const char *p = s; while (*p) ++p; return (size_t)(p - s); }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) ++a, ++b;
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; --n, ++a, ++b) if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}
char *strcpy(char *to, const char *from) { for (char *d = to; (*d = *from); ++d, ++from) {} return to; }
char *strcat(char *to, const char *from) { char *d = to; while (*d) ++d; while ((*d = *from)) ++d, ++from; return to; }
char *strchr(const char *s, int c) { for (;; ++s) { if (*s == (char)c) return (char *)(uintptr_t)s; if (!*s) return NULL; } }
char *strstr(const char *s, const char *what) {
    for (size_t n = strlen(what); *s; ++s) if (!strncmp(s, what, n)) return (char *)s;
    return *what ? NULL : (char *)s;
}
char *strrchr(const char *s, int c) { const char *at = NULL; do if (*s == (char)c) at = s; while (*s++); return (char *)(uintptr_t)at; }
