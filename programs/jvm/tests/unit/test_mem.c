#include "check.h"
static uint32_t store;                  // KB
static void start_with(uint32_t frames, uint32_t fast) {
    VmConfig c = {.frames = frames, .fast_frames = fast, .nursery_pages = 2, .heap_max = 64u << 20, .swap_path = NULL, .store_kb = store};
    static char path[300];
    snprintf(path, sizeof path, "%s/swap-%s-%u.bin", getenv("VM_TEST_DIR"), "mem", (unsigned)plat_nanos());
    c.swap_path = path;
    mem_start(&c);
}
static void start(void) { start_with(16, 0); }
static Ref base = HEAP_AT;
static Ref page(uint32_t i) { return base + i * PAGE; }
static void fill(uint32_t from, uint32_t n) { for (uint32_t i = from; i < from + n; ++i) *(uint32_t *)mem_host(page(i), true) = i * 7 + 1; }
static void verify(uint32_t from, uint32_t n) { for (uint32_t i = from; i < from + n; ++i) CHECK(*(uint32_t *)mem_host(page(i), false) == i * 7 + 1); }

static void test_untouched_is_zero(void) { start(); CHECK(*(uint32_t *)mem_host(page(9), false) == 0); CHECK(mem_stats().writes == 0); CHECK(mem_stats().resident == 0); }
static void test_null(void) { start(); CHECK(!mem_host(0x10, false)); CHECK(!mem_host(NULL_END - 4, true)); }
static void test_swaps(void) { start(); fill(0, 200); verify(0, 200); CHECK(mem_stats().reads > 0); verify(0, 200); }
static void test_lazy_swap(void) {
    char text[64];
    start();
    fill(0, 16);
    mem_swap_text(text, sizeof text);
    CHECK(!strcmp(text, "none"));
    fill(16, 8);
    mem_swap_text(text, sizeof text);
    CHECK(strcmp(text, "none") && mem_stats().writes == 8);
    verify(0, 24);
}
static void test_clean_not_written(void) {
    start(); fill(0, 200); verify(0, 200);
    uint64_t before = mem_stats().writes;
    verify(0, 200); verify(0, 200);
    CHECK(mem_stats().writes == before);
}
static void test_batched(void) { start(); fill(0, 200); CHECK(mem_stats().writes >= 176); CHECK(mem_stats().writes == 8 * mem_stats().write_calls); }
static void test_lock(void) {
    start(); fill(0, 1);
    uint32_t *p = mem_lock(page(0), true);
    fill(1, 200);
    CHECK(*p == 1); *p = 99;
    CHECK(mem_host(page(0), false) == (void *)p);
    mem_unlock(page(0)); fill(1, 200);
    CHECK(*(uint32_t *)mem_host(page(0), false) == 99);
}
static void test_all_locked(void) { start(); for (uint32_t i = 0; i < 17; ++i) mem_lock(page(i), true); }
static void test_drop(void) {
    start(); fill(0, 100); mem_drop(page(0), 100);
    uint64_t before = mem_stats().writes;
    fill(200, 12);
    CHECK(mem_stats().writes - before < 8);     // at most what waited in the batch
    for (uint32_t i = 0; i < 100; ++i) CHECK(*(uint32_t *)mem_host(page(i), false) == 0);
    verify(200, 12);
}
static void test_cross_page(void) {
    start();
    static uint8_t a[10000], b[10000];
    for (int i = 0; i < 10000; ++i) a[i] = (uint8_t)(i * 31 + i / 256);
    mem_write(HEAP_AT + 4090, a, 10000); mem_read(HEAP_AT + 4090, b, 10000); CHECK(!memcmp(a, b, 10000));
    mem_copy(HEAP_AT + 4090 + 777, HEAP_AT + 4090, 10000); mem_read(HEAP_AT + 4090 + 777, b, 10000); CHECK(!memcmp(a, b, 10000));
    mem_copy(HEAP_AT + 100, HEAP_AT + 4090 + 777, 10000); mem_read(HEAP_AT + 100, b, 10000); CHECK(!memcmp(a, b, 10000));
    mem_copy(HEAP_AT + 100, HEAP_AT + 133, 9967); mem_read(HEAP_AT + 100, b, 9967); CHECK(!memcmp(a + 33, b, 9967));
    mem_clear(HEAP_AT + 100, 9967); mem_read(HEAP_AT + 100, b, 9967); for (int i = 0; i < 9967; ++i) CHECK(!b[i]);
}
static void test_shake(void) {
    start(); fill(0, 14);
    void *old[14]; int moved = 0;
    for (uint32_t i = 0; i < 14; ++i) old[i] = mem_host(page(i), false);
    mem_shake(); verify(0, 14);
    for (uint32_t i = 0; i < 14; ++i) moved += mem_host(page(i), false) != old[i];
    CHECK(moved == 14); fill(20, 100); verify(0, 14);
}
// Random writes, drops and locks against a plain copy.
static void random_use(void) {
    static uint32_t want[300]; uint32_t r = 1;
    for (int n = 0; n < 300000; ++n) {
        r = r * 1664525u + 1013904223u;
        uint32_t i = (r >> 8) % 300, at = (r >> 20) % 1024 * 4;
        if ((r >> 28) == 0) { mem_drop(page(i), 1); want[i] = 0; }
        else if ((r >> 28) < 6) { *(uint32_t *)mem_host(page(i) + at, true) = 0; *(uint32_t *)mem_host(page(i), true) = want[i] = r; }
        else CHECK(*(uint32_t *)mem_host(page(i), false) == want[i]);
        if (n % 5000 == 0) mem_shake();
    }
}
static void test_random(void) { start(); random_use(); }
static void test_fast_random(void) { start_with(20, 6); base = STACK_AT; mem_pin_fast(HEAP_AT, 2); random_use(); CHECK(mem_stats().fast == 6 && mem_stats().demoted > 100); }

static void fast_stack(void) {
    start_with(64, 6); mem_pin_fast(HEAP_AT, 2);
    base = STACK_AT; fill(0, 4);
    CHECK(mem_stats().fast == 6 && !mem_stats().demoted);
}
static void test_fast_stack(void) {
    fast_stack();
    fill(4, 16);
    CHECK(mem_stats().fast == 6 && mem_stats().demoted == 16 && !mem_stats().writes);
    verify(0, 20);
    mem_shake(); verify(0, 20);
    CHECK(mem_stats().fast == 6);
    mem_drop(page(0), 20);
    CHECK(mem_stats().fast == 2);
    fill(50, 4);
    CHECK(mem_stats().fast == 6);
}
static void test_fast_heap(void) { start_with(64, 6); mem_pin_fast(HEAP_AT, 2); base = HEAP_AT + 2 * PAGE; fill(0, 40); verify(0, 40); CHECK(mem_stats().fast == 2); }
static void test_fast_locked(void) {
    start_with(64, 6); base = STACK_AT;
    uint32_t *at[6];
    for (uint32_t i = 0; i < 6; ++i) { at[i] = mem_lock(page(i), true); *at[i] = i * 7 + 1; }
    fill(6, 30); verify(0, 36);
    CHECK(mem_stats().fast == 6 && !mem_stats().demoted);
    for (uint32_t i = 0; i < 6; ++i) CHECK(mem_host(page(i), false) == (void *)at[i]);
}
static void test_store(void) {           // what fits in the store never sees the card
    store = 128; start(); fill(0, 200); verify(0, 200); verify(0, 200);
    CHECK(!mem_stats().reads && !mem_stats().writes && mem_stats().stored >= 180 && mem_stats().unstored > 360);
    CHECK(mem_stats().stored < 220);     // pages that did not change are not squeezed again
    for (uint32_t i = 0; i < 200; ++i) CHECK(mem_resident(page(i)));
    mem_drop(page(0), 200);
    for (uint32_t i = 0; i < 200; ++i) CHECK(*(uint32_t *)mem_host(page(i), false) == 0);
}
static void test_store_random(void) { store = 32; start(); random_use(); }
static void test_store_fast(void) { store = 32; start_with(20, 6); base = STACK_AT; mem_pin_fast(HEAP_AT, 2); random_use(); }
static void test_store_model(void) {     // pages of every kind, against a plain copy
    static uint8_t want[300][PAGE];
    static bool locked[300];
    uint32_t r = 1, held = 0;
    store = 200; start_with(24, 0);
    for (int n = 0; n < 60000; ++n) {
        r = r * 1664525u + 1013904223u;
        uint32_t i = (r >> 8) % 300, what = r >> 28, at = (r >> 16) % PAGE, run = 1u << (r >> 24) % 13;
        if (run > PAGE - at) run = PAGE - at;
        if (what == 0 && !locked[i]) { mem_drop(page(i), 1); memset(want[i], 0, PAGE); }
        else if (what == 1) { if (locked[i]) { mem_unlock(page(i)); --held; } else if (held < 6) { CHECK(!memcmp(mem_lock(page(i), r >> 27 & 1), want[i], PAGE)); ++held; } else continue; locked[i] = !locked[i]; }
        else if (what == 2) { mem_clear(page(i), PAGE); memset(want[i], 0, PAGE); }
        else if (what < 9) {
            uint8_t *p = mem_host(page(i), true);
            for (uint32_t k = at, x = r; k < at + run; ++k) { x = x * 1664525u + 1013904223u; p[k] = want[i][k] = (uint8_t)((x >> 8) % (what < 5 ? 256 : what * what * what / 100)); }
        } else CHECK(!memcmp(mem_host(page(i), false), want[i], PAGE));
        if (n % 5000 == 0) mem_shake();
    }
    for (uint32_t i = 0; i < 300; ++i) CHECK(!memcmp(mem_host(page(i), false), want[i], PAGE));
    CHECK(mem_stats().reads > 100 && mem_stats().writes > 100 && mem_stats().unstored > 1000);
}
static void test_fast_none(void) { putenv("VM_NO_FAST=1"); start_with(64, 6); mem_pin_fast(HEAP_AT, 2); base = STACK_AT; fill(0, 200); verify(0, 200); CHECK(!mem_stats().fast); }
static void test_fast_too_many(void) { start_with(16, 5); }
static void test_swap_unwritable(void) {
    VmConfig c = {.frames = 16, .nursery_pages = 2, .heap_max = 1 << 20, .swap_path = "no-such-folder/swap.bin"};
    mem_start(&c); fill(0, 200);
}
static void test_native_memory(void) {
    start();
    Ref a[200];
    for (uint32_t i = 0; i < 200; ++i) { a[i] = native_alloc(i * 37 + 1); mem_clear(a[i], i * 37 + 1); *(uint8_t *)mem_host(a[i] + i * 37, true) = (uint8_t)i; }
    for (uint32_t i = 0; i < 200; i += 2) native_free(a[i]);
    for (uint32_t i = 0; i < 200; i += 2) { a[i] = native_alloc(i * 37 + 1); mem_clear(a[i], i * 37 + 1); *(uint8_t *)mem_host(a[i] + i * 37, true) = (uint8_t)i; }
    for (uint32_t i = 0; i < 200; ++i) CHECK(*(uint8_t *)mem_host(a[i] + i * 37, false) == (uint8_t)i);
}
static void test_native_sparse(void) {      // as the game's sounds are: much is reserved and nearly nothing used
    start();
    uint32_t before = mem_stats().table_bytes;
    for (uint32_t i = 0; i < 32; ++i) { Ref a = native_alloc(5 << 20); CHECK(a); mem_w32(a, i); }
    CHECK(mem_stats().table_bytes - before <= 40 * 1024);
}
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(untouched_is_zero), T(null), T(swaps), T(lazy_swap), T(clean_not_written), T(batched), T(lock), {"all_locked", test_all_locked, 2, "every page is locked"},
    T(drop), T(cross_page), T(shake), T(random), T(fast_random), T(fast_stack), T(fast_heap), T(fast_locked), T(store), T(store_random), T(store_fast), T(store_model), T(fast_none), {"fast_too_many", test_fast_too_many, 2, "5 on-chip pages"}, T(native_memory), T(native_sparse), {"swap_unwritable", test_swap_unwritable, 2, "no-such-folder/swap.bin"}};
const int test_count = sizeof tests / sizeof *tests;
