// Text functions against the PC's.
#include "check.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int hl_snprintf(char *, size_t, const char *, ...);
int hl_sprintf(char *, const char *, ...);
int hl_sscanf(const char *, const char *, ...);
double hl_atof(const char *);
char *hl_strtok(char *, const char *), *hl_strstr(const char *, const char *), *hl_strcat(char *, const char *);
char *hl_strchr(const char *, int), *hl_strrchr(const char *, int);
int hl_isspace(int), hl_isalpha(int), hl_isalnum(int), hl_toupper(int), hl_tolower(int);

static char mine[128], theirs[128];
#define SAME(room, ...) do { \
    memset(mine, 7, sizeof mine); memset(theirs, 7, sizeof theirs); \
    int a = hl_snprintf(mine, room, __VA_ARGS__), b = snprintf(theirs, room, __VA_ARGS__); \
    if (a != b || strcmp(mine, theirs)) { printf("line %d: \"%s\" (%d), not \"%s\" (%d)\n", __LINE__, mine, a, theirs, b); return 1; } \
} while (0)

int main(void) {
    static const int numbers[] = {0, 1, -1, 7, 42, -1234, 99999, 2147483647, -2147483647 - 1};
    for (int i = 0; i < 9; ++i) {
        int n = numbers[i];
        SAME(100, "%d|%i|%4d|%3d|%-6d|%06d|%+d|%u|%x|%X|%08x|%*d", n, n, n, n, n, n, n, n, n, n, n, 9, n);
    }
    for (int i = -200000; i < 200000; i += 7) {
        double d = i / 100.0, e = i / 1024.0;
        // Halves that are not exact in binary, like 1.85, may round the other way with one decimal.
        SAME(120, "%f %.0f %.2f %6.2f %4.2f %.4f %5.0f", d, d, d, d, d, d, d);
        SAME(120, "%f %.0f %.2f %6.2f %4.2f %.4f %3.1f %-9.2f|%09.2f", e, e, e, e, e, e, e, e, e);
    }
    SAME(100, "%.2f %f %.3f %.0f", 1e15, 999999.9999999, 0.9996, 0.5);
    SAME(100, "%f %+.1f", -0.0, 2.25);
    SAME(100, "<%s> <%8s> <%-8s> <%.2s> <%c> 100%% %s", "abc", "de", "fg", "hijk", 'z', "");
    for (int room = 0; room < 12; ++room) if (room) SAME((size_t)room, "%s%d", "hello", 12345);
    CHECK_EQ(hl_sprintf(mine, "%s%d", "sk_health", 2), 10);
    CHECK(!strcmp(mine, "sk_health2"));

    static const char *const reals[] = {"0", "1", "-1", "1.5", "-0.25", ".5", "5.", "  12.75abc", "123456789.125", "1e3", "2.5e-3",
                                        "1e", "abc", "", "-", "+8", "0.1", "3.14159265", "100000", "12345678901234567890"};
    for (unsigned i = 0; i < sizeof reals / sizeof *reals; ++i)
        if ((float)hl_atof(reals[i]) != (float)atof(reals[i])) { printf("atof %s: %g\n", reals[i], hl_atof(reals[i])); return 1; }
    for (int i = -100000; i < 100000; i += 3) {
        snprintf(mine, sizeof mine, "%.4f", i / 1000.0 + i / 7.0);
        CHECK_EQ(hl_atof(mine), atof(mine));
    }

    static const char *const colors[] = {"255 128 0 200", " 1 -2", "x", "", "7 8 9 10 11", "3,4"};
    for (int i = 0; i < 6; ++i) {
        int a[4] = {9, 9, 9, 9}, b[4] = {9, 9, 9, 9};
        CHECK_EQ(hl_sscanf(colors[i], "%d %d %d %d\n", a, a + 1, a + 2, a + 3), sscanf(colors[i], "%d %d %d %d\n", b, b + 1, b + 2, b + 3));
        CHECK(!memcmp(a, b, sizeof a));
    }
    unsigned x = 0;
    CHECK(hl_sscanf("1fA", "%x", &x) == 1 && x == 0x1fa);

    strcpy(mine, ";one;;two; three"); strcpy(theirs, mine);
    char *a = hl_strtok(mine, "; "), *b = strtok(theirs, "; ");
    for (int i = 0; i < 5; ++i) {
        CHECK_EQ(!a, !b);
        if (a) CHECK(!strcmp(a, b));
        a = hl_strtok(NULL, "; "); b = strtok(NULL, "; ");
    }
    static const char *const words[] = {"", "a", "ab", "abcab", "models/scientist.mdl", ".mdl", "cab"};
    for (int i = 0; i < 7; ++i) for (int j = 0; j < 7; ++j) {
        CHECK(hl_strstr(words[i], words[j]) == strstr(words[i], words[j]));
        CHECK(hl_strchr(words[i], words[j][0]) == strchr(words[i], words[j][0]));
        CHECK(hl_strrchr(words[i], words[j][0]) == strrchr(words[i], words[j][0]));
        strcpy(mine, words[i]);
        hl_strcat(mine, words[j]);
        CHECK(!strncmp(mine, words[i], strlen(words[i])) && !strcmp(mine + strlen(words[i]), words[j]));
    }
    for (int c = 0; c < 128; ++c) {
        CHECK_EQ(!!hl_isspace(c), !!isspace(c)); CHECK_EQ(!!hl_isalpha(c), !!isalpha(c)); CHECK_EQ(!!hl_isalnum(c), !!isalnum(c));
        CHECK_EQ(hl_toupper(c), toupper(c)); CHECK_EQ(hl_tolower(c), tolower(c));
    }
    return 0;
}
