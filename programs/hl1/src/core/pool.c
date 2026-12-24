#include "pool.h"
#include <string.h>

// Each block starts with its own size and that of the block before it, so
// that a freed block can be joined with free neighbors on both sides.
typedef struct { uint32_t size, before; } Block;        // bit 0 of size: in use

static Heap game;

#define at(offset) ((Block *)(h->base + (offset)))

void heap_init(Heap *h, void *block, uint32_t bytes) {
    *h = (Heap){block, bytes & ~7u, 0, 0};
    *at(0) = (Block){h->total, 0};
}

void *heap_alloc(Heap *h, uint32_t bytes) {
    uint32_t total = h->total, from = h->from;
    if (bytes > total) return NULL;
    uint32_t need = ((bytes + 7) & ~7u) + sizeof(Block);
    for (int pass = 0; pass < 2; ++pass) {              // from the last place to the end, then from the start
        uint32_t end = pass ? from : total;
        for (uint32_t i = pass ? 0 : from, size; i < end; i += size & ~1u) {
            Block *b = at(i);
            size = b->size;
            if (size & 1 || size < need) continue;
            if (size - need >= 2 * sizeof(Block)) {     // the rest stays free
                b->size = need;
                *at(i + need) = (Block){size - need, need};
                if (i + size < total) at(i + size)->before = size - need;
            }
            size = b->size;
            b->size |= 1;
            h->used += size;
            h->from = i + size < total ? i + size : 0;
            memset(b + 1, 0, size - sizeof(Block));
            return b + 1;
        }
    }
    return NULL;
}

void heap_free(Heap *h, void *p) {
    uint8_t *base = h->base;
    uint32_t total = h->total;
    if ((uint8_t *)p < base + sizeof(Block) || (uint8_t *)p >= base + total) return;
    uint32_t i = (uint32_t)((uint8_t *)p - base) - sizeof(Block), size = at(i)->size & ~1u;
    if (!(at(i)->size & 1)) return;
    h->used -= size;
    uint32_t next = i + size;
    if (next < total && !(at(next)->size & 1)) size += at(next)->size;
    if (i && !(at(i - at(i)->before)->size & 1)) { i -= at(i)->before; size += at(i)->size; }
    at(i)->size = size;
    if (i + size < total) at(i + size)->before = size;
    h->from = i;
}

void pool_init(void *block, uint32_t bytes) { heap_init(&game, block, bytes); }
void *pool_alloc(uint32_t bytes) { return heap_alloc(&game, bytes); }
void pool_free(void *p) { heap_free(&game, p); }
uint32_t pool_used(void) { return game.used; }

uint32_t pool_largest(void) {
    const Heap *h = &game;
    uint32_t best = 0, total = h->total;
    for (uint32_t i = 0; i < total; i += at(i)->size & ~1u) if (!(at(i)->size & 1) && at(i)->size > best) best = at(i)->size;
    return best ? best - (uint32_t)sizeof(Block) : 0;
}
