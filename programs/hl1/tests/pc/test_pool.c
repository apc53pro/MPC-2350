#include "check.h"
#include "../../src/core/pool.h"
#include <stdint.h>
#include <string.h>

enum { BYTES = 384 << 10, SLOTS = 500 };
static uint64_t memory[BYTES / 8];
static struct { uint8_t *p; uint32_t size; uint8_t mark; } slot[SLOTS];

int main(void) {
    pool_init(memory, BYTES);
    uint32_t whole = pool_largest(), seed = 1, refused = 0;
    CHECK_EQ(whole, BYTES - 8);
    for (int i = 0; i < 400000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        int n = (int)((seed >> 8) % SLOTS);
        if (slot[n].p) {
            for (uint32_t k = 0; k < slot[n].size; ++k) CHECK(slot[n].p[k] == slot[n].mark);
            pool_free(slot[n].p);
            slot[n].p = NULL;
        } else {
            uint32_t size = (seed >> 17) % (i % 3 ? 900 : 9000);
            if (!(slot[n].p = pool_alloc(size))) { ++refused; CHECK(size > pool_largest()); continue; }
            CHECK(((uintptr_t)slot[n].p & 7) == 0);
            slot[n].size = size;
            for (uint32_t k = 0; k < size; ++k) CHECK(slot[n].p[k] == 0);
            memset(slot[n].p, slot[n].mark = (uint8_t)(1 + n % 250), size);
        }
    }
    CHECK(refused > 100);                       // it did fill up
    for (int n = 0; n < SLOTS; ++n) pool_free(slot[n].p);
    CHECK_EQ(pool_used(), 0);
    CHECK_EQ(pool_largest(), whole);            // every hole joined up again
    pool_free(NULL);
    pool_free(&seed);
    CHECK(!pool_alloc(BYTES));
    CHECK(pool_alloc(whole) != NULL);
    CHECK(!pool_alloc(1));
    return 0;
}
