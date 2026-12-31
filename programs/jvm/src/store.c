#include "store.h"
#include "plat.h"
#include "squeeze.h"

// A squeezed page is a chain of units, so no room is lost between them.
enum { UNIT = 128, MOST_UNITS = 27, WORTH = 1024 };
typedef struct {                            // the first unit of a page
    uint16_t next, bytes, before, after;    // before, after: in the list of pages with as many units
    uint32_t page, slot, worth;
    uint8_t data[UNIT - 20];
} First;
typedef struct { uint16_t next; uint8_t data[UNIT - 2]; } Unit;
enum { FIRST_BYTES = UNIT - 20, UNIT_BYTES = UNIT - 2, MOST_BYTES = FIRST_BYTES + (MOST_UNITS - 1) * UNIT_BYTES };

VM_FAST uint8_t store_bytes[MOST_BYTES + 2];
static Unit *units;
static uint32_t free_first, free_count, never_used, unit_count;
static uint16_t oldest[MOST_UNITS + 1], newest[MOST_UNITS + 1];
static uint32_t level;                      // what the page that went last was worth

static First *first(Stored s) { return (First *)&units[s]; }
static uint32_t units_for(uint32_t bytes) { return bytes <= FIRST_BYTES ? 1 : 1 + (bytes - FIRST_BYTES + UNIT_BYTES - 1) / UNIT_BYTES; }

void store_start(uint32_t kb) {
    if (kb * 1024 / UNIT <= MOST_UNITS) return;
    unit_count = kb * 1024 / UNIT < 65535 ? kb * 1024 / UNIT : 65535;
    units = plat_ram(unit_count * UNIT);
    free_count = unit_count - 1;            // 0 means none
    never_used = 1;
}
bool store_there(void) { return units; }

static void join(Stored s) {                // small pages stay longer: as many of them fit as reads from the card are saved
    First *f = first(s);
    uint32_t n = units_for(f->bytes);
    f->worth = level + WORTH / n;
    f->after = 0;
    f->before = newest[n];
    if (newest[n]) first(newest[n])->after = (uint16_t)s; else oldest[n] = (uint16_t)s;
    newest[n] = (uint16_t)s;
}
static void leave(Stored s) {
    First *f = first(s);
    uint32_t n = units_for(f->bytes);
    if (f->before) first(f->before)->after = f->after; else oldest[n] = f->after;
    if (f->after) first(f->after)->before = f->before; else newest[n] = f->before;
}
static void make_room(void) {
    while (free_count < MOST_UNITS) {
        Stored least = 0;
        for (uint32_t n = 1; n <= MOST_UNITS; ++n) if (oldest[n] && (!least || first(oldest[n])->worth - level < first(least)->worth - level)) least = oldest[n];
        level = first(least)->worth;
        mem_unstore(first(least)->page, least);
    }
}
static uint32_t unit_get(void) {
    --free_count;
    uint32_t u = free_first;
    if (!u) return never_used++;
    free_first = units[u].next;
    return u;
}

Stored store_put(uint32_t page, const uint8_t *from) {
    // Evict before squeezing. Restoring another page uses the same buffers.
    make_room();
    uint32_t n = squeeze(from, store_bytes, MOST_BYTES);
    if (!n) return 0;
#ifndef __arm__
    if (config.shake) {                     // the stress test proves each page
        static uint8_t back[PAGE];
        unsqueeze(store_bytes, back);
        if (memcmp(from, back, PAGE)) {
            PlatFile f;
            if (plat_open(&f, "bad-page.bin", true)) plat_write(&f, 0, from, PAGE);
            vm_fatal("page %x was squeezed wrongly", page);
        }
    }
#endif
    Stored s = unit_get();
    First *f = first(s);
    f->bytes = (uint16_t)n; f->page = page;
    memcpy(f->data, store_bytes, FIRST_BYTES);
    uint16_t *link = &f->next;
    for (uint32_t at = FIRST_BYTES; at < n; at += UNIT_BYTES) {
        uint32_t u = unit_get();
        *link = (uint16_t)u;
        link = &units[u].next;
        memcpy(units[u].data, store_bytes + at, n - at < UNIT_BYTES ? n - at : UNIT_BYTES);
    }
    *link = 0;
    join(s);
    return s;
}
void store_get(Stored s, uint8_t *to) {
    First *f = first(s);
    memcpy(store_bytes, f->data, FIRST_BYTES);
    uint32_t u = f->next;
    for (uint32_t at = FIRST_BYTES; at < f->bytes; at += UNIT_BYTES, u = units[u].next) memcpy(store_bytes + at, units[u].data, f->bytes - at < UNIT_BYTES ? f->bytes - at : UNIT_BYTES);
    unsqueeze(store_bytes, to);
}
void store_again(Stored s) { leave(s); join(s); }
void store_free(Stored s) {
    leave(s);
    for (uint32_t u = s, next; u; u = next) { next = units[u].next; units[u].next = (uint16_t)free_first; free_first = u; ++free_count; }
}
uint32_t *store_slot(Stored s) { return &first(s)->slot; }
