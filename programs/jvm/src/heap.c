#include "thread.h"
#include "plat.h"

#define NURSERY_AT 0x3c000000u
const uint16_t cell_size[SIZES] = {16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 584, 680, 816, 1024, 1360, 2048};
struct SizeGroup heap_groups[SIZES][2];
static uint8_t size_of_units[257];          // the smallest fitting size for each number of 8-byte units
PageInfo *heap_pages;
uint32_t heap_page_count, heap_pages_used, heap_pages_max, heap_large_free_from;
Ref nursery_at, nursery_end, nursery_top;
bool heap_unlimited;
static uint32_t lowest_free;
static Ref held;                            // a new object that a function here still needs
static uint32_t string_value, string_hash;

void heap_start(void) {
    heap_pages_max = config.heap_max / PAGE;
    uint64_t count = (uint64_t)heap_pages_max * 3 / 2 + 2 * config.nursery_pages + 128;
    heap_page_count = count > 0xbffff000u / PAGE ? 0xbffff000u / PAGE : (uint32_t)count;
    heap_pages = plat_ram(heap_page_count * (uint32_t)sizeof *heap_pages);
    for (uint32_t u = 0, k = 0; u <= 256; ++u) { while (cell_size[k] < u * 8) ++k; size_of_units[u] = (uint8_t)k; }
    nursery_at = nursery_top = NURSERY_AT;
    nursery_end = nursery_at + config.nursery_pages * PAGE;
    mem_pin_fast(nursery_at, config.nursery_pages);
    gc_root(&held);
}

// ---- the old area ----

void heap_page_free(uint32_t p) {
    mem_drop(page_at(p), 1);
    heap_pages[p] = (PageInfo){0};
    --heap_pages_used;
    if (p < lowest_free) lowest_free = p;
    if (p < heap_large_free_from) heap_large_free_from = p;
}
enum { NO_PAGE = 0xffffffff };
static uint32_t free_pages(uint32_t n) {
    uint32_t *from = n == 1 ? &lowest_free : &heap_large_free_from, p = *from;
    for (int pass = 0; pass < 2; ++pass, p = 0) {
        for (uint32_t run = 0; p < heap_page_count; ++p) {
            run = heap_pages[p].kind == P_FREE ? run + 1 : 0;
            if (run == n) { *from = p + 1; return p + 1 - n; }
        }
        if (n == 1) break;
    }
    return NO_PAGE;
}

Ref heap_cell(uint32_t bytes, bool data) {
    if (bytes > PAGE / 2) {
        uint32_t n = (bytes + PAGE - 1) / PAGE, p = free_pages(n);
        if (p == NO_PAGE) return 0;
        for (uint32_t i = 0; i < n; ++i) heap_pages[p + i] = (PageInfo){.kind = i ? P_MORE : P_LARGE, .flags = data ? PF_DATA : 0, .link = i ? p : n};
        heap_pages_used += n;
        mem_w32(bits_at(p), mem_r32(bits_at(p)) | 1);
        return page_at(p);
    }
    uint32_t k = size_of_units[(bytes + 7) / 8], cells = PAGE / cell_size[k];
    struct SizeGroup *g = &heap_groups[k][data];
    while (!g->room) {
        if (g->page && ++g->word * 32 < cells) {}
        else {
            if (g->partial) { g->page = g->partial; g->partial = heap_pages[g->page - 1].link; }
            else {
                uint32_t p = free_pages(1);
                if (p == NO_PAGE) return 0;
                heap_pages[p] = (PageInfo){.kind = P_SMALL, .size = (uint8_t)k, .flags = data ? PF_DATA : 0};
                ++heap_pages_used;
                g->page = p + 1;
            }
            g->word = 0;
        }
        g->room = ~mem_r32(bits_at(g->page - 1) + 4 * g->word);
        uint32_t left = cells - g->word * 32;
        if (left < 32) g->room &= (1u << left) - 1;
    }
    uint32_t b = (uint32_t)__builtin_ctz(g->room);
    g->room &= g->room - 1;
    Ref bits = bits_at(g->page - 1) + 4 * g->word;
    mem_w32(bits, mem_r32(bits) | 1u << b);
    return page_at(g->page - 1) + (g->word * 32 + b) * cell_size[k];
}

static bool class_is_data(Ref cls) {
    uint32_t flags = CLASS_GET(cls, FLAGS);
    if (flags & CF_ARRAY) return CLASS_GET(CLASS_GET(cls, ELEM), FLAGS) & CF_PRIMITIVE;
    return !(flags & CF_MIRROR) && !CLASS_GET(cls, REF_COUNT);
}
static bool full_with(uint32_t pages) {     // collects before it says so
    if (heap_unlimited) return false;
    uint32_t limit = heap_pages_max + (current && current->reserve ? 64 : 0);
    for (int soft = 0; soft < 2 && heap_pages_used + pages > limit; ++soft) gc_full(soft);
    return heap_pages_used + pages > limit;
}
// For new objects. A program that caught the error may hold on to its data and go on with short-lived objects:
// after the first refusal only further growth is refused.
static bool full_for_new(void) {
    static uint32_t refused_at;
    if (heap_pages_used <= heap_pages_max) { refused_at = 0; return false; }
    if (refused_at && heap_pages_used <= refused_at + 4) return false;     // without collecting everything again
    if (!full_with(0)) return false;
    if (refused_at && heap_pages_used <= refused_at + 4) return false;
    if (!refused_at) refused_at = heap_pages_used;
    return true;
}
static Ref allocate_old(Ref cls, uint32_t bytes) {
    uint32_t pages = bytes > PAGE / 2 ? (bytes + PAGE - 1) / PAGE : 1;
    if (full_with(pages)) return 0;
    Ref at;
    for (int soft = 0; !(at = heap_cell(bytes, class_is_data(cls))); ++soft) {      // free pages, but not in a row
        if (soft == 2) return 0;
        gc_full(soft);
    }
    if (pages == 1 && bytes <= PAGE / 2) mem_clear(at, bytes);
    mem_w32(at, cls);
    return at;
}
Ref heap_object_old(Ref cls, uint32_t bytes) { return allocate_old(cls, bytes ? bytes : CLASS_GET(cls, SIZE)); }

// ---- new objects ----

// A bump must fit in a single page. On failure even the gap at the end of
// the current page is left untouched. No VM call here can move an object.
static Ref nursery_bump(Ref cls, uint32_t bytes, uint32_t length) {
    Ref at = nursery_top;
    if ((at & (PAGE - 1)) + bytes > PAGE) at = (at + PAGE - 1) & ~(PAGE - 1u);
    if (at + bytes > nursery_end) return 0;
    nursery_top = at + bytes;
    uint32_t *host = mem_host(at, true);
    memset(host, 0, bytes);
    host[0] = cls;
    if (length) host[OBJ_LENGTH / 4] = length;
    return at;
}

Ref heap_try_new(Ref cls, uint32_t n, uint8_t type) {
    // The unsigned bound rejects negative lengths and makes the multiply
    // safe even for long[] and double[]. Large objects take the old path.
    if (config.gc_always || !cls || n > PAGE / 2) return 0;
    uint32_t bytes = type ? array_data(type) + n * type_size(type) : n;
    if (bytes < OBJ_FIELDS || bytes > PAGE / 2 || bytes > config.heap_max) return 0;
    return nursery_bump(cls, (bytes + 7) & ~7u, type ? n : 0);
}

static Ref allocate(Ref cls, uint32_t bytes) {
    bytes = (bytes + 7) & ~7u;
    if (config.gc_always) { static uint32_t turn; gc_minor(); if (++turn % 512 == 0) gc_full(false); if (full_for_new()) return 0; }
    if (bytes > PAGE / 2) return allocate_old(cls, bytes);
    Ref at = nursery_bump(cls, bytes, 0);
    if (at) return at;
    gc_minor();
    if (full_for_new()) return 0;
    at = nursery_bump(cls, bytes, 0);
    if (!at) vm_fatal("the area for new objects is too small");
    return at;
}
Ref heap_object(Ref cls) { return allocate(cls, CLASS_GET(cls, SIZE)); }
static uint64_t array_bytes(Ref cls, uint32_t length) { uint8_t t = (uint8_t)CLASS_GET(cls, TYPE); return array_data(t) + (uint64_t)length * type_size(t); }
Ref heap_array(Ref cls, uint32_t length) {
    uint64_t bytes = array_bytes(cls, length);
    if (bytes > config.heap_max) return 0;
    Ref a = allocate(cls, (uint32_t)bytes);
    if (a) mem_w32(a + OBJ_LENGTH, length);
    return a;
}
Ref heap_array_old(Ref cls, uint32_t length) {
    uint64_t bytes = array_bytes(cls, length);
    if (bytes > config.heap_max) return 0;
    Ref a = allocate_old(cls, (uint32_t)bytes);
    if (a) mem_w32(a + OBJ_LENGTH, length);
    return a;
}

uint32_t object_size(Ref o) {
    Ref c = object_class(o);
    uint32_t flags = CLASS_GET(c, FLAGS);
    if (flags & CF_ARRAY) return ((uint32_t)array_bytes(c, array_length(o)) + 7) & ~7u;
    if (flags & CF_MIRROR) { Ref of = mirror_class(o); if (of) return (CLASS_GET(of, STATIC_SIZE) + 7) & ~7u; }
    return (CLASS_GET(c, SIZE) + 7) & ~7u;
}
void heap_store(Ref object, uint32_t offset, Ref value) {
    mem_w32(object + offset, value);
    if (is_new(value) && !is_new(object)) heap_page_remember(object + offset);
}
uint32_t object_hash(Ref o) {               // 17 bits of the flags word, above the lock
    static uint32_t seed = 1;
    if (!o) return 0;
    uint32_t w = mem_r32(o + OBJ_FLAGS);
    while (!(w >> 15)) { seed = seed * 1664525u + 1013904223u; w |= seed & 0xffff8000u; mem_w32(o + OBJ_FLAGS, w); }
    return w >> 15;
}
bool is_instance(Ref o, Ref cls) { return o && class_is_sub(object_class(o), cls); }

// ---- strings ----

static void string_fields(void) {
    if (string_value) return;
    string_value = field_offset(known[K_STRING], "value", "[C");
    string_hash = field_offset(known[K_STRING], "hash", "I");
}
static uint32_t decode(Ref *p, Ref end) {
    uint32_t a = mem_r8((*p)++);
    if (a < 0x80 || *p >= end) return a;
    uint32_t b = mem_r8((*p)++) & 63;
    if ((a & 0xe0) == 0xc0 || *p >= end) return (a & 31) << 6 | b;
    return (a & 15) << 12 | b << 6 | (mem_r8((*p)++) & 63);
}
static Ref build(Ref utf8, uint32_t bytes, bool old) {
    string_fields();
    Ref end = utf8 + bytes, chars = class_array_of(primitive_class['C']);
    uint32_t n = 0;
    for (Ref p = utf8; p < end; ++n) decode(&p, end);
    Ref a = old ? heap_array_old(chars, n) : heap_array(chars, n);
    if (!a) return 0;
    uint32_t i = 0;
    for (Ref p = utf8; p < end; ++i) { uint16_t c = (uint16_t)decode(&p, end); mem_w16(a + 12 + 2 * i, c); }
    held = a;
    Ref s = old ? heap_object_old(known[K_STRING], 0) : heap_object(known[K_STRING]);
    if (s) heap_store(s, string_value, held);
    held = 0;
    return s;
}
Ref string_from_sym(Ref s) { return build(sym_bytes(s), sym_length(s), false); }
Ref string_new(const char *utf8) {
    uint32_t n = (uint32_t)strlen(utf8);
    Ref t = native_alloc(n + 1);
    mem_write(t, utf8, n);
    Ref s = build(t, n, false);
    native_free(t);
    return s;
}
static Ref chars_of(Ref s) { string_fields(); return mem_r32(s + string_value); }
uint32_t string_length(Ref s) { Ref a = chars_of(s); return a ? array_length(a) : 0; }
uint16_t string_char(Ref s, uint32_t i) { return mem_r16(chars_of(s) + 12 + 2 * i); }

enum { INTERNS = 2048 };
static Ref interned[INTERNS];               // {next, hash, string}
static uint32_t content_hash(Ref s) { uint32_t h = 0, n = string_length(s); Ref a = chars_of(s) + 12; for (uint32_t i = 0; i < n; ++i) h = 31 * h + mem_r16(a + 2 * i); return h; }
static bool equal(Ref s, Ref t) {
    uint32_t n = string_length(s);
    if (n != string_length(t)) return false;
    Ref a = chars_of(s) + 12, b = chars_of(t) + 12;
    for (uint32_t i = 0; i < n; ++i) if (mem_r16(a + 2 * i) != mem_r16(b + 2 * i)) return false;
    return true;
}
static Ref interned_like(Ref s, uint32_t h) { for (Ref e = interned[h % INTERNS]; e; e = mem_r32(e)) if (mem_r32(e + 4) == h && equal(mem_r32(e + 8), s)) return mem_r32(e + 8); return 0; }
static void intern_add(Ref s, uint32_t h) { Ref e = class_alloc(12); mem_w32(e, interned[h % INTERNS]); mem_w32(e + 4, h); mem_w32(e + 8, s); interned[h % INTERNS] = e; }
Ref string_intern(Ref s) {
    uint32_t h = content_hash(s);
    Ref found = interned_like(s, h);
    if (found) return found;
    if (is_new(s)) { held = s; gc_minor(); s = held; held = 0; }    // now it stays where it is
    intern_add(s, h);
    return s;
}
Ref string_constant(Ref symbol) {
    bool before = heap_unlimited;           // a program's constants belong to its classes
    heap_unlimited = true;
    Ref s = build(sym_bytes(symbol), sym_length(symbol), true);
    heap_unlimited = before;
    if (!s) return 0;
    uint32_t h = content_hash(s);
    Ref found = interned_like(s, h);
    if (found) return found;
    intern_add(s, h);
    return s;
}
Ref intern_table_each(uint32_t *place) {    // place: the entry, or a bucket number
    Ref e = *place >= CLASS_AT ? mem_r32(*place) : 0;
    static uint32_t bucket;
    if (*place == 0) bucket = 0;
    while (!e && bucket < INTERNS) e = interned[bucket++];
    if (!e) return 0;
    *place = e;
    return mem_r32(e + 8);
}

static uint32_t encode(uint16_t c, char *to) {
    if (c && c < 0x80) { to[0] = (char)c; return 1; }
    if (c < 0x800) { to[0] = (char)(0xc0 | c >> 6); to[1] = (char)(0x80 | (c & 63)); return 2; }
    to[0] = (char)(0xe0 | c >> 12); to[1] = (char)(0x80 | (c >> 6 & 63)); to[2] = (char)(0x80 | (c & 63));
    return 3;
}
uint32_t string_utf8(Ref s, char *to, uint32_t size) {
    uint32_t at = 0;
    for (uint32_t i = 0, n = s ? string_length(s) : 0; i < n; ++i) {
        char c[3];
        uint32_t k = encode(string_char(s, i), c);
        if (at + k >= size) break;
        memcpy(to + at, c, k);
        at += k;
    }
    to[at] = 0;
    return at;
}
Ref string_symbol(Ref s) {
    uint32_t n = string_length(s), at = 0;
    Ref t = native_alloc(3 * n + 1);
    for (uint32_t i = 0; i < n; ++i) { char c[3]; uint32_t k = encode(string_char(s, i), c); mem_write(t + at, c, k); at += k; }
    Ref r = sym_from(t, at);
    native_free(t);
    return r;
}
