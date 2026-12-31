// With the data of tests/zip_data.py.
#include "check.h"
#include "../../src/inflate.h"
#include "../../src/jar.h"

static const char *dir(void) { return getenv("VM_TEST_DIR"); }
static void start(void) {
    static char path[300];
    snprintf(path, sizeof path, "%s/swap.bin", dir());
    VmConfig c = {.frames = 32, .nursery_pages = 2, .heap_max = 64u << 20, .swap_path = path};
    mem_start(&c);
}
static uint8_t *load(int n, const char *kind, uint32_t *size) {
    char path[400];
    snprintf(path, sizeof path, "%s/case-%d.%s", dir(), n, kind);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *p = malloc(300000);
    *size = (uint32_t)fread(p, 1, 300000, f);
    fclose(f);
    return p;
}
static void check_bytes(Ref at, const uint8_t *want, uint32_t n) { static uint8_t got[300000]; mem_read(at, got, n); CHECK(!memcmp(got, want, n)); }

static void unzip_part(int first) {
    start();
    Ref state = native_pages(INFLATE_BYTES), to = native_alloc(300000);
    int cases = 0;
    for (int n = first;; n += 2) {
        uint32_t packed, bytes, raw;
        uint8_t *in = load(n, "in", &packed);
        if (!in) break;
        uint8_t *out = load(n, "out", &bytes), *kind = load(n, "txt", &raw);
        for (int way = 0; way < 6; ++way) {
            const uint32_t in_piece = (uint32_t[]){1, 7, 4096, 300000, 300000, 13}[way], out_piece = (uint32_t[]){300000, 100, 4096, 300000, 1, 32768}[way];
            if (way == 4 && bytes > 70000) continue;
            inflate_start(state, *kind == '0');
            uint32_t used = 0, made = 0, idle = 0;
            InflateResult r;
            for (;;) {
                uint32_t left = packed - used < in_piece ? packed - used : in_piece, had = left, room = out_piece, before = made;
                const uint8_t *p = in + used;
                r = inflate_run(state, &p, &left, to + made, &room);
                used += had - left; made += out_piece - room;
                CHECK(p == in + used);
                if (r == INF_DONE || r == INF_BAD) break;
                CHECK(r != INF_MORE_IN || !left);
                idle = had == left && made == before ? idle + 1 : 0;
                CHECK(idle < 3);
            }
            CHECK(r == INF_DONE && made == bytes && used == packed);
            check_bytes(to, out, bytes);
        }
        if (*kind == '1') {
            CHECK(inflate_whole_start());
            InflateResult r = INF_MORE_IN;
            for (uint32_t i = 0, k; i < packed && r == INF_MORE_IN; i += k) { k = packed - i < 999 ? packed - i : 999; r = inflate_whole(in + i, k, to, bytes); }
            CHECK(r == INF_DONE);
            check_bytes(to, out, bytes);
            if (bytes) { CHECK(inflate_whole_start() && inflate_whole(in, packed, to, bytes - 1) != INF_DONE); }
            CHECK(inflate_whole_start() && inflate_whole(in, packed, to, bytes + 1) != INF_DONE);
        }
        free(in); free(out); free(kind);
        ++cases;
    }
    CHECK(cases == 32);
}
static void test_unzip_wrapped(void) { unzip_part(0); }
static void test_unzip_raw(void) { unzip_part(1); }

static void test_damaged(void) {            // a wrong byte or a cut: an error or other data, never a crash, nothing written outside
    start();
    Ref state = native_pages(INFLATE_BYTES), to = native_alloc(300000);
    uint32_t r = 7, bad = 0;
    for (int round = 0; round < 2400; ++round) {
        uint32_t packed, bytes, raw, n = 16 + (uint32_t)round % 40;
        static uint8_t *ins[60]; static uint32_t sizes[60];
        if (!ins[n]) { ins[n] = load((int)n, "in", &sizes[n]); }
        packed = sizes[n];
        (void)bytes; (void)raw;
        r = r * 1664525u + 1013904223u;
        uint32_t at = (r >> 8) % (round & 1 ? 60 : packed), cut = round % 7 == 3 ? at : packed;
        uint8_t old = ins[n][at];
        if (cut == packed) ins[n][at] ^= (uint8_t)(1 + (r >> 24) % 255);
        inflate_start(state, !(n & 1));
        const uint8_t *p = ins[n];
        uint32_t left = cut, room = 250000;
        for (uint32_t i = 0; i < 16; ++i) mem_w8(to + 250000 + i, 0xa5);
        InflateResult result = inflate_run(state, &p, &left, to, &room);
        bad += result == INF_BAD;
        CHECK(result != INF_BAD || inflate_problem(state));
        CHECK(p >= ins[n] && p <= ins[n] + cut && room <= 250000);
        for (uint32_t i = 0; i < 16; ++i) CHECK(mem_r8(to + 250000 + i) == 0xa5);
        if (n & 1) { inflate_whole_start(); (void)inflate_whole(ins[n], cut, to, 250000); for (uint32_t i = 0; i < 16; ++i) CHECK(mem_r8(to + 250000 + i) == 0xa5); }
        ins[n][at] = old;
    }
    CHECK(bad > 1000);
}

static void zip_part(int first) {           // zlib reads the files (zip_data.py)
    start();
    Ref state = native_pages(DEFLATE_BYTES), from = native_alloc(300000), to = native_alloc(600000), check = native_pages(INFLATE_BYTES), again = native_alloc(300000);
    int cases = 0;
    for (int n = first;; n += 2) {
        uint32_t bytes, raw;
        uint8_t *out = load(n, "out", &bytes);
        if (!out) break;
        uint8_t *kind = load(n, "txt", &raw);
        static const uint32_t levels[] = {0, 1, 6, 9}, pieces[] = {300000, 1000, 5, 40000}, rooms[] = {600000, 512, 3, 5000};
        uint32_t way = (uint32_t)n / 2 % 4, used = 0, made = 0;
        mem_write(from, out, bytes);
        deflate_start(state, levels[(uint32_t)n / 2 % 7 % 4], *kind == '0');
        for (bool done = false; !done;) {
            uint32_t left = bytes - used < pieces[way] ? bytes - used : pieces[way], had = left, room = rooms[way];
            Ref in = from + used;
            bool last = used + left == bytes;
            uint32_t flush = last ? DEF_FINISH : way == 1 && used % 5000 == 0 ? DEF_SYNC : way == 3 ? DEF_FULL : DEF_NO_FLUSH;
            done = deflate_run(state, &in, &left, to + made, &room, flush);
            used += had - left; made += rooms[way] - room;
            CHECK(in == from + used && made < 590000);
        }
        CHECK(used == bytes);
        static uint8_t all[600000];
        char path[400];
        mem_read(to, all, made);
        snprintf(path, sizeof path, "%s/back-%d.z", dir(), n);
        FILE *f = fopen(path, "wb");
        fwrite(all, 1, made, f);
        fclose(f);
        inflate_start(check, *kind == '0');
        const uint8_t *p = all;
        uint32_t left = made, room = 300000;
        CHECK(inflate_run(check, &p, &left, again, &room) == INF_DONE && !left && 300000 - room == bytes);
        check_bytes(again, out, bytes);
        free(out); free(kind);
        ++cases;
    }
    CHECK(cases == 32);
}
static void test_zip_wrapped(void) { zip_part(0); }
static void test_zip_raw(void) { zip_part(1); }

static void test_sums(void) {
    start();
    Ref at = native_alloc(9000);
    for (uint32_t i = 0; i < 9000; ++i) mem_w8(at + i, (uint8_t)(i * 31));
    mem_write(at, "123456789", 9);
    CHECK(crc32_of(0, at, 9) == 0xcbf43926 && adler32_of(1, at, 9) == 0x091e01de);
    uint32_t c = 0, a = 1;
    for (uint32_t i = 0; i < 9000; ++i) { c = crc32_byte(c, mem_r8(at + i)); a = adler32_byte(a, mem_r8(at + i)); }
    CHECK(c == crc32_of(0, at, 9000) && a == adler32_of(1, at, 9000) && crc32_of(crc32_of(0, at, 5000), at + 5000, 4000) == c);
}
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(unzip_wrapped), T(unzip_raw), T(damaged), T(zip_wrapped), T(zip_raw), T(sums)};
const int test_count = sizeof tests / sizeof *tests;
