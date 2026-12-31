// The collector. New objects are copied out of the nursery once; old objects never move.
// Old objects are marked page by page, with pages in RAM first, because each page may have to come from the card.
#include "native.h"
#include "handles.h"
#include "ops.h"

static Ref (*visit)(Ref);                   // returns the reference's new value
static bool full;
static GcStats stats;
bool gc_references_waiting;

enum { ROOTS = 32, REMEMBERED = 1024 };
static Ref *roots[ROOTS];
static uint32_t root_count;
static uint32_t remembered[REMEMBERED], remembered_count;   // beyond REMEMBERED only the page's flag tells
static uint32_t pending;                    // 1 + first page with objects still to scan
static uint32_t full_at;                    // pages in use that start a full collection
static uint32_t ref_referent, ref_next, ref_discovered;
static Ref soft_list, weak_list, final_list, phantom_list;
static bool clear_soft;

void gc_root(Ref *v) { if (root_count == ROOTS) vm_fatal("too many roots"); roots[root_count++] = v; }
GcStats gc_stats(void) { return stats; }

void heap_page_remember(Ref slot) {
    uint32_t p = page_of(slot);
    if (heap_pages[p].flags & PF_REMEMBERED) return;
    heap_pages[p].flags |= PF_REMEMBERED;
    if (remembered_count++ < REMEMBERED) remembered[remembered_count - 1] = p;
}

static void set_gray(uint32_t p, uint32_t cell) {
    Ref g = bits_at(p) + 32 + cell / 32 * 4;
    mem_w32(g, mem_r32(g) | 1u << cell % 32);
    if (heap_pages[p].flags & PF_PENDING) return;
    heap_pages[p].flags |= PF_PENDING;
    heap_pages[p].pending = pending;
    pending = p + 1;
}
static uint32_t cell_of(uint32_t p, Ref at) { return heap_pages[p].kind == P_SMALL ? (at & (PAGE - 1)) / cell_size[heap_pages[p].size] : 0; }

static Ref evacuate(Ref o) {
    if (!is_new(o)) return o;
    uint32_t w = mem_r32(o);
    if (w & 1) return w & ~1u;
    uint32_t bytes = object_size(o), flags = CLASS_GET(w, FLAGS);
    bool data = flags & CF_ARRAY ? CLASS_GET(CLASS_GET(w, ELEM), FLAGS) & CF_PRIMITIVE : !CLASS_GET(w, REF_COUNT);
    Ref to = heap_cell(bytes, data);
    if (!to) vm_fatal("no address space is left for the heap");
    mem_copy(to, o, bytes);
    mem_w32(o, to | 1);
    if (!data) { uint32_t p = page_of(to); set_gray(p, cell_of(p, to)); }
    return to;
}
static bool is_marked(Ref o) { uint32_t p = page_of(o), c = cell_of(p, o); return mem_r32(bits_at(p) + c / 32 * 4) >> c % 32 & 1; }
static Ref mark(Ref o) {
    if (!o) return 0;
    uint32_t p = page_of(o), c = cell_of(p, o);
    Ref b = bits_at(p) + c / 32 * 4;
    uint32_t w = mem_r32(b);
    if (w >> c % 32 & 1) return o;
    mem_w32(b, w | 1u << c % 32);
    if (!(heap_pages[p].flags & PF_DATA)) set_gray(p, c);
    return o;
}

static inline void slot(Ref at) {
    Ref o = mem_r32(at);
    if (!o) return;
    Ref n = visit(o);
    if (n != o) mem_w32(at, n);
}
static void slots(Ref from, Ref end) { for (; from < end; from += 4) slot(from); }
static void offsets(Ref o, Ref list, uint32_t n) { while (n--) { slot(o + mem_r32(list)); list += 4; } }

static void scan(Ref o) {
    Ref c = object_class(o);
    uint32_t flags = CLASS_GET(c, FLAGS);
    if (flags & CF_ARRAY) { slots(o + 12, o + 12 + 4 * array_length(o)); return; }
    if (full && flags & CF_REFERENCE && mem_r32(o + ref_referent) && !mem_r32(o + ref_next)) {
        // Not enqueued yet: whether the referent lives is decided after marking.
        Ref r = mem_r32(o + ref_referent);
        if (!is_marked(r) && !(flags & CF_SOFT && !clear_soft)) {
            mem_w32(o + ref_referent, 0);
            offsets(o, CLASS_GET(c, REFS), CLASS_GET(c, REF_COUNT));
            mem_w32(o + ref_referent, r);
            Ref *list = flags & CF_SOFT ? &soft_list : flags & CF_WEAK ? &weak_list : flags & CF_FINAL ? &final_list : &phantom_list;
            mem_w32(o + ref_discovered, *list);
            *list = o;
            return;
        }
    }
    offsets(o, CLASS_GET(c, REFS), CLASS_GET(c, REF_COUNT));
    if (flags & CF_MIRROR) { Ref of = mirror_class(o); if (of) offsets(o, CLASS_GET(of, STATIC_REFS), CLASS_GET(of, STATIC_REF_COUNT)); }
}

static void drain(void) {
    while (pending) {
        uint32_t p = pending - 1, before = 0xffffffff;
        if (!mem_resident(page_at(p))) {
            for (uint32_t q = p, tries = 0; heap_pages[q].pending && tries < 64; ++tries) {
                uint32_t next = heap_pages[q].pending - 1;
                if (mem_resident(page_at(next))) { before = q; p = next; break; }
                q = next;
            }
            if (before == 0xffffffff && full) ++stats.pages_read_marking;
        }
        if (before == 0xffffffff) pending = heap_pages[p].pending; else heap_pages[before].pending = heap_pages[p].pending;
        heap_pages[p].flags &= (uint8_t)~PF_PENDING;
        uint32_t size = heap_pages[p].kind == P_SMALL ? cell_size[heap_pages[p].size] : 0;
        for (bool any = true; any;) {
            any = false;
            for (uint32_t w = 0; w < 8; ++w) {
                Ref g = bits_at(p) + 32 + 4 * w;
                uint32_t bits = mem_r32(g);
                if (!bits) continue;
                any = true;
                mem_w32(g, 0);
                for (; bits; bits &= bits - 1) scan(page_at(p) + (w * 32 + (uint32_t)__builtin_ctz(bits)) * size);
            }
        }
    }
}

static void frame_roots(Ref f) {
    uint32_t head[FR_WORDS], bits[FRAME_BITS];
    mem_read(f, head, sizeof head);
    if (head[FR_SYNC]) slot(f + 4 * FR_SYNC);
    Ref m = head[FR_METHOD], at = f + 4 * FR_WORDS;
    if (head[FR_FLAGS] & FF_NATIVE) {
        if (!(METHOD_GET(m, ACCESS) & ACC_STATIC)) { slot(at); at += 4; }
        for (Ref p = sym_bytes(METHOD_GET(m, DESC)) + 1; mem_r8(p) != ')'; ++p) {
            uint8_t t = mem_r8(p);
            if (type_is_ref(t)) slot(at);
            at += 4 * type_words(t);
            while (mem_r8(p) == '[') ++p;
            if (mem_r8(p) == 'L') while (mem_r8(p) != ';') ++p;
        }
        slots(at, at + 4 * NATIVE_KEEP);
        if (head[FR_FLAGS] & FF_RESULT_REF) slot(at + 4 * NATIVE_KEEP);
        return;
    }
    refmap_at(m, head[FR_PC], bits);
    uint32_t n = METHOD_GET(m, LOCALS) + head[FR_SP];
    for (uint32_t i = 0; i < n; ++i) if (bits[i / 32] >> i % 32 & 1) slot(at + 4 * i);
}
static void all_roots(void) {
    for (uint32_t i = 0; i < root_count; ++i) *roots[i] = visit(*roots[i]);
    loader_each_root(visit);
    handles_each_root(visit);
    lock_each_root(visit);
    for (uint32_t i = 0; i < THREADS; ++i) {
        Thread *t = threads[i];
        if (!t || t->state == T_FREE) continue;
        t->exception = visit(t->exception); t->java = visit(t->java); t->lock = visit(t->lock);
        for (Ref f = t->frame; f; f = mem_r32(f + 4 * FR_PREV)) frame_roots(f);
    }
}

// ---- new objects ----

static void remembered_page(uint32_t p) {
    PageInfo *h = &heap_pages[p];
    if (!(h->flags & PF_REMEMBERED)) return;
    h->flags &= (uint8_t)~PF_REMEMBERED;
    if (h->kind == P_SMALL) {
        for (uint32_t w = 0; w < 8; ++w) for (uint32_t bits = mem_r32(bits_at(p) + 4 * w); bits; bits &= bits - 1) scan(page_at(p) + (w * 32 + (uint32_t)__builtin_ctz(bits)) * cell_size[h->size]);
        return;
    }
    uint32_t first = h->kind == P_LARGE ? p : h->link;
    Ref o = page_at(first);
    if (!(CLASS_GET(object_class(o), FLAGS) & CF_ARRAY)) { scan(o); return; }
    Ref from = p == first ? o + 12 : page_at(p), end = o + 12 + 4 * array_length(o);
    slots(from, end < page_at(p + 1) ? end : page_at(p + 1));
}
static void minor(void) {
    visit = evacuate;
    full = false;
    ++stats.minor;
    if (remembered_count > REMEMBERED) for (uint32_t p = 0; p < heap_page_count; ++p) remembered_page(p);
    else for (uint32_t i = 0; i < remembered_count; ++i) remembered_page(remembered[i]);
    remembered_count = 0;
    all_roots();
    drain();
    if (config.gc_always || config.shake) for (Ref at = nursery_at; at < nursery_top; at += PAGE) memset(mem_host(at, true), 0xdd, PAGE);     // a forgotten reference shows
    nursery_top = nursery_at;
}

// ---- all objects ----

static Ref ref_static(const char *name, const char *desc) { return class_mirror(known[K_REFERENCE]) + field_offset(known[K_REFERENCE], name, desc); }
static void enqueue(Ref r) {                // for Java's ReferenceHandler thread
    Ref head = ref_static("pending", "Ljava/lang/ref/Reference;");
    mem_w32(r + ref_next, r);               // no longer waiting for its referent: the next collection leaves it alone
    mem_w32(r + ref_discovered, mem_r32(head));
    mem_w32(head, r);
    gc_references_waiting = true;
}
static void cleared(Ref *list) {
    for (Ref r = *list, next; r; r = next) {
        next = mem_r32(r + ref_discovered);
        mem_w32(r + ref_discovered, 0);
        if (is_marked(mem_r32(r + ref_referent))) continue;
        mem_w32(r + ref_referent, 0);
        enqueue(r);
    }
    *list = 0;
}
static void kept(Ref *list) {   // the referent stays, for finalize() or until the program lets go of the reference
    Ref r = *list;
    *list = 0;
    for (Ref next; r; r = next) {
        next = mem_r32(r + ref_discovered);
        mem_w32(r + ref_discovered, 0);
        Ref o = mem_r32(r + ref_referent);
        if (is_marked(o)) continue;
        mark(o);
        enqueue(r);
    }
    drain();
}

static void sweep(void) {
    memset(heap_groups, 0, sizeof heap_groups);
    uint64_t live = 0;
    for (uint32_t p = 0; p < heap_page_count; ++p) {
        PageInfo *h = &heap_pages[p];
        if (h->kind == P_SMALL) {
            uint32_t n = 0, bits[8];
            mem_read(bits_at(p), bits, 32);
            for (uint32_t w = 0; w < 8; ++w) n += (uint32_t)__builtin_popcount(bits[w]);
            live += n * cell_size[h->size];
            if (!n) { heap_page_free(p); continue; }
            if (n == PAGE / cell_size[h->size]) continue;
            struct SizeGroup *g = &heap_groups[h->size][h->flags & PF_DATA];
            h->link = g->partial;
            g->partial = p + 1;
        } else if (h->kind == P_LARGE) {
            uint32_t n = h->link;
            if (mem_r32(bits_at(p)) & 1) { live += n * PAGE; p += n - 1; continue; }
            for (uint32_t i = 0; i < n; ++i) heap_page_free(p + i);
            p += n - 1;
        }
    }
    stats.live_bytes = (uint32_t)live;
}

static void collect_all(bool soft) {
    minor();
    visit = mark;
    full = true;
    clear_soft = soft;
    ++stats.full;
    if (!ref_referent) {
        ref_referent = field_offset(known[K_REFERENCE], "referent", "Ljava/lang/Object;");
        ref_next = field_offset(known[K_REFERENCE], "next", "Ljava/lang/ref/Reference;");
        ref_discovered = field_offset(known[K_REFERENCE], "discovered", "Ljava/lang/ref/Reference;");
    }
    mem_clear(BITS_AT, heap_page_count * BITS_BYTES);
    all_roots();
    for (Ref c = all_classes; c; c = CLASS_GET(c, ALL)) mark(CLASS_GET(c, MIRROR));
    uint32_t place = 0;
    for (Ref s; (s = intern_table_each(&place));) mark(s);
    drain();
    for (;;) {                              // following an object that is kept can find further references
        cleared(&soft_list);
        cleared(&weak_list);
        if (final_list) kept(&final_list);
        else if (phantom_list) kept(&phantom_list);
        else break;
    }
    sweep();
    full_at = heap_pages_used * 2 + 1024;
    if (full_at > heap_pages_max) full_at = heap_pages_max;
}
void gc_full(bool soft) { if (known[K_REFERENCE]) collect_all(soft); }
void gc_minor(void) {
    if (!known[K_REFERENCE]) return;
    minor();
    if (!full_at) full_at = heap_pages_max < 2048 ? heap_pages_max : 2048;
    if (heap_pages_used >= full_at) collect_all(false);
}
