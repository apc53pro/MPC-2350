#include "huffman.h"
#include <string.h>

enum { MOST_BITS = 15 };

void code_lengths(const uint16_t *counts, uint32_t all, uint32_t longest, uint8_t *lengths, uint16_t *order, uint16_t *work) {
    uint32_t n = 0;
    memset(lengths, 0, all);
    for (uint32_t i = 0; i < all; ++i) if (counts[i]) order[n++] = (uint16_t)i;
    for (uint32_t gap = n / 2; gap; gap /= 2) for (uint32_t i = gap; i < n; ++i) {
        uint16_t v = order[i];
        uint32_t k = i;
        for (; k >= gap && counts[order[k - gap]] > counts[v]; k -= gap) order[k] = order[k - gap];
        order[k] = v;
    }
    if (!n) return;
    if (n == 1) { lengths[order[0]] = 1; return; }
    // Moffat and Katajainen: the tree is built in the array of counts, the rarest first.
    uint16_t *a = work;
    for (uint32_t i = 0; i < n; ++i) a[i] = counts[order[i]];
    uint32_t root = 0, leaf = 2;
    a[0] = (uint16_t)(a[0] + a[1]);
    for (uint32_t i = 1; i + 1 < n; ++i) {
        uint32_t sum = 0;
        for (int k = 0; k < 2; ++k) if (leaf >= n || (root < i && a[root] < a[leaf])) { sum += a[root]; a[root++] = (uint16_t)i; } else sum += a[leaf++];
        a[i] = (uint16_t)sum;
    }
    a[n - 2] = 0;
    for (int i = (int)n - 3; i >= 0; --i) a[i] = (uint16_t)(a[a[i]] + 1);
    uint32_t with[32] = {0}, open = 1, used = 0, depth = 0;     // with[n]: how many codes have n bits
    for (int next = (int)n - 2; open; open = 2 * used, used = 0, ++depth) {
        while (next >= 0 && a[next] == depth) { ++used; --next; }
        with[depth < 31 ? depth : 31] += open - used;
    }
    for (uint32_t i = longest + 1; i < 32; ++i) { with[longest] += with[i]; with[i] = 0; }
    uint32_t total = 0;
    for (uint32_t i = 1; i <= longest; ++i) total += with[i] << (longest - i);
    for (; total > 1u << longest; --total) {                    // too many short ones: one gets longer to make room
        --with[longest];
        for (uint32_t i = longest - 1; i; --i) if (with[i]) { --with[i]; with[i + 1] += 2; break; }
    }
    uint32_t at = 0;
    for (uint32_t bits = longest; bits; --bits) for (uint32_t k = with[bits]; k; --k) lengths[order[at++]] = (uint8_t)bits;
}
void code_words(const uint8_t *lengths, uint32_t all, uint16_t *words) {
    uint32_t with[MOST_BITS + 2] = {0}, next[MOST_BITS + 2], code = 0;
    for (uint32_t i = 0; i < all; ++i) ++with[lengths[i]];
    with[0] = 0;
    for (uint32_t b = 1; b <= MOST_BITS; ++b) next[b] = code = (code + with[b - 1]) << 1;
    for (uint32_t i = 0; i < all; ++i) {
        uint32_t bits = lengths[i];
        if (!bits) continue;
        uint32_t c = next[bits]++, m = 0;
        for (uint32_t b = 0; b < bits; ++b) m |= (c >> b & 1) << (bits - 1 - b);
        words[i] = (uint16_t)m;
    }
}
