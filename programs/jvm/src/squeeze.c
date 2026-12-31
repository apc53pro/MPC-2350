// First repeats are replaced by references to where they were before (as LZ4 does), then the bytes left get shorter codes the more often they
// occur (Huffman's). A squeezed page: a first byte, 1 if it has such codes; their lengths; then the bits.
#include "squeeze.h"
#include "huffman.h"

enum { HASH_BITS = 10, LONGEST = 10, LZ_MOST = PAGE + 64 };
VM_FAST uint16_t squeeze_seen[1 << HASH_BITS];              // where four bytes with this hash were last
VM_FAST uint8_t squeeze_lz[LZ_MOST];
VM_FAST uint16_t squeeze_table[1 << LONGEST];               // for the next ten bits: the byte, and its code's length << 8
VM_FAST uint16_t squeeze_count[256], squeeze_order[256], squeeze_code[256];
VM_FAST uint8_t squeeze_length[256];

static inline uint32_t word(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

// ---- repeats: a byte with two counts, more of the first count, that many plain bytes, two bytes of distance, more of the second count ----

static inline uint8_t *more(uint8_t *to, uint32_t n) { for (; n >= 255; n -= 255) *to++ = 255; *to++ = (uint8_t)n; return to; }
static VM_HOT uint32_t lz(const uint8_t *from, uint8_t *to) {      // at most 17 bytes more than a page
    memset(squeeze_seen, 0xff, sizeof squeeze_seen);
    uint8_t *start = to;
    uint32_t plain = 0;
    for (uint32_t i = 0; i + 8 <= PAGE;) {
        uint32_t v = word(from + i), h = v * 2654435761u >> (32 - HASH_BITS), before = squeeze_seen[h];
        squeeze_seen[h] = (uint16_t)i;
        if (before == 0xffff || word(from + before) != v) { i += 1 + ((i - plain) >> 6); continue; }
        uint32_t n = 4, bytes = i - plain;
        while (i + n < PAGE && from[before + n] == from[i + n]) ++n;
        uint8_t *counts = to++;
        *counts = (uint8_t)((bytes < 15 ? bytes : 15) << 4 | (n - 4 < 15 ? n - 4 : 15));
        if (bytes >= 15) to = more(to, bytes - 15);
        memcpy(to, from + plain, bytes);
        to += bytes;
        *to++ = (uint8_t)(i - before);
        *to++ = (uint8_t)((i - before) >> 8);
        if (n - 4 >= 15) to = more(to, n - 4 - 15);
        plain = i += n;
    }
    uint32_t bytes = PAGE - plain;
    *to++ = (uint8_t)((bytes < 15 ? bytes : 15) << 4);
    if (bytes >= 15) to = more(to, bytes - 15);
    memcpy(to, from + plain, bytes);
    return (uint32_t)(to + bytes - start);
}
static VM_HOT void unlz(const uint8_t *from, uint8_t *to) {
    for (uint8_t *end = to + PAGE;;) {
        uint32_t counts = *from++, n = counts >> 4;
        if (n == 15) { uint32_t b; do n += b = *from++; while (b == 255); }
        memcpy(to, from, n);
        to += n; from += n;
        if (to >= end) return;
        const uint8_t *before = to - (from[0] | from[1] << 8);
        from += 2;
        n = (counts & 15) + 4;
        if (n == 19) { uint32_t b; do n += b = *from++; while (b == 255); }
        if (to - before >= 4) for (; n >= 4; n -= 4, to += 4, before += 4) { uint32_t v = word(before); memcpy(to, &v, 4); }
        while (n--) *to++ = *before++;
        if (to >= end) return;              // the last counts may be missing nothing
    }
}

// ---- codes ----

enum { LENGTHS_MOST = 192 };              // when each second value occurs: three half bytes for two values
static uint32_t lengths_used;
uint32_t squeeze_lengths_used(void) { return lengths_used; }

// The lengths, in half bytes: 1 to 10; 0 and n: n + 1 zeros; 15 and two more: up to 272 zeros.
static uint32_t put_lengths(uint8_t *to) {
    uint32_t n = 0;
#define HALF(v) do { if (n & 1) to[n / 2] |= (uint8_t)((v) << 4); else to[n / 2] = (uint8_t)(v); ++n; } while (0)
    for (uint32_t i = 0; i < 256;) {
        if (squeeze_length[i]) { HALF(squeeze_length[i]); ++i; continue; }
        uint32_t run = 1;
        while (i + run < 256 && !squeeze_length[i + run]) ++run;
        i += run;
        if (run <= 16) { HALF(0); HALF(run - 1); } else { HALF(15); HALF((run - 17) & 15); HALF((run - 17) >> 4); }
    }
#undef HALF
    return (n + 1) / 2;
}
static uint32_t get_lengths(const uint8_t *from) {
    uint32_t n = 0;
#define HALF() (n++ & 1 ? from[(n - 1) / 2] >> 4 : from[(n - 1) / 2] & 15)
    memset(squeeze_length, 0, sizeof squeeze_length);
    for (uint32_t i = 0; i < 256;) {
        uint32_t v = HALF();
        if (v && v < 15) { squeeze_length[i++] = (uint8_t)v; continue; }
        uint32_t low = HALF();
        i += v ? low + 17 + ((uint32_t)HALF() << 4) : low + 1;
    }
#undef HALF
    return (n + 1) / 2;
}

VM_HOT uint32_t squeeze(const uint8_t *page, uint8_t *to, uint32_t most) {
    uint32_t n = lz(page, squeeze_lz), bits = 0;
    memset(squeeze_count, 0, sizeof squeeze_count);
    for (uint32_t i = 0; i < n; ++i) ++squeeze_count[squeeze_lz[i]];
    code_lengths(squeeze_count, 256, LONGEST, squeeze_length, squeeze_order, squeeze_code);
    for (uint32_t i = 0; i < 256; ++i) bits += squeeze_count[i] * squeeze_length[i];
    uint8_t lengths[LENGTHS_MOST];
    uint32_t head = put_lengths(lengths), all = 1 + head + 2 + (bits + 7) / 8;
    if (head > lengths_used) lengths_used = head;
    if (n + 1 <= all) {
        if (n + 1 > most) return 0;
        to[0] = 0;
        memcpy(to + 1, squeeze_lz, n);
        return n + 1;
    }
    if (all > most) return 0;
    code_words(squeeze_length, 256, squeeze_code);
    to[0] = 1;
    memcpy(to + 1, lengths, head);
    uint8_t *p = to + 1 + head;
    *p++ = (uint8_t)n; *p++ = (uint8_t)(n >> 8);
    uint32_t hold = 0, have = 0;
    for (uint32_t i = 0; i < n; ++i) {
        hold |= (uint32_t)squeeze_code[squeeze_lz[i]] << have;
        for (have += squeeze_length[squeeze_lz[i]]; have >= 8; have -= 8, hold >>= 8) *p++ = (uint8_t)hold;
    }
    if (have) *p++ = (uint8_t)hold;
    return (uint32_t)(p - to);
}
VM_HOT void unsqueeze(const uint8_t *from, uint8_t *page) {
    if (!from[0]) { unlz(from + 1, page); return; }
    from += 1 + get_lengths(from + 1);
    code_words(squeeze_length, 256, squeeze_code);
    for (uint32_t i = 0; i < 256; ++i) if (squeeze_length[i]) for (uint32_t k = squeeze_code[i]; k < 1u << LONGEST; k += 1u << squeeze_length[i]) squeeze_table[k] = (uint16_t)(i | (uint32_t)squeeze_length[i] << 8);
    uint32_t n = from[0] | (uint32_t)from[1] << 8, hold = 0, have = 0;
    from += 2;
    for (uint32_t i = 0; i < n; ++i) {
        if (have < LONGEST) { hold |= (uint32_t)(from[0] | from[1] << 8) << have; from += 2; have += 16; }     // may read two bytes too far
        uint32_t e = squeeze_table[hold & ((1u << LONGEST) - 1)];
        squeeze_lz[i] = (uint8_t)e;
        hold >>= e >> 8;
        have -= e >> 8;
    }
    unlz(squeeze_lz, page);
}
