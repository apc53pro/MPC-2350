// The board's own library functions against the PC's.
#include "check.h"
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <strings.h>
#define X(name) hl_##name
#define memcpy X(memcpy)
#define memmove X(memmove)
#define memset X(memset)
#define memcmp X(memcmp)
#define strlen X(strlen)
#define strcmp X(strcmp)
#define strncmp X(strncmp)
#define strcasecmp X(strcasecmp)
#define strncasecmp X(strncasecmp)
#define stpcpy X(stpcpy)
#define strcpy X(strcpy)
#define strncpy X(strncpy)
#define atoi X(atoi)
#define abort X(abort)
#define sinf X(sinf)
#define cosf X(cosf)
#define sin X(sin)
#define cos X(cos)
#define sqrt X(sqrt)
#define atan2f X(atan2f)
#define atan2 X(atan2)
#define acos X(acos)
#define fmodf X(fmodf)
#define fmod X(fmod)
#define pow X(pow)
#include "../../src/platform/runtime.c"
#undef memcpy
#undef memmove
#undef memset
#undef memcmp
#undef strlen
#undef strcmp
#undef strncmp
#undef strcasecmp
#undef strncasecmp
#undef stpcpy
#undef strcpy
#undef strncpy
#undef atoi
#undef abort
#undef sinf
#undef cosf
#undef sin
#undef cos
#undef sqrt
#undef atan2f
#undef atan2
#undef acos
#undef fmodf
#undef fmod
#undef pow
double __aeabi_ddiv(double a, double b);

static uint64_t seed = 1;
static uint64_t next(void) { seed ^= seed << 13; seed ^= seed >> 7; return seed ^= seed << 17; }
static int sign(int v) { return (v > 0) - (v < 0); }

int main(void) {
    for (int i = 0; i < 3000000; ++i) {
        union { uint64_t u; double d; } a = {next()}, b = {next()}, q, want;
        if (i & 1) { a.d = (double)(int)(a.u >> 40) / 8; b.d = (double)(int)(b.u >> 50); }
        if (fpclassify(a.d) == FP_SUBNORMAL || fpclassify(b.d) == FP_SUBNORMAL) continue;
        q.d = __aeabi_ddiv(a.d, b.d);
        want.d = a.d / b.d;
        if (isnan(want.d)) { CHECK(isnan(q.d)); continue; }
        if (fabs(want.d) <= 2.3e-308) continue;         // rounds to or below the smallest normal number
        if (q.u != want.u) { printf("%a / %a = %a, not %a\n", a.d, b.d, want.d, q.d); return 1; }
    }
    for (int i = -200000; i <= 200000; ++i) {
        float x = (float)i * 0.0005f;
        CHECK(fabs(hl_sinf(x) - sin(x)) < 2e-5);
        CHECK(fabs(hl_cosf(x) - cos(x)) < 2e-5);
        float c = (float)i / 200000;
        CHECK(fabs(hl_acos(c) - acos(c)) < 4e-4);
        float limit = (float)(1 + (next() >> 50)) / 16;
        CHECK_EQ(hl_fmodf(x * 40, limit), fmodf(x * 40, limit));
        if (i > 0) CHECK(fabs(hl_pow(x, 0.6) / pow(x, 0.6) - 1) < 3e-6);
        float y = (float)(int)(next() >> 45) - 262144, z = (float)(int)(next() >> 45) - 262144;
        CHECK(fabs(hl_atan2(y, z) - atan2(y, z)) < 2e-5);
    }
    static const char *const words[] = {"", "a", "A", "abc", "ABD", "func_wall", "FUNC_WALL", "func_water", "-12x", "+7", " 45", "0"};
    for (int i = 0; i < 12; ++i) for (int j = 0; j < 12; ++j) {
        const char *a = words[i], *b = words[j];
        CHECK_EQ(sign(hl_strcmp(a, b)), sign(strcmp(a, b)));
        CHECK_EQ(sign(hl_strcasecmp(a, b)), sign(strcasecmp(a, b)));
        for (size_t n = 0; n < 11; ++n) {
            CHECK_EQ(sign(hl_strncmp(a, b, n)), sign(strncmp(a, b, n)));
            CHECK_EQ(sign(hl_strncasecmp(a, b, n)), sign(strncasecmp(a, b, n)));
            char mine[16], theirs[16];
            memset(mine, 7, 16); memset(theirs, 7, 16);
            hl_strncpy(mine, a, n); strncpy(theirs, a, n);
            CHECK(!memcmp(mine, theirs, 16));
        }
        CHECK_EQ(hl_atoi(a), atoi(a));
        CHECK_EQ(hl_strlen(a), strlen(a));
    }
    for (int c = 0; c < 128; ++c) {
        int f = _ctype_[c + 1];
        CHECK_EQ(!!(f & 1), !!isupper(c)); CHECK_EQ(!!(f & 2), !!islower(c)); CHECK_EQ(!!(f & 4), !!isdigit(c));
        CHECK_EQ(!!(f & 010), !!isspace(c)); CHECK_EQ(!!(f & 020), !!ispunct(c)); CHECK_EQ(!!(f & 040), !!iscntrl(c));
    }
    return 0;
}
