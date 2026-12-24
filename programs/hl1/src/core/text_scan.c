#include "text_scan.h"
#include <stddef.h>

const char *scan_token(const char *s, char *out, int size) {
    int n = 0;
    while (*s && *s != '"' && *s != '{' && *s != '}') ++s;
    if (!*s) return NULL;
    if (*s != '"') { out[0] = *s; out[1] = 0; return s + 1; }
    for (++s; *s && *s != '"'; ++s) if (n < size - 1) out[n++] = *s;
    out[n] = 0;
    return *s ? s + 1 : s;
}

static const char *number(const char *s, float *out) {
    float value = 0, place = 1, sign = 1;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '-' || *s == '+') sign = *s++ == '-' ? -1.0f : 1.0f;
    for (; *s >= '0' && *s <= '9'; ++s) value = value * 10 + (float)(*s - '0');
    if (*s == '.') for (++s; *s >= '0' && *s <= '9'; ++s) value += (float)(*s - '0') * (place *= 0.1f);
    *out = value * sign;
    while (*s && *s != ' ' && *s != '\t') ++s;
    return s;
}

int scan_int(const char *s) { float v; number(s, &v); return (int)v; }
void scan_vector(const char *s, float out[3]) { for (int i = 0; i < 3; ++i) s = number(s, &out[i]); }
