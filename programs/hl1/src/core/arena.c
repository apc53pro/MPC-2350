#include "arena.h"
#include <stddef.h>

static uint64_t memory[ARENA_BYTES / 8];
static uint32_t used, limit = ARENA_BYTES;

void *arena_alloc(uint32_t bytes) {
    if (bytes > limit - used) return NULL;
    void *p = (uint8_t *)memory + used;
    bytes = (bytes + 7) & ~7u;
    used = bytes > limit - used ? limit : used + bytes;
    return p;
}

uint32_t arena_mark(void) { return used; }
uint32_t arena_room(void) { return limit - used; }
void arena_release(uint32_t mark) { if (mark < used) used = mark; }
void arena_limit(uint32_t bytes) { used = 0; limit = bytes < ARENA_BYTES ? bytes & ~7u : ARENA_BYTES; }
