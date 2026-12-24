// The few C library functions GCC and Valve's code expect. The program is
// linked without a C library: newlib's own copies are not position independent.
#include <stddef.h>
#include <stdint.h>

__attribute__((weak)) void plat_exit(int status) { (void)status; }     // programs without a platform layer

typedef uint32_t __attribute__((may_alias)) Word;

void *memcpy(void *restrict to, const void *restrict from, size_t n) {
    unsigned char *d = to;
    const unsigned char *s = from;
    if ((((uintptr_t)d | (uintptr_t)s) & 3) == 0) {
        for (; n >= 16; n -= 16, d += 16, s += 16) {
            uint32_t a = ((const Word *)s)[0], b = ((const Word *)s)[1];
            uint32_t c = ((const Word *)s)[2], e = ((const Word *)s)[3];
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
    if (d <= s) while (n--) *d++ = *s++;
    else while (n--) d[n] = s[n];
    return to;
}

void *memset(void *to, int value, size_t n) {
    unsigned char *d = to;
    uint32_t word = (unsigned char)value * 0x01010101u;
    for (; n && ((uintptr_t)d & 3); --n) *d++ = (unsigned char)value;
    for (; n >= 4; n -= 4, d += 4) *(Word *)d = word;
    while (n--) *d++ = (unsigned char)value;
    return to;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; --n, ++x, ++y) if (*x != *y) return *x - *y;
    return 0;
}

// Strings.
size_t strlen(const char *s) { const char *p = s; while (*p) ++p; return (size_t)(p - s); }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) ++a, ++b;
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; --n, ++a, ++b) if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int strncasecmp(const char *a, const char *b, size_t n) {
    for (; n; --n, ++a, ++b) if (lower(*a) != lower(*b) || !*a) return lower((unsigned char)*a) - lower((unsigned char)*b);
    return 0;
}
int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, 0x7fffffff); }
char *stpcpy(char *to, const char *from) { while ((*to = *from++)) ++to; return to; }
// Not through stpcpy: the compiler turns an stpcpy whose result is unused back into strcpy.
char *strcpy(char *to, const char *from) { for (char *d = to; (*d = *from); ++d, ++from) {} return to; }
char *strncpy(char *to, const char *from, size_t n) {
    char *p = to;
    for (; n && *from; --n) *p++ = *from++;
    while (n--) *p++ = 0;
    return to;
}
int atoi(const char *s) {
    int value = 0, minus = 0;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '-' || *s == '+') minus = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; ++s) value = value * 10 + *s - '0';
    return minus ? -value : value;
}

// Character classes in the layout <ctype.h> expects, one entry late for EOF.
const char _ctype_[257] = {
    [1 ... 9] = 040, [10 ... 14] = 050, [15 ... 32] = 040, [33] = 0210, [34 ... 48] = 020, [49 ... 58] = 04,
    [59 ... 65] = 020, [66 ... 71] = 0101, [72 ... 91] = 01, [92 ... 97] = 020, [98 ... 103] = 0102,
    [104 ... 123] = 02, [124 ... 127] = 020, [128] = 040};

// Math in single precision: callers store the results as floats.
static float sine(float x) {
    const float pi = 3.14159265358979f;
    float turns = __builtin_floorf(x * (1.0f / (2 * pi)) + 0.5f);
    x = (x - turns * 6.28125f) - turns * 0.00193530717958648f;      // 2 pi in two parts
    if (x > pi / 2) x = pi - x;
    if (x < -pi / 2) x = -pi - x;
    float y = x * x;
    return x * (1 + y * (-1.0f / 6 + y * (1.0f / 120 + y * (-1.0f / 5040 + y * (1.0f / 362880)))));
}
float sinf(float x) { return sine(x); }
float cosf(float x) { return sine(x + 1.57079632679490f); }
double sin(double x) { return sine((float)x); }
double cos(double x) { return cosf((float)x); }
double sqrt(double x) { return __builtin_sqrtf((float)x); }
float atan2f(float y, float x) {
    float ax = __builtin_fabsf(x), ay = __builtin_fabsf(y);
    if (ax == 0 && ay == 0) return 0;
    int steep = ay > ax;
    float t = steep ? ax / ay : ay / ax, s = t * t;
    float a = t * (0.99997726f + s * (-0.33262347f + s * (0.19354346f + s * (-0.11643287f + s * (0.05265332f - s * 0.01172120f)))));
    if (steep) a = 1.57079632679490f - a;
    if (x < 0) a = 3.14159265358979f - a;
    return y < 0 ? -a : a;
}
double atan2(double y, double x) { return atan2f((float)y, (float)x); }
double acos(double x) { float c = (float)x; return atan2f(__builtin_sqrtf(1 - c * c), c); }

// Constructors of global C++ objects, which nothing else calls.
#ifdef __arm__
extern void (*const _init_start[])(void), (*const _init_end[])(void);
void run_constructors(void) { for (void (*const *f)(void) = _init_start; f != _init_end; ++f) (*f)(); }
#endif

float fmodf(float a, float b) {
    float x = __builtin_fabsf(a), y = __builtin_fabsf(b);
    if (!(y > 0) || !(x < 3.4e38f)) return 0.0f / 0.0f;
    while (x >= y) {                    // each step is exact
        float part = y;
        while (part * 2 <= x) part *= 2;
        x -= part;
    }
    return a < 0 ? -x : x;
}
double fmod(double a, double b) { return fmodf((float)a, (float)b); }
// To about 6 digits, for a > 0 only.
double pow(double a, double b) {
    union { float f; uint32_t u; } x = {(float)a};
    if (!(x.f > 0)) return b == 0;
    int e = (int)(x.u >> 23) - 127;
    x.u = (x.u & 0x7fffff) | 127u << 23;
    if (x.f > 1.41421356f) { x.f *= 0.5f; ++e; }
    float t = (x.f - 1) / (x.f + 1), s = t * t;
    float power = (float)b * ((float)e + 2.88539008f * t * (1 + s * (1.0f / 3 + s * (0.2f + s * (1.0f / 7 + s / 9)))));
    if (power < -126) return 0;
    if (power > 127.99f) power = 127.99f;
    float whole = __builtin_floorf(power + 0.5f), y = (power - whole) * 0.693147181f;
    x.f = 1 + y * (1 + y * (0.5f + y * (1.0f / 6 + y * (1.0f / 24 + y * (1.0f / 120 + y / 720)))));
    x.u += (uint32_t)(int)whole << 23;
    return x.f;
}

// Where a pure virtual function would be called: a program error.
void __cxa_pure_virtual(void) { plat_exit(126); for (;;) {} }

void abort(void) { plat_exit(125); for (;;) {} }
void __assert_func(const char *file, int line, const char *function, const char *what) {
    (void)file; (void)line; (void)function; (void)what;
    plat_exit(124);
    for (;;) {}
}
