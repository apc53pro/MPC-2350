// Zipping, as zlib does it: repeats are found through chains of places that start with the same three bytes, and each block gets codes of its own.
#include "inflate.h"
#include "huffman.h"
#include "mem.h"

enum { HEADS = 4096, REACH = 32768, DATA = 65536, LOOK = 264 };             // LOOK: with this much ahead, the longest repeat can be found, also one byte later
enum { TOKENS = 8192, LITERALS = 286, FARS = 30, KINDS = 19, END = 256 };
typedef struct {
    uint32_t level, wrapped, adler, hold, bits;
    uint32_t start, end;                            // of what is still to be packed, in the data
    uint32_t noted;                                 // places before this one are in the chains
    uint32_t known, distance;                       // the repeat at the start, if it was found already
    uint32_t out_from, out_to;                      // in the page of finished bytes
    uint32_t dictionary;                            // its checksum
    uint32_t tokens, sent;
    bool header, unmarked, finished;                // unmarked: something came since the last flush
    bool sending, last;                             // a block goes out; it is the last one
    uint16_t literals[LITERALS], fars[FARS];        // how often each occurs, then its code
    uint8_t literal_bits[LITERALS], far_bits[FARS];
} State;
#define HEADS_OF(state) ((state) + PAGE)
#define READY_OF(state) ((state) + 3 * PAGE)
#define TOKENS_OF(state) ((state) + 4 * PAGE)       // a byte, or a length << 16 and its distance
#define CHAINS_OF(state) (TOKENS_OF(state) + 4 * TOKENS)
#define DATA_OF(state) (CHAINS_OF(state) + 2 * REACH)
_Static_assert(HEADS * 2 == 2 * PAGE && sizeof(State) <= PAGE && DEFLATE_BYTES == 4 * PAGE + 4 * TOKENS + 2 * REACH + DATA, "the parts of the state");

// How much work the levels do: places to try, a length that is good enough, and the length from which the next byte is not tried, too.
static const uint16_t tries_of[10] = {0, 4, 8, 32, 16, 32, 128, 256, 1024, 4096}, enough_of[10] = {0, 8, 16, 32, 16, 32, 128, 128, 258, 258}, lazy_of[10] = {0, 0, 0, 0, 4, 16, 16, 32, 128, 258};

static void put(State *s, uint8_t *ready, uint32_t value, uint32_t count) {
    s->hold |= value << s->bits;
    for (s->bits += count; s->bits >= 8; s->bits -= 8, s->hold >>= 8) ready[s->out_to++] = (uint8_t)s->hold;
}
static void align(State *s, uint8_t *ready) { if (s->bits) put(s, ready, 0, 8 - s->bits); }

// ---- repeats ----

static uint32_t place_of(Ref at) { return (uint32_t)((mem_r8(at) | mem_r8(at + 1) << 8 | (uint32_t)mem_r8(at + 2) << 16) * 2654435761u) >> 20; }
static uint32_t note(State *s, Ref state, uint32_t at) {        // the last place that starts alike; 0: none
    s->noted = at + 1;
    if (at + 3 > s->end) return 0;
    Ref head = HEADS_OF(state) + 2 * place_of(DATA_OF(state) + at);
    uint32_t before = mem_r16(head);
    mem_w16(head, (uint16_t)at);
    mem_w16(CHAINS_OF(state) + 2 * (at % REACH), (uint16_t)before);
    return before;
}
static uint32_t find(State *s, Ref state, uint32_t at, uint32_t *distance) {
    Ref data = DATA_OF(state);
    uint32_t most = s->end - at < 258 ? s->end - at : 258, best = 0, enough = enough_of[s->level] < most ? enough_of[s->level] : most;
    uint8_t here[258];
    uint32_t from = note(s, state, at);
    if (!from) return 0;
    mem_read(data + at, here, most);
    for (uint32_t tries = tries_of[s->level]; tries && from && at - from <= REACH; --tries) {
        if (mem_r8(data + from + best) == here[best]) {
            uint32_t n = 0;
            while (n < most && mem_r8(data + from + n) == here[n]) ++n;
            if (n > best) { best = n; *distance = at - from; if (n >= enough) break; }
        }
        uint32_t next = mem_r16(CHAINS_OF(state) + 2 * (from % REACH));
        if (next >= from) break;                    // that place in the chains has been used again
        from = next;
    }
    return best < 3 || (best == 3 && *distance > 4096) ? 0 : best;      // three plain bytes are shorter than a far repeat
}
static void token(State *s, Ref state, uint32_t length, uint32_t v) {
    mem_w32(TOKENS_OF(state) + 4 * s->tokens++, length << 16 | v);
    if (!length) { ++s->literals[v]; return; }
    uint32_t c = LENGTH_CODES - 1, d = FARS - 1;
    while (length_base[c] > length) --c;
    while (distance_base[d] > v) --d;
    ++s->literals[257 + c];
    ++s->fars[d];
}
static void next_token(State *s, Ref state) {
    uint32_t length = s->known, distance = s->distance;
    if (!length) length = find(s, state, s->start, &distance);
    s->known = 0;
    if (length && length < lazy_of[s->level]) {
        s->known = find(s, state, s->start + 1, &s->distance);
        if (s->known > length) length = 0; else s->known = 0;
    }
    if (!length) { token(s, state, 0, mem_r8(DATA_OF(state) + s->start)); ++s->start; return; }
    token(s, state, length, distance);
    s->start += length;
    if (s->level > 3 || length <= 32) while (s->noted < s->start) note(s, state, s->noted);
    s->noted = s->start;
}

static void make_room(State *s, Ref state) {        // the older half goes
    mem_copy(DATA_OF(state), DATA_OF(state) + REACH, REACH);
    s->start -= REACH; s->end -= REACH; s->noted -= REACH;
    for (uint32_t i = 0; i < HEADS + REACH; ++i) {
        Ref place = i < HEADS ? HEADS_OF(state) + 2 * i : CHAINS_OF(state) + 2 * (i - HEADS);
        uint32_t at = mem_r16(place);
        mem_w16(place, (uint16_t)(at > REACH ? at - REACH : 0));
    }
}

// ---- blocks ----

static void fixed_lengths(uint8_t *literals, uint8_t *fars) {
    for (uint32_t i = 0; i < LITERALS; ++i) literals[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    memset(fars, 5, FARS);
}
static uint32_t cost(const uint16_t *counts, const uint8_t *lengths, uint32_t all) { uint32_t n = 0; for (uint32_t i = 0; i < all; ++i) n += (uint32_t)counts[i] * lengths[i]; return n; }

static void open_block(State *s, uint8_t *ready, bool last) {   // the codes; send_block goes on
    static const uint8_t order[KINDS] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15}, more[3] = {2, 3, 7};
    uint16_t room[2][LITERALS], runs[LITERALS + FARS], kinds[KINDS] = {0};
    uint8_t all[LITERALS + FARS], kind_bits[KINDS], fixed_literals[LITERALS], fixed_fars[FARS];
    uint32_t literals = LITERALS, fars = FARS, count = 0, used = KINDS;
    ++s->literals[END];
    code_lengths(s->literals, LITERALS, 15, s->literal_bits, room[0], room[1]);
    code_lengths(s->fars, FARS, 15, s->far_bits, room[0], room[1]);
    while (literals > 257 && !s->literal_bits[literals - 1]) --literals;
    while (fars > 1 && !s->far_bits[fars - 1]) --fars;
    memcpy(all, s->literal_bits, literals);
    memcpy(all + literals, s->far_bits, fars);
    for (uint32_t i = 0, n; i < literals + fars; i += n) {      // 16: the last length 3 to 6 times more; 17 and 18: zeros
        uint32_t v = all[i], kind = v;
        for (n = 1; i + n < literals + fars && all[i + n] == v && n < 138; ++n) {}
        if (!v && n >= 3) kind = n > 10 ? 18 : 17;
        else if (v && i && all[i - 1] == v && n >= 3) { kind = 16; if (n > 6) n = 6; }
        else n = 1;
        ++kinds[kind];
        runs[count++] = (uint16_t)(kind | (kind < 16 ? 0 : n - (kind == 18 ? 11 : 3)) << 8);
    }
    code_lengths(kinds, KINDS, 7, kind_bits, room[0], room[1]);
    while (used > 4 && !kind_bits[order[used - 1]]) --used;
    uint32_t bits = 14 + 3 * used + cost(kinds, kind_bits, KINDS) + 2u * kinds[16] + 3u * kinds[17] + 7u * kinds[18] + cost(s->literals, s->literal_bits, LITERALS) + cost(s->fars, s->far_bits, FARS);
    fixed_lengths(fixed_literals, fixed_fars);
    if (cost(s->literals, fixed_literals, LITERALS) + cost(s->fars, fixed_fars, FARS) <= bits) {
        put(s, ready, last | 1 << 1, 3);
        memcpy(s->literal_bits, fixed_literals, LITERALS);
        memcpy(s->far_bits, fixed_fars, FARS);
        uint8_t whole[288];                         // the last two are never used, but have codes
        uint16_t words[288];
        memcpy(whole, fixed_literals, LITERALS);
        whole[286] = whole[287] = 8;
        code_words(whole, 288, words);
        memcpy(s->literals, words, sizeof s->literals);
    } else {
        put(s, ready, last | 2 << 1, 3);
        put(s, ready, literals - 257, 5); put(s, ready, fars - 1, 5); put(s, ready, used - 4, 4);
        for (uint32_t i = 0; i < used; ++i) put(s, ready, kind_bits[order[i]], 3);
        code_words(kind_bits, KINDS, kinds);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t kind = runs[i] & 0xff;
            put(s, ready, kinds[kind], kind_bits[kind]);
            if (kind >= 16) put(s, ready, runs[i] >> 8, more[kind - 16]);
        }
        code_words(s->literal_bits, LITERALS, s->literals);
    }
    code_words(s->far_bits, FARS, s->fars);
    s->sending = true; s->last = last; s->sent = 0;
}
static void send_block(State *s, uint8_t *ready, Ref state) {   // as much as there is room for
    for (; s->sent < s->tokens; ++s->sent) {
        if (s->out_to >= PAGE - 32) return;
        uint32_t v = mem_r32(TOKENS_OF(state) + 4 * s->sent), length = v >> 16;
        v &= 0xffff;
        if (!length) { put(s, ready, s->literals[v], s->literal_bits[v]); continue; }
        uint32_t c = LENGTH_CODES - 1, d = FARS - 1;
        while (length_base[c] > length) --c;
        while (distance_base[d] > v) --d;
        put(s, ready, s->literals[257 + c], s->literal_bits[257 + c]);
        put(s, ready, length - length_base[c], length_bits[c]);
        put(s, ready, s->fars[d], s->far_bits[d]);
        put(s, ready, v - distance_base[d], distance_bits[d]);
    }
    if (s->out_to >= PAGE - 32) return;
    put(s, ready, s->literals[END], s->literal_bits[END]);
    s->sending = false;
    s->tokens = 0;
    memset(s->literals, 0, sizeof s->literals);
    memset(s->fars, 0, sizeof s->fars);
    if (s->last) {
        align(s, ready);
        if (s->wrapped) for (int i = 24; i >= 0; i -= 8) put(s, ready, s->adler >> i & 0xff, 8);
        s->finished = true;
    }
}

bool deflate_run(Ref state, Ref *in, uint32_t *in_left, Ref to, uint32_t *to_left, uint32_t flush) {
    State *s = mem_lock(state, true);
    uint8_t *ready = mem_lock(READY_OF(state), true);
    bool done = false;
    for (;;) {
        uint32_t n = s->out_to - s->out_from;
        if (n > *to_left) n = *to_left;
        mem_write(to, ready + s->out_from, n);
        to += n; *to_left -= n; s->out_from += n;
        if (s->out_from < s->out_to) break;
        s->out_from = s->out_to = 0;
        if (s->finished) { done = true; break; }
        if (!*to_left) break;
        if (s->wrapped && !s->header) {
            uint32_t second = (s->level < 2 ? 0 : s->level < 6 ? 1 : s->level == 6 ? 2 : 3) << 6 | (s->dictionary ? 32 : 0);
            put(s, ready, 0x78, 8);
            put(s, ready, second + 31 - (0x7800 + second) % 31, 8);
            if (s->dictionary) for (int i = 24; i >= 0; i -= 8) put(s, ready, s->dictionary >> i & 0xff, 8);
        }
        s->header = true;
        if (s->sending) { send_block(s, ready, state); continue; }      // the page of finished bytes is written out before anything else comes
        if (s->end == DATA && s->start >= REACH) make_room(s, state);
        n = DATA - s->end;
        if (n > *in_left) n = *in_left;
        if (n) {
            mem_copy(DATA_OF(state) + s->end, *in, n);
            if (s->wrapped) s->adler = adler32_of(s->adler, *in, n);
            *in += n; *in_left -= n; s->end += n;
            s->unmarked = true;
        }
        bool all = flush && !*in_left;              // what is there must go out
        if (!s->level) {
            enum { MOST = 4000 };
            uint32_t ahead = s->end - s->start;
            if (s->tokens) { open_block(s, ready, false); continue; }       // of another level
            if (ahead >= MOST || (all && ahead)) {
                n = ahead < MOST ? ahead : MOST;
                put(s, ready, 0, 3);
                align(s, ready);
                put(s, ready, n, 16);
                put(s, ready, ~n & 0xffff, 16);
                mem_read(DATA_OF(state) + s->start, ready + s->out_to, n);
                s->out_to += n; s->start += n;
                s->noted = s->start; s->known = 0;
                continue;
            }
        } else {
            while ((s->end - s->start >= LOOK || (all && s->end > s->start)) && s->tokens < TOKENS) next_token(s, state);
            if (s->tokens == TOKENS || (all && s->tokens)) { open_block(s, ready, flush == DEF_FINISH && s->end == s->start); continue; }
        }
        if (*in_left) continue;
        if (!flush || s->end > s->start) { if (s->out_to) continue; break; }
        if (flush == DEF_FINISH) {
            open_block(s, ready, true);             // an empty one
        } else if (s->unmarked) {
            put(s, ready, 0, 3);
            align(s, ready);
            put(s, ready, 0, 16);
            put(s, ready, 0xffff, 16);
            s->unmarked = false;
            if (flush == DEF_FULL) mem_clear(HEADS_OF(state), 2 * HEADS);
        } else if (!s->out_to) break;
    }
    mem_unlock(READY_OF(state));
    mem_unlock(state);
    return done;
}

void deflate_start(Ref state, uint32_t level, bool wrapped) {
    State *s = mem_lock(state, true);
    *s = (State){.level = level, .wrapped = wrapped, .adler = 1, .unmarked = true};
    mem_clear(HEADS_OF(state), 2 * HEADS);
    mem_unlock(state);
}
void deflate_reset(Ref state) { State *s = mem_lock(state, true); deflate_start(state, s->level, s->wrapped); mem_unlock(state); }
void deflate_level(Ref state, uint32_t level) { State *s = mem_lock(state, true); s->level = level; mem_unlock(state); }
void deflate_dictionary(Ref state, Ref bytes, uint32_t count) {             // before anything else
    State *s = mem_lock(state, true);
    s->dictionary = adler32_of(1, bytes, count);
    if (count > REACH) { bytes += count - REACH; count = REACH; }
    mem_copy(DATA_OF(state), bytes, count);
    s->start = s->end = count;
    for (uint32_t i = 0; i + 3 <= count; ++i) note(s, state, i);
    s->noted = count;
    mem_unlock(state);
}
uint32_t deflate_checksum(Ref state) { State *s = mem_lock(state, false); uint32_t a = s->adler; mem_unlock(state); return a; }
