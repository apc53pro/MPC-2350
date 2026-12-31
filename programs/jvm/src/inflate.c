#include "inflate.h"
#include "mem.h"

// ---- blocks that start at a page: mem_lock can then hold a whole structure ----

Ref native_pages(uint32_t bytes) {
    Ref block = native_alloc(bytes + PAGE);
    if (!block) return 0;
    Ref at = (block + PAGE) & ~(PAGE - 1u);         // there are always 8 bytes or more before it
    mem_w32(at - 4, block);
    return at;
}
void native_pages_free(Ref at) { if (at) native_free(mem_r32(at - 4)); }

// ---- checksums ----

uint32_t crc32_of(uint32_t crc, Ref bytes, uint32_t count) {
    static const uint32_t table[16] = {0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    crc = ~crc;
    while (count) {
        uint32_t n = PAGE - (bytes & (PAGE - 1));
        if (n > count) n = count;
        const uint8_t *p = mem_host(bytes, false);
        for (uint32_t i = 0; i < n; ++i) {
            crc ^= p[i];
            crc = crc >> 4 ^ table[crc & 15];
            crc = crc >> 4 ^ table[crc & 15];
        }
        bytes += n; count -= n;
    }
    return ~crc;
}
uint32_t adler32_of(uint32_t adler, Ref bytes, uint32_t count) {
    uint32_t a = adler & 0xffff, b = adler >> 16;
    while (count) {
        uint32_t n = PAGE - (bytes & (PAGE - 1));
        if (n > count) n = count;
        const uint8_t *p = mem_host(bytes, false);
        for (uint32_t i = 0; i < n; ++i) { a += p[i]; b += a; }         // a page at most: no overflow
        a %= 65521; b %= 65521;
        bytes += n; count -= n;
    }
    return b << 16 | a;
}

uint32_t crc32_byte(uint32_t crc, uint8_t b) {
    crc = ~crc ^ b;
    for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    return ~crc;
}
uint32_t adler32_byte(uint32_t adler, uint8_t v) {
    uint32_t a = ((adler & 0xffff) + v) % 65521;
    return ((adler >> 16) + a) % 65521 << 16 | a;
}

// ---- unzipping ----

// Codes of up to FAST bits are found with one look: symbol << 4 | length. Longer ones bit by bit, by their order.
enum { FAST_LONG = 9, FAST_SHORT = 6, WINDOW = 32768 };
typedef struct { uint16_t count[16], symbol[288], fast[1 << FAST_LONG]; } LongCode;
typedef struct { uint16_t count[16], symbol[32], fast[1 << FAST_SHORT]; } ShortCode;
typedef enum { ST_HEADER, ST_DICTIONARY, ST_WAIT_DICTIONARY, ST_BLOCK, ST_STORED, ST_STORED_BYTES, ST_TABLE, ST_TABLE_LENGTHS, ST_LENGTHS, ST_REPEAT, ST_SYMBOL, ST_LENGTH, ST_DISTANCE, ST_DISTANCE_BITS, ST_COPY, ST_CHECK, ST_DONE, ST_BAD } Step;
typedef struct {
    uint32_t step, hold, bits, wrapped, last, adler, wanted;
    uint32_t total;                                 // bytes written so far; stops growing at 2^31
    uint32_t length, distance, symbol, literals, distances, lengths, have;
    const char *problem;
    uint8_t code_length[320];
    LongCode literal;
    ShortCode far;
} State;
_Static_assert(sizeof(State) <= PAGE, "the state fits in a page");

const uint16_t length_base[LENGTH_CODES] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t length_bits[LENGTH_CODES] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t distance_base[DISTANCE_CODES] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t distance_bits[DISTANCE_CODES] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

// Builds the tables for these lengths. False: too many codes, or too few of more than one (whole: of any).
static bool make_code(uint16_t *count, uint16_t *symbol, uint16_t *fast, uint32_t fast_bits, const uint8_t *length, uint32_t n, bool whole) {
    uint16_t start[16];
    int32_t left = 1;
    memset(count, 0, 32);
    for (uint32_t i = 0; i < n; ++i) ++count[length[i]];
    uint32_t used = n - count[0];
    count[0] = 0;
    for (uint32_t i = 1; i < 16; ++i) if ((left = left * 2 - count[i]) < 0) return false;
    if (left && used && (whole || used > 1 || count[1] != 1)) return false;
    start[1] = 0;
    for (uint32_t i = 1; i < 15; ++i) start[i + 1] = (uint16_t)(start[i] + count[i]);
    for (uint32_t i = 0; i < n; ++i) if (length[i]) symbol[start[length[i]]++] = (uint16_t)i;
    memset(fast, 0, 2u << fast_bits);
    uint32_t code = 0, at = 0;
    for (uint32_t bits = 1; bits <= fast_bits; ++bits, code <<= 1) for (uint32_t i = 0; i < count[bits]; ++i, ++code, ++at) {
        uint32_t turned = 0;                        // the first bit of a code comes first
        for (uint32_t b = 0; b < bits; ++b) turned |= (code >> b & 1) << (bits - 1 - b);
        for (; turned < 1u << fast_bits; turned += 1u << bits) fast[turned] = (uint16_t)(symbol[at] << 4 | bits);
    }
    return true;
}

enum { NEED_BITS = -1, NO_CODE = -2 };
static int32_t slow_code(const uint16_t *count, const uint16_t *symbol, uint32_t *hold, uint32_t *bits) {
    int32_t code = 0, first = 0, index = 0;
    for (uint32_t n = 1; n < 16; ++n) {
        if (n > *bits) return NEED_BITS;
        code |= (int32_t)(*hold >> (n - 1) & 1);
        if (code - first < count[n]) { *hold >>= n; *bits -= n; return symbol[index + code - first]; }
        index += count[n];
        first = (first + count[n]) << 1;
        code <<= 1;
    }
    return NO_CODE;
}
static inline int32_t next_code(const uint16_t *count, const uint16_t *symbol, const uint16_t *fast, uint32_t fast_bits, uint32_t *hold, uint32_t *bits) {
    uint32_t f = fast[*hold & ((1u << fast_bits) - 1)], n = f & 15;
    if (n && n <= *bits) { *hold >>= n; *bits -= n; return (int32_t)(f >> 4); }
    return slow_code(count, symbol, hold, bits);
}

static void fixed_codes(State *s) {
    uint8_t *l = s->code_length;
    memset(l, 8, 144); memset(l + 144, 9, 112); memset(l + 256, 7, 24); memset(l + 280, 8, 8);
    make_code(s->literal.count, s->literal.symbol, s->literal.fast, FAST_LONG, l, 288, true);
    memset(l, 5, 32);
    make_code(s->far.count, s->far.symbol, s->far.fast, FAST_SHORT, l, 32, true);
}

// Where the bytes go: `base` with a mask. All earlier output within reach is there too.
typedef struct { Ref base; uint32_t mask, limit; } Output;

static InflateResult run(State *s, const uint8_t **in_at, uint32_t *in_left, const Output *out) {
    const uint8_t *in = *in_at, *const begin = in, *const end = in + *in_left;
    uint32_t hold = s->hold, bits = s->bits, step = s->step, total = s->total;
    InflateResult result = INF_BAD;
#define NEED(n) while (bits < (n)) { if (in == end) goto more; hold |= (uint32_t)*in++ << bits; bits += 8; }
#define TAKE(n) (hold >>= (n), bits -= (n))
#define FAIL(text) do { s->problem = text; step = ST_BAD; goto leave; } while (0)
    for (;;) switch (step) {
    case ST_HEADER:
        NEED(16);
        if ((hold & 0xff) * 256 % 31 != (31 - (hold >> 8 & 0xff) % 31) % 31) FAIL("incorrect header check");
        if ((hold & 15) != 8) FAIL("unknown compression method");
        if ((hold >> 4 & 15) > 7) FAIL("invalid window size");
        step = hold >> 13 & 1 ? ST_DICTIONARY : ST_BLOCK;
        TAKE(16);
        break;
    case ST_DICTIONARY:
        for (; s->have < 4; ++s->have) { NEED(8); s->wanted = s->wanted << 8 | (hold & 0xff); TAKE(8); }
        s->have = 0;
        s->adler = s->wanted;
        step = ST_WAIT_DICTIONARY;
        break;
    case ST_WAIT_DICTIONARY:
        result = INF_DICTIONARY;
        goto leave;
    case ST_BLOCK:
        if (s->last) { step = s->wrapped ? ST_CHECK : ST_DONE; TAKE(bits & 7); s->wanted = s->have = 0; break; }
        NEED(3);
        s->last = hold & 1;
        switch (hold >> 1 & 3) {
        case 0: step = ST_STORED; TAKE(3); TAKE(bits & 7); break;
        case 1: fixed_codes(s); step = ST_SYMBOL; TAKE(3); break;
        case 2: step = ST_TABLE; TAKE(3); break;
        default: FAIL("invalid block type");
        }
        break;
    case ST_STORED:
        NEED(32);
        if ((hold & 0xffff) != (~hold >> 16)) FAIL("invalid stored block lengths");
        s->length = hold & 0xffff;
        hold = bits = 0;
        step = ST_STORED_BYTES;
        break;
    case ST_STORED_BYTES:
        while (s->length) {
            if (total == out->limit) { result = INF_MORE_OUT; goto leave; }
            if (in == end) goto more;
            uint32_t n = s->length, at = total & out->mask;
            if (n > (uint32_t)(end - in)) n = (uint32_t)(end - in);
            if (n > out->limit - total) n = out->limit - total;
            if (n > out->mask - at + 1 && out->mask != ~0u) n = out->mask - at + 1;
            mem_write(out->base + at, in, n);
            in += n; total += n; s->length -= n;
        }
        step = ST_BLOCK;
        break;
    case ST_TABLE:
        NEED(14);
        s->literals = (hold & 31) + 257;
        s->distances = (hold >> 5 & 31) + 1;
        s->lengths = (hold >> 10 & 15) + 4;
        TAKE(14);
        if (s->literals > 286 || s->distances > 30) FAIL("too many length or distance symbols");
        s->have = 0;
        memset(s->code_length, 0, sizeof s->code_length);
        step = ST_TABLE_LENGTHS;
        break;
    case ST_TABLE_LENGTHS: {
        static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        for (; s->have < s->lengths; ++s->have) { NEED(3); s->code_length[order[s->have]] = hold & 7; TAKE(3); }
        if (!make_code(s->far.count, s->far.symbol, s->far.fast, FAST_SHORT, s->code_length, 19, true)) FAIL("invalid code lengths set");
        s->have = 0;
        memset(s->code_length, 0, sizeof s->code_length);
        step = ST_LENGTHS;
        break; }
    case ST_LENGTHS: {
        if (s->have == s->literals + s->distances) {
            if (!s->code_length[256]) FAIL("invalid code -- missing end-of-block");
            if (!make_code(s->literal.count, s->literal.symbol, s->literal.fast, FAST_LONG, s->code_length, s->literals, false)) FAIL("invalid literal/lengths set");
            if (!make_code(s->far.count, s->far.symbol, s->far.fast, FAST_SHORT, s->code_length + s->literals, s->distances, false)) FAIL("invalid distances set");
            step = ST_SYMBOL;
            break;
        }
        int32_t c;
        while ((c = next_code(s->far.count, s->far.symbol, s->far.fast, FAST_SHORT, &hold, &bits)) == NEED_BITS) { if (in == end) goto more; hold |= (uint32_t)*in++ << bits; bits += 8; }
        if (c == NO_CODE) FAIL("invalid bit length repeat");
        if (c < 16) s->code_length[s->have++] = (uint8_t)c;
        else { s->symbol = (uint32_t)c; step = ST_REPEAT; }
        break; }
    case ST_REPEAT: {
        uint32_t n = s->symbol == 16 ? 2 : s->symbol == 17 ? 3 : 7;
        NEED(n);
        uint32_t times = (hold & ((1u << n) - 1)) + (s->symbol == 18 ? 11 : 3);
        TAKE(n);
        if (s->have + times > s->literals + s->distances || (s->symbol == 16 && !s->have)) FAIL("invalid bit length repeat");
        uint8_t value = s->symbol == 16 ? s->code_length[s->have - 1] : 0;
        while (times--) s->code_length[s->have++] = value;
        step = ST_LENGTHS;
        break; }
    case ST_SYMBOL:
        for (;;) {
            while (bits <= 24 && in != end) { hold |= (uint32_t)*in++ << bits; bits += 8; }        // what is too much goes back at the end
            if (total == out->limit) {
                // The end of a block, and of all, may follow without another byte.
                uint32_t h = hold, b = bits;
                int32_t c = next_code(s->literal.count, s->literal.symbol, s->literal.fast, FAST_LONG, &h, &b);
                if (c == NEED_BITS) goto more;
                if (c != 256) { result = INF_MORE_OUT; goto leave; }
            }
            int32_t c = next_code(s->literal.count, s->literal.symbol, s->literal.fast, FAST_LONG, &hold, &bits);
            if (c == NEED_BITS) goto more;
            if (c == NO_CODE) FAIL("invalid literal/length code");
            if (c < 256) { mem_w8(out->base + (total++ & out->mask), (uint8_t)c); continue; }
            if (c == 256) { step = ST_BLOCK; break; }
            if (c > 285) FAIL("invalid literal/length code");
            s->symbol = (uint32_t)c - 257;
            step = ST_LENGTH;
            break;
        }
        break;
    case ST_LENGTH: {
        uint32_t n = length_bits[s->symbol];
        NEED(n);
        s->length = length_base[s->symbol] + (hold & ((1u << n) - 1));
        TAKE(n);
        step = ST_DISTANCE; }
        // fall through
    case ST_DISTANCE: {
        int32_t c;
        while ((c = next_code(s->far.count, s->far.symbol, s->far.fast, FAST_SHORT, &hold, &bits)) == NEED_BITS) { if (in == end) goto more; hold |= (uint32_t)*in++ << bits; bits += 8; }
        if (c < 0 || c > 29) FAIL("invalid distance code");
        s->symbol = (uint32_t)c;
        step = ST_DISTANCE_BITS; }
        // fall through
    case ST_DISTANCE_BITS: {
        uint32_t n = distance_bits[s->symbol];
        NEED(n);
        s->distance = distance_base[s->symbol] + (hold & ((1u << n) - 1));
        TAKE(n);
        if (s->distance > total) FAIL("invalid distance too far back");
        step = ST_COPY; }
        // fall through
    case ST_COPY:
        while (s->length) {
            if (total == out->limit) { result = INF_MORE_OUT; goto leave; }
            uint32_t from = (total - s->distance) & out->mask, to = total & out->mask, n = s->length;
            uint8_t part[64];
            if (n > out->limit - total) n = out->limit - total;
            if (n > sizeof part) n = sizeof part;
            if (n > s->distance) n = s->distance;           // the copy may read what it has just written
            if (n > 1 && (out->mask == ~0u || (from + n <= out->mask + 1 && to + n <= out->mask + 1))) {
                mem_read(out->base + from, part, n);
                mem_write(out->base + to, part, n);
            } else { mem_w8(out->base + to, mem_r8(out->base + from)); n = 1; }
            total += n; s->length -= n;
        }
        step = ST_SYMBOL;
        break;
    case ST_CHECK:                                          // the caller compares it: it has the bytes
        for (; s->have < 4; ++s->have) { NEED(8); s->wanted = s->wanted << 8 | (hold & 0xff); TAKE(8); }
        step = ST_DONE;
        break;
    case ST_DONE:
        result = INF_DONE;
        goto leave;
    default:
        goto leave;
    }
more:
    result = INF_MORE_IN;
leave:
    if (result != INF_MORE_IN) for (; bits >= 8 && in > begin; bits -= 8) --in;     // whole bytes that belong to what follows
    s->hold = bits ? hold & (0xffffffffu >> (32 - bits)) : 0;
    s->bits = bits; s->step = step; s->total = total;
    *in_left = (uint32_t)(end - in);
    *in_at = in;
    return result;
#undef NEED
#undef TAKE
#undef FAIL
}

void inflate_start(Ref state, bool wrapped) {
    State *s = mem_lock(state, true);
    memset(s, 0, offsetof(State, code_length));
    s->wrapped = wrapped;
    s->step = wrapped ? ST_HEADER : ST_BLOCK;
    s->adler = 1;
    mem_unlock(state);
}
InflateResult inflate_run(Ref state, const uint8_t **in, uint32_t *in_left, Ref to, uint32_t *to_left) {
    State *s = mem_lock(state, true);
    InflateResult result;
    for (;;) {
        // Up to the window's end at a time. A copy from 32 KB back reads what it is about to write over.
        uint32_t before = s->total, at = before & (WINDOW - 1), room = WINDOW - at;
        if (room > *to_left) room = *to_left;
        Output out = {state + PAGE, WINDOW - 1, before + room};
        result = run(s, in, in_left, &out);
        uint32_t n = s->total - before;
        mem_copy(to, state + PAGE + at, n);
        if (s->wrapped && n) s->adler = adler32_of(s->adler, state + PAGE + at, n);
        to += n; *to_left -= n;
        if (s->total >= 1u << 30) s->total = s->total % WINDOW + WINDOW;       // only its place in the window counts, and that it is full
        if (result != INF_MORE_OUT || !*to_left) break;
    }
    if (result == INF_DONE && s->wrapped && s->wanted != s->adler) { s->problem = "incorrect data check"; s->step = ST_BAD; result = INF_BAD; }
    mem_unlock(state);
    return result;
}
void inflate_dictionary(Ref state, Ref bytes, uint32_t count) {
    State *s = mem_lock(state, true);
    if (count > WINDOW) { bytes += count - WINDOW; count = WINDOW; }
    mem_copy(state + PAGE, bytes, count);
    s->total = count;
    s->adler = 1;
    if (s->step == ST_WAIT_DICTIONARY) s->step = ST_BLOCK;
    mem_unlock(state);
}
uint32_t inflate_checksum(Ref state) { State *s = mem_lock(state, false); uint32_t a = s->adler; mem_unlock(state); return a; }
const char *inflate_problem(Ref state) { State *s = mem_lock(state, false); const char *p = s->problem; mem_unlock(state); return p; }

static Ref whole;                                   // the state for jar entries
bool inflate_whole_start(void) {
    if (!whole && !(whole = native_pages(PAGE))) return false;
    inflate_start(whole, false);
    return true;
}
InflateResult inflate_whole(const uint8_t *in, uint32_t count, Ref to, uint32_t bytes) {
    State *s = mem_lock(whole, true);
    const Output out = {to, ~0u, bytes};
    InflateResult result = run(s, &in, &count, &out);
    if (result == INF_DONE && s->total != bytes) result = INF_BAD;
    mem_unlock(whole);
    return result;
}
void inflate_reset(Ref state) { State *s = mem_lock(state, true); inflate_start(state, s->wrapped); mem_unlock(state); }
