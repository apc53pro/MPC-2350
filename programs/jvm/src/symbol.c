#include "class.h"

enum { HEADS = 4096 };
static Ref heads[HEADS];                    // records: next, hash, length, text and a zero
static Ref top = CLASS_AT;

Ref class_top(void) { return top; }
Ref class_alloc(uint32_t bytes) {
    Ref at = top;
    if (STACK_AT - top < bytes + 8) vm_fatal("too many classes: %u MB of class data", (top - CLASS_AT) >> 20);
    top = (top + bytes + 3) & ~3u;
    return at;
}
Ref class_alloc_page(uint32_t bytes) {
    if ((top & (PAGE - 1)) + bytes > PAGE) top = (top + PAGE - 1) & ~(PAGE - 1u);
    return class_alloc(bytes);
}

static uint32_t hash_more(uint32_t h, const uint8_t *p, uint32_t n) { while (n--) h = (h ^ *p++) * 16777619u; return h; }
static bool same(Ref a, const uint8_t *p, uint32_t n) {
    while (n) {
        uint32_t k = PAGE - (a & (PAGE - 1));
        if (k > n) k = n;
        if (memcmp(mem_host(a, false), p, k)) return false;
        a += k; p += k; n -= k;
    }
    return true;
}
static Ref look(uint32_t h, uint32_t n) { Ref s = heads[h % HEADS]; while (s && !(mem_r32(s + 4) == h && mem_r32(s + 8) == n)) s = mem_r32(s); return s; }
static Ref next_like(Ref s, uint32_t h, uint32_t n) { do s = mem_r32(s); while (s && !(mem_r32(s + 4) == h && mem_r32(s + 8) == n)); return s; }
static Ref add(uint32_t h, uint32_t n) {
    Ref s = class_alloc(12 + n + 1);
    mem_w32(s, heads[h % HEADS]); mem_w32(s + 4, h); mem_w32(s + 8, n);
    return heads[h % HEADS] = s;
}

Ref sym_n(const char *utf8, uint32_t n) {
    uint32_t h = hash_more(2166136261u, (const uint8_t *)utf8, n);
    for (Ref s = look(h, n); s; s = next_like(s, h, n)) if (same(s + 12, (const uint8_t *)utf8, n)) return s;
    Ref s = add(h, n);
    mem_write(s + 12, utf8, n);
    return s;
}
Ref sym(const char *utf8) { return sym_n(utf8, (uint32_t)strlen(utf8)); }

Ref sym_from(Ref bytes, uint32_t n) {
    uint8_t part[256];
    if (n <= sizeof part) { mem_read(bytes, part, n); return sym_n((const char *)part, n); }
    uint32_t h = 2166136261u;
    for (uint32_t i = 0, k; i < n; i += k) { k = n - i < sizeof part ? n - i : sizeof part; mem_read(bytes + i, part, k); h = hash_more(h, part, k); }
    for (Ref s = look(h, n); s; s = next_like(s, h, n)) {
        uint32_t i = 0, k;
        for (; i < n; i += k) { k = n - i < sizeof part ? n - i : sizeof part; mem_read(bytes + i, part, k); if (!same(s + 12 + i, part, k)) break; }
        if (i >= n) return s;
    }
    Ref s = add(h, n);
    mem_copy(s + 12, bytes, n);
    return s;
}
bool sym_is(Ref s, const char *utf8) { uint32_t n = (uint32_t)strlen(utf8); return mem_r32(s + 8) == n && same(s + 12, (const uint8_t *)utf8, n); }
uint32_t sym_length(Ref s) { return mem_r32(s + 8); }
void sym_copy(Ref s, char *to, uint32_t size) {
    uint32_t n = s ? sym_length(s) : 0;
    if (n > size - 1) n = size - 1;
    if (n) mem_read(s + 12, to, n);
    to[n] = 0;
}
const char *sym_text(Ref s) {
    static char text[4][512];
    static unsigned turn;
    char *t = text[turn++ % 4];
    sym_copy(s, t, sizeof text[0]);
    return t;
}
