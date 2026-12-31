#include "check.h"
#include "../../src/squeeze.h"

static uint8_t page[PAGE], small[PAGE + 100], back[PAGE + 8];
static uint32_t r = 1;
static uint32_t next(void) { r = r * 1664525u + 1013904223u; return r >> 8; }
static uint32_t round_trip(uint32_t most) {
    memset(small, 0xee, sizeof small); memset(back, 0xee, sizeof back);
    uint32_t n = squeeze(page, small, most);
    CHECK(n <= most);
    for (uint32_t i = n; i < sizeof small; ++i) CHECK(small[i] == 0xee);
    if (!n) return 0;
    unsqueeze(small, back);
    CHECK(!memcmp(page, back, PAGE));
    for (int i = PAGE; i < PAGE + 8; ++i) CHECK(back[i] == 0xee);
    return n;
}
static void test_plain(void) {
    memset(page, 0, PAGE); CHECK(round_trip(PAGE) && round_trip(PAGE) < 40);
    memset(page, 7, PAGE); CHECK(round_trip(PAGE) && round_trip(PAGE) < 40);
    for (int i = 0; i < PAGE; ++i) page[i] = (uint8_t)i;
    CHECK(round_trip(PAGE) && round_trip(PAGE) < 600);
    for (int i = 0; i < PAGE; ++i) page[i] = "the same words again and again "[i % 31];
    CHECK(round_trip(PAGE) && round_trip(PAGE) < 120);
}
static void test_noise(void) {
    for (int i = 0; i < PAGE; ++i) page[i] = (uint8_t)next();
    CHECK(!round_trip(PAGE - 1));
    for (int i = 0; i < PAGE; ++i) page[i] = (uint8_t)(next() % 16);        // half of each byte carries nothing
    CHECK(round_trip(PAGE) && round_trip(PAGE) < 2500);
    CHECK(!round_trip(500));
}
static void test_blocks(void) {         // like a game's world: columns of 128 bytes with a few kinds of block
    for (int x = 0; x < 32; ++x) for (int y = 0; y < 128; ++y) page[x * 128 + y] = y > 64 + x % 5 ? 0 : y > 60 ? 3 : !y ? 7 : next() % 40 ? 1 : 16;
    CHECK(round_trip(PAGE) && round_trip(PAGE) < 700);
}
static void test_uneven(void) {         // one value in half of the places, the next in half of the rest...: the longest codes
    for (int i = 0; i < PAGE; ++i) page[i] = (uint8_t)(__builtin_ctz(next() | 1u << 20) * 37 + next() % 2 * 128);
    CHECK(round_trip(PAGE));
    static const int steps[16] = {1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 377, 610, 987};
    memset(page, 0, PAGE);
    for (int k = 0; k < 16; ++k) for (int n = 0; n < steps[k]; ++n) page[next() % PAGE] = (uint8_t)(k * 11 + 1);
    CHECK(round_trip(PAGE));
}
static void test_gaps(void) {           // every second value: the list of code lengths is at its longest
    for (int i = 0; i < PAGE; ++i) page[i] = (uint8_t)(next() % 128 * 2);
    CHECK(round_trip(PAGE));
    CHECK(squeeze_lengths_used() > 180 && squeeze_lengths_used() <= 192);
}
static void test_any(void) {
    for (int n = 0; n < 20000; ++n) {
        for (uint32_t i = 0; i < PAGE;) {
            uint32_t run = next() % (1u << next() % 12) + 1, how = next() % 5, kinds = 1u << next() % 9, from = i ? next() % i : 0;
            uint8_t v = (uint8_t)next();
            for (; run-- && i < PAGE; ++i) page[i] = how == 0 ? v : how == 1 && i ? page[from++] : (uint8_t)(v + next() % kinds);
        }
        round_trip(n % 3 ? PAGE : next() % PAGE);
    }
}
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(plain), T(noise), T(blocks), T(uneven), T(gaps), T(any)};
const int test_count = sizeof tests / sizeof *tests;
