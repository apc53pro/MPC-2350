// With -Xtest these replace the methods of the tests' output class T, which otherwise needs System.out.
#include "native.h"
#include "plat.h"
#include <stdio.h>

static NativeResult say(const char *text) { plat_out(1, text, (uint32_t)strlen(text)); return NAT_DONE; }
static NativeResult t_i(NativeCall *c) { char s[40]; snprintf(s, sizeof s, "%d\n", (int)c->args[0]); return say(s); }
static NativeResult t_l(NativeCall *c) { char s[40]; snprintf(s, sizeof s, "%lld\n", (long long)arg64(c->args)); return say(s); }
static NativeResult t_f(NativeCall *c) { char s[40]; uint32_t v = c->args[0]; if ((v & 0x7fffffff) > 0x7f800000) v = 0x7fc00000; snprintf(s, sizeof s, "%x\n", (unsigned)v); return say(s); }
static NativeResult t_d(NativeCall *c) { char s[40]; uint64_t v = arg64(c->args); if ((v & ~(1ull << 63)) > 0x7ffull << 52) v = 0x7ff8ull << 48; snprintf(s, sizeof s, "%llx\n", (unsigned long long)v); return say(s); }
static NativeResult t_s(NativeCall *c) {
    char s[4000];
    if (!c->args[0]) return say("null\n");
    uint32_t n = string_utf8(c->args[0], s, sizeof s - 1);
    s[n] = '\n'; s[n + 1] = 0;
    return say(s);
}
static const NativeEntry entries[] = {{"T", "i", "(I)V", t_i}, {"T", "l", "(J)V", t_l}, {"T", "f", "(F)V", t_f}, {"T", "d", "(D)V", t_d}, {"T", "s", "(Ljava/lang/String;)V", t_s}};
void test_start(void) { native_table(entries, 5); }
void test_replace(Ref cls) {
    for (uint32_t i = 0; i < CLASS_GET(cls, METHOD_COUNT); ++i) {
        Ref m = class_method(cls, i);
        uint32_t k = native_find(cls, METHOD_GET(m, NAME), METHOD_GET(m, DESC));
        if (k) METHOD_SET(m, NATIVE, k);
    }
}
