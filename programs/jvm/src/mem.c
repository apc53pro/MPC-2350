#include "mem.h"
#include "plat.h"
#include "store.h"
#include <stdio.h>

// A page table entry: 0 for a page never written, or a frame, a place in the swap file or a squeezed copy.
enum { IN_FRAME = 1, IN_FILE = 2, IN_STORE = 3 };
#define ENTRY(kind, n) ((n) << 2 | (kind))
#define KIND(e) ((e) & 3)
#define NUMBER(e) ((e) >> 2)
enum { TABLE_BITS = 8, TABLE_BYTES = 4 << TABLE_BITS };              // a table is for 1 MB: some programs reserve much more than they use
enum { BATCH = 8, SPARSE = 16384, FREE = 0xffffffffu, NO_SLOT = 0xffffffffu };
_Static_assert(BATCH * PAGE >= SWAP_START, "the empty batch must hold the swap marker");

// A page in a frame may also have a copy in the file (slot) and a squeezed one (stored). dirty: they are out of date, and given back.
typedef struct { uint32_t page, slot; uint16_t locks, stored; bool dirty, used, pinned; } Frame;

VM_FAST TlbEntry tlb_read[TLB_SIZE];
VM_FAST TlbEntry tlb_write[TLB_SIZE];
static uint8_t zeros[PAGE] __attribute__((aligned(8)));
static uint32_t *top[1 << (32 - PAGE_BITS - TABLE_BITS)];
static Frame *frames;
// Frames below fast_count are in the fastest memory: for pinned pages and thread stacks only.
static uint8_t *ram, *fast_ram;
static uint32_t frame_count, fast_count, clock_hand, fast_hand, first_free; // first_free: ordinary frames below it are in use
static MemStats stats;

static PlatFile file;
static bool file_open;
static const char *file_path;
static uint8_t *file_used;                  // a bit for each place in the file
static uint32_t file_groups, file_groups_max, groups_seen, slots_used;
static uint8_t *batch;                      // changed pages on their way to the file
static uint32_t batch_slot[BATCH], batch_plan[BATCH], batch_count, batch_planned;

static inline uint8_t *frame_host(uint32_t f) { return f < fast_count ? fast_ram + f * PAGE : ram + (size_t)(f - fast_count) * PAGE; }
static uint32_t *entry_of(uint32_t page) {
    uint32_t **t = &top[page >> TABLE_BITS];
    if (!*t) { *t = plat_ram(TABLE_BYTES); stats.table_bytes += TABLE_BYTES; }
    return &(*t)[page % (1 << TABLE_BITS)];
}
static uint32_t entry_get(uint32_t page) { uint32_t *t = top[page >> TABLE_BITS]; return t ? t[page % (1 << TABLE_BITS)] : 0; }
static void tlb_forget(uint32_t page) {
    if (tlb_read[page % TLB_SIZE].page == page) tlb_read[page % TLB_SIZE].page = FREE;
    if (tlb_write[page % TLB_SIZE].page == page) tlb_write[page % TLB_SIZE].page = FREE;
}

// All ones: no page has that number, not even the first.
static void tlb_clear(void) { memset(tlb_read, 0xff, sizeof tlb_read); memset(tlb_write, 0xff, sizeof tlb_write); }

void mem_start(const VmConfig *c) {
    if (c->frames < 16) vm_fatal("at least 16 pages of RAM are needed, not %u", c->frames);
    if (c->nursery_pages + 12 > c->frames) vm_fatal("%u pages for new objects leave too few of %u", c->nursery_pages, c->frames);
    if (c->fast_frames + 12 > c->frames) vm_fatal("%u on-chip pages leave too few of %u", c->fast_frames, c->frames);
    config = *c;
    tlb_clear();
    frame_count = c->frames;
    fast_ram = c->fast_frames ? plat_fast_ram(c->fast_frames * PAGE) : NULL;
    first_free = clock_hand = fast_count = fast_ram ? c->fast_frames : 0;
    ram = plat_ram((frame_count - fast_count) * PAGE);
    frames = plat_ram(frame_count * (uint32_t)sizeof *frames);
    for (uint32_t i = 0; i < frame_count; ++i) frames[i].page = FREE;
    // Objects, and as much again for class data, stacks and tables.
    file_groups_max = (c->heap_max / PAGE * 2 + 65536) / BATCH;
    file_used = plat_ram(file_groups_max);
    batch = plat_ram(BATCH * PAGE);
    file_path = c->swap_path;
    store_start(c->store_kb);
}

// ---- the swap file ----

static void swap_failed(const char *what) { vm_fatal("the swap file %s cannot be %s: %s", file_path, what, plat_error()); }

static void batch_flush(void) {
    for (uint32_t i = 0, n; i < batch_count; i += n) {
        for (n = 1; i + n < batch_count && batch_slot[i + n] == batch_slot[i] + n; ++n) {}
        uint64_t start = plat_nanos();
        if (!plat_write(&file, SWAP_START + (uint64_t)batch_slot[i] * PAGE, batch + i * PAGE, n * PAGE)) swap_failed("written");
        stats.write_nanos += plat_nanos() - start;
        stats.writes += n;
        ++stats.write_calls;
    }
    batch_count = batch_planned = 0;
}

static void slot_free(uint32_t slot) {
    file_used[slot / BATCH] &= (uint8_t)~(1u << slot % BATCH);
    --slots_used;
}

// Chooses the next eight places: together if possible, for a call costs more than its bytes; so up to 64 MB of the file may be gaps.
static void batch_plan_places(void) {
    for (uint32_t i = 0; i < file_groups; ++i) {
        uint32_t g = groups_seen = groups_seen + 1 < file_groups ? groups_seen + 1 : 0;
        if (!file_used[g]) { for (uint32_t k = 0; k < BATCH; ++k) batch_plan[k] = g * BATCH + k; goto found; }
    }
    if (file_groups * BATCH > 4 * slots_used + SPARSE || file_groups == file_groups_max) {
        uint32_t n = 0;
        for (uint32_t s = 0; s < file_groups * BATCH && n < BATCH; ++s) if (!(file_used[s / BATCH] >> s % BATCH & 1)) batch_plan[n++] = s;
        if (n < BATCH) vm_fatal("the swap file is full (%u MB)", file_groups * BATCH / 256);
    } else {
        for (uint32_t k = 0; k < BATCH; ++k) batch_plan[k] = file_groups * BATCH + k;
        ++file_groups;
    }
found:
    for (uint32_t k = 0; k < BATCH; ++k) file_used[batch_plan[k] / BATCH] |= (uint8_t)(1u << batch_plan[k] % BATCH);
    slots_used += BATCH;
    batch_planned = BATCH;
}

static uint32_t swap_out(const uint8_t *from, Stored squeezed) {     // one of them
    // The board uses the empty batch to write its card identity marker.
    // Do this before staging the very first page, never over a live batch.
    if (!file_open) {
        if (!plat_open_swap(&file, file_path, (uint32_t *)batch)) swap_failed("made");
        file_open = true;
    }
    if (!batch_planned) batch_plan_places();
    uint32_t slot = batch_slot[batch_count] = batch_plan[batch_count];
    if (from) memcpy(batch + batch_count * PAGE, from, PAGE); else store_get(squeezed, batch + batch_count * PAGE);
    if (++batch_count == BATCH) batch_flush();
    return slot;
}

static void swap_in(uint32_t slot, uint8_t *to) {
    for (uint32_t i = 0; i < batch_count; ++i) if (batch_slot[i] == slot) { memcpy(to, batch + i * PAGE, PAGE); return; }
    uint64_t start = plat_nanos();
    if (!plat_read(&file, SWAP_START + (uint64_t)slot * PAGE, to, PAGE)) swap_failed("read");
    stats.read_nanos += plat_nanos() - start;
    ++stats.reads;
}

// ---- pages ----

void mem_unstore(uint32_t page, Stored s) {
    uint32_t *e = entry_of(page);
    if (KIND(*e) == IN_FRAME) {
        Frame *r = &frames[NUMBER(*e)];
        r->stored = 0;
        if (r->slot == NO_SLOT) r->dirty = true;
    } else {
        uint32_t slot = *store_slot(s);
        *e = ENTRY(IN_FILE, slot != NO_SLOT ? slot : swap_out(NULL, s));
    }
    store_free(s);
}
static uint64_t look(void) { return config.stats ? plat_nanos() : 0; }
static Stored squeeze(uint32_t page, const uint8_t *host) {
    uint64_t start = look();
    Stored s = store_put(page, host);
    stats.store_nanos += look() - start;
    if (s) ++stats.stored;
    return s;
}
static uint32_t put_away(Frame *r, const uint8_t *host) {       // the page's new entry
    if (r->stored) { store_again(r->stored); }
    else if (store_there() && (r->dirty || r->slot != NO_SLOT)) r->stored = (uint16_t)squeeze(r->page, host);
    if (r->stored) { *store_slot(r->stored) = r->slot; return ENTRY(IN_STORE, r->stored); }
    return r->dirty ? ENTRY(IN_FILE, swap_out(host, 0)) : r->slot != NO_SLOT ? ENTRY(IN_FILE, r->slot) : 0;
}
static uint32_t frame_get(void) {
    while (first_free < frame_count && frames[first_free].page != FREE) ++first_free;
    if (first_free < frame_count) return first_free++;
    for (uint32_t tries = 0; tries < 2 * frame_count + 1; ++tries) {
        uint32_t f = clock_hand;
        clock_hand = clock_hand + 1 < frame_count ? clock_hand + 1 : fast_count;
        Frame *r = &frames[f];
        if (r->locks || r->pinned) continue;
        tlb_forget(r->page);                // the next use passes through mem_miss and sets `used` again
        if (r->used) { r->used = false; continue; }
        *entry_of(r->page) = put_away(r, frame_host(f));
        r->page = FREE;
        --stats.resident;
        return f;
    }
    vm_fatal("every page is locked");
}

// A fast frame, whose page moves to an ordinary one if it must; FREE if all are locked or pinned.
static uint32_t fast_frame_get(void) {
    for (uint32_t f = 0; f < fast_count; ++f) if (frames[f].page == FREE) return f;
    for (uint32_t tries = 0; tries < 2 * fast_count; ++tries) {
        uint32_t f = fast_hand;
        fast_hand = fast_hand + 1 < fast_count ? fast_hand + 1 : 0;
        Frame *r = &frames[f];
        if (r->locks || r->pinned) continue;
        tlb_forget(r->page);
        if (r->used) { r->used = false; continue; }
        uint32_t to = frame_get();
        frames[to] = *r;
        memcpy(frame_host(to), frame_host(f), PAGE);
        *entry_of(r->page) = ENTRY(IN_FRAME, to);
        r->page = FREE;
        ++stats.demoted;
        return f;
    }
    return FREE;
}

static uint32_t page_load(uint32_t page, bool pin) {
    uint32_t *e = entry_of(page);
    if (KIND(*e) == IN_FRAME) return NUMBER(*e);
    bool stack = page >= STACK_AT >> PAGE_BITS && page < NATIVE_AT >> PAGE_BITS;
    uint32_t f = pin || stack ? fast_frame_get() : FREE;
    if (f == FREE) f = frame_get();
    Frame *r = &frames[f];
    *r = (Frame){.page = page, .slot = NO_SLOT};
    if (KIND(*e) == IN_FILE) { r->slot = NUMBER(*e); swap_in(r->slot, frame_host(f)); }
    else if (KIND(*e) == IN_STORE) {
        uint64_t start = look();
        r->stored = (uint16_t)NUMBER(*e);
        r->slot = *store_slot(r->stored);
        store_get(r->stored, frame_host(f));
        ++stats.unstored;
        stats.unstore_nanos += look() - start;
    }
    else memset(frame_host(f), 0, PAGE);
    *e = ENTRY(IN_FRAME, f);
    ++stats.resident;
    if (tlb_read[page % TLB_SIZE].page == page) tlb_read[page % TLB_SIZE].page = FREE; // it may show the shared zeros
    return f;
}

static void page_changed(Frame *r) {
    if (r->dirty) return;
    r->dirty = true;
    if (r->slot != NO_SLOT) { slot_free(r->slot); r->slot = NO_SLOT; }
    if (r->stored) { store_free(r->stored); r->stored = 0; }
}

VM_HOT void *mem_miss(Ref at, bool write) {
    if (at < NULL_END) return NULL;
    ++stats.misses;
    uint32_t page = at >> PAGE_BITS;
    if (!write && !entry_get(page)) {
        tlb_read[page % TLB_SIZE] = (TlbEntry){page, zeros};
        return zeros + (at & (PAGE - 1));
    }
    uint32_t f = page_load(page, false);
    frames[f].used = true;
    if (write) { page_changed(&frames[f]); tlb_write[page % TLB_SIZE] = (TlbEntry){page, frame_host(f)}; }
    tlb_read[page % TLB_SIZE] = (TlbEntry){page, frame_host(f)};
    return frame_host(f) + (at & (PAGE - 1));
}

VM_HOT void *mem_lock(Ref at, bool write) {
    if (at < NULL_END) return NULL;
    uint32_t f = page_load(at >> PAGE_BITS, false);
    if (write) page_changed(&frames[f]);
    if (!++frames[f].locks) vm_fatal("a page is locked too often");
    return frame_host(f) + (at & (PAGE - 1));
}

VM_HOT void mem_unlock(Ref at) {
    uint32_t e = entry_get(at >> PAGE_BITS);
    if (KIND(e) != IN_FRAME || !frames[NUMBER(e)].locks) vm_fatal("page %x is not locked", at);
    frames[NUMBER(e)].used = true;
    --frames[NUMBER(e)].locks;
}

bool mem_resident(Ref at) { uint32_t kind = KIND(entry_get(at >> PAGE_BITS)); return kind == IN_FRAME || kind == IN_STORE; }

void mem_drop(Ref at, uint32_t pages) {
    for (uint32_t page = at >> PAGE_BITS; pages--; ++page) {
        uint32_t e = entry_get(page);
        if (KIND(e) == IN_FILE) slot_free(NUMBER(e));
        if (KIND(e) == IN_STORE) { if (*store_slot(NUMBER(e)) != NO_SLOT) slot_free(*store_slot(NUMBER(e))); store_free(NUMBER(e)); }
        if (KIND(e) == IN_FRAME) {
            Frame *r = &frames[NUMBER(e)];
            if (r->locks) vm_fatal("page %x is dropped while locked", page << PAGE_BITS);
            if (r->slot != NO_SLOT) slot_free(r->slot);
            if (r->stored) store_free(r->stored);
            r->page = FREE;
            if (NUMBER(e) >= fast_count && NUMBER(e) < first_free) first_free = NUMBER(e);
            --stats.resident;
        }
        tlb_forget(page);
        if (e) *entry_of(page) = 0;
    }
}

void mem_pin_fast(Ref at, uint32_t pages) {
    while (pages--) { uint32_t f = page_load(at >> PAGE_BITS, true); page_changed(&frames[f]); frames[f].pinned = true; at += PAGE; }
}

static void shake(uint32_t from, uint32_t to) {     // within one kind of frame
    static uint8_t spare[PAGE] __attribute__((aligned(8)));
    uint32_t hole = FREE, first = FREE;
    Frame saved = {0};
    for (uint32_t f = from; f < to; ++f) {
        if (frames[f].page == FREE || frames[f].locks) continue;
        if (first == FREE) { first = f; saved = frames[f]; memcpy(spare, frame_host(f), PAGE); }
        else { frames[hole] = frames[f]; memcpy(frame_host(hole), frame_host(f), PAGE); *entry_of(frames[f].page) = ENTRY(IN_FRAME, hole); }
        hole = f;
    }
    if (first != FREE) { frames[hole] = saved; memcpy(frame_host(hole), spare, PAGE); *entry_of(saved.page) = ENTRY(IN_FRAME, hole); }
}
void mem_shake(void) { shake(0, fast_count); shake(fast_count, frame_count); tlb_clear(); }

void mem_swap_text(char *to, uint32_t size) { if (file_open) plat_swap_text(&file, to, size); else snprintf(to, size, "none"); }
MemStats mem_stats(void) {
    MemStats s = stats;
    for (uint32_t f = 0; f < fast_count; ++f) s.fast += frames[f].page != FREE;
    return s;
}

// ---- blocks ----

static inline uint32_t rest(Ref at) { return PAGE - (at & (PAGE - 1)); }
static inline uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }

void mem_read(Ref from, void *to, uint32_t bytes) {
    for (uint8_t *p = to; bytes;) { uint32_t n = least(bytes, rest(from)); memcpy(p, mem_host(from, false), n); p += n; from += n; bytes -= n; }
}
void mem_write(Ref to, const void *from, uint32_t bytes) {
    for (const uint8_t *p = from; bytes;) { uint32_t n = least(bytes, rest(to)); memcpy(mem_host(to, true), p, n); p += n; to += n; bytes -= n; }
}
void mem_clear(Ref at, uint32_t bytes) {
    while (bytes) {
        uint32_t n = least(bytes, rest(at));
        uint32_t e = entry_get(at >> PAGE_BITS);    // pages never written are zero
        if (n == PAGE && KIND(e) != IN_FRAME) mem_drop(at, 1);
        else if (e) memset(mem_host(at, true), 0, n);
        at += n; bytes -= n;
    }
}
void mem_copy(Ref to, Ref from, uint32_t bytes) {
    if (to == from || !bytes) return;
    bool up = to < from || to >= from + bytes;
    if (!up) { to += bytes; from += bytes; }
    while (bytes) {
        uint32_t n = up ? least(rest(to), rest(from)) : least((to - 1) % PAGE + 1, (from - 1) % PAGE + 1);
        n = least(n, bytes);
        if (!up) { to -= n; from -= n; }
        void *source = mem_lock(from, false);
        memmove(mem_host(to, true), source, n);
        mem_unlock(from);
        if (up) { to += n; from += n; }
        bytes -= n;
    }
}

// ---- memory for C code: blocks of 2^n bytes, with their n in the 8 bytes before them ----

static Ref native_free_list[29], native_top = NATIVE_AT;

Ref native_alloc(uint32_t bytes) {
    if (bytes > 256u << 20) return 0;
    uint32_t n = 4;
    while ((1u << n) < bytes + 8) ++n;
    Ref block = native_free_list[n];
    if (block) native_free_list[n] = mem_r32(block + 4);
    else if (n >= PAGE_BITS) {
        block = (native_top + PAGE - 1) & ~(PAGE - 1u);
        if (BITS_AT - block < 1u << n) return 0;
        native_top = block + (1u << n);
    } else {                                // cut a page into blocks of this size
        native_top = (native_top + PAGE - 1) & ~(PAGE - 1u);
        if (BITS_AT - native_top < PAGE) return 0;
        for (uint32_t at = PAGE; at -= 1u << n;) { mem_w32(native_top + at + 4, native_free_list[n]); native_free_list[n] = native_top + at; }
        block = native_top;
        native_top += PAGE;
    }
    mem_w32(block, n);
    return block + 8;
}

void native_free(Ref at) {
    if (!at) return;
    Ref block = at - 8;
    uint32_t n = mem_r32(block);
    if (n < 4 || n > 28) vm_fatal("native_free of %x, which is not a block", at);
    if (n >= PAGE_BITS) mem_drop(block, 1u << (n - PAGE_BITS));
    mem_w32(block, 0);
    mem_w32(block + 4, native_free_list[n]);
    native_free_list[n] = block;
}
