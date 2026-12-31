#include "check.h"
#include "../../src/files.h"
#include <unistd.h>

extern int64_t plat_room;               // plat_pc.c: bytes until the card is full
static char folder[PATH_BYTES];
static void start(void) {
    snprintf(folder, sizeof folder, "%s", getenv("VM_TEST_DIR"));
    for (char *p = folder; *p; ++p) if (*p == '\\') *p = '/';
    files_folder(folder[1] == ':' ? folder + 2 : folder);
}
static uint32_t on_card(const char *name) { char p[PATH_BYTES]; PathKind k; uint32_t n = 0; file_full_path(name, p); plat_path(p, &k, &n); return n; }

static void test_bytes(void) {
    start();
    int fd = file_open("a.bin", FO_WRITE | FO_CREATE | FO_EMPTY);
    CHECK(fd >= 3);
    for (int i = 0; i < 10000; ++i) { uint8_t b = (uint8_t)(i * 7); CHECK(file_write(fd, &b, 1) == 1); }
    CHECK(file_size(fd) == 10000 && file_close(fd) == 0 && file_writes <= 3 && on_card("a.bin") == 10000);
    fd = file_open("a.bin", 0);
    for (int i = 0; i < 10000; ++i) { uint8_t b; CHECK(file_read(fd, &b, 1) == 1 && b == (uint8_t)(i * 7)); }
    uint8_t b;
    CHECK(file_read(fd, &b, 1) == 0 && file_reads == 3 && file_position(fd) == 10000);
    CHECK(file_write(fd, &b, 1) == -E_BAD_FD && file_close(fd) == 0 && file_close(fd) == -E_BAD_FD);
}
static void test_same_file(void) {
    start();
    char got[10] = "";
    int a = file_open("a.txt", FO_READ_WRITE | FO_CREATE), b = file_open("./x/../A.TXT", 0);
    CHECK(a >= 3 && b >= 3 && a != b);
    CHECK(file_write(a, "hello", 5) == 5 && file_size(b) == 5 && file_read(b, got, 9) == 5 && !strcmp(got, "hello"));
    CHECK(file_write_at(a, 1, "E", 1) == 1 && file_read_at(b, 0, got, 9) == 5 && !strcmp(got, "hEllo") && file_position(a) == 5);
    CHECK(!file_close(b) && !file_close(a) && !file_rename("a.txt", "b.txt") && on_card("b.txt") == 5);
}
static bool there(const char *name) { char p[PATH_BYTES]; PathKind k; uint32_t n; file_full_path(name, p); return !plat_path(p, &k, &n) && k != PATH_NONE; }
static void test_deleted_open(void) {     // as on Linux: the name is gone, the open file lives on
    start();
    char got[8]; PathKind k; uint32_t n;
    int fd = file_open("gone", FO_READ_WRITE | FO_CREATE);
    CHECK(file_write(fd, "abc", 3) == 3 && !file_remove("GONE") && file_remove("gone") == -E_MISSING && !file_info("gone", &k, &n) && k == PATH_NONE && !there("gone"));
    CHECK(file_open("gone", 0) == -E_MISSING && file_read_at(fd, 0, got, 4) == 3 && file_write(fd, "d", 1) == 1);
    int again = file_open("gone", FO_READ_WRITE | FO_CREATE | FO_NEW);        // another file with the old name
    CHECK(again >= 3 && file_size(again) == 0 && file_write(again, "xy", 2) == 2 && file_read_at(fd, 0, got, 8) == 4 && !memcmp(got, "abcd", 4));
    CHECK(!file_remove("gone") && !file_close(fd) && !file_close(again) && !there("gone"));
    CHECK(file_entry(".", 0, got, sizeof got) == 0);            // nothing is left
    fd = file_open("gone", FO_WRITE | FO_CREATE);
    CHECK(fd >= 3 && !file_close(fd) && !file_info("gone", &k, &n) && k == PATH_FILE);
    fd = file_open("gone", 0);
    CHECK(!file_remove("gone"));
    files_end();
    CHECK(file_entry(".", 0, got, sizeof got) == 0);
    CHECK(!file_make_folder("d") && (fd = file_open("d/in", FO_WRITE | FO_CREATE)) >= 3 && !file_remove("d/in") && !file_remove("d") && !file_close(fd));
}
static void test_renamed_open(void) {
    start();
    char got[8] = "";
    int old = file_open("set.txt", FO_READ_WRITE | FO_CREATE), new = file_open("set.tmp", FO_READ_WRITE | FO_CREATE);
    CHECK(file_write(old, "old", 3) == 3 && file_write(new, "new!", 4) == 4);
    CHECK(!file_rename("set.tmp", "set.txt") && !there("set.tmp"));                 // onto an open file, and open itself
    CHECK(file_read_at(old, 0, got, 8) == 3 && !memcmp(got, "old", 3) && file_write(new, "!", 1) == 1);
    CHECK(!file_close(old) && !file_close(new) && on_card("set.txt") == 5);
    int fd = file_open("SET.txt", 0);
    CHECK(!file_rename("set.txt", "Set.txt") && !file_remove("set.txt") && file_read_at(fd, 0, got, 8) == 5 && !memcmp(got, "new!!", 5) && !file_close(fd) && !there("set.txt"));
    CHECK(!file_make_folder("a") && !file_make_folder("a/b") && (fd = file_open("a/b/log", FO_WRITE | FO_CREATE)) >= 3 && file_write(fd, "1", 1) == 1);
    CHECK(!file_rename("A", "c") && file_write(fd, "2", 1) == 1 && !file_close(fd) && on_card("c/b/log") == 2 && !there("a"));
    PathKind k; uint32_t n;
    CHECK((fd = file_open("c/x", FO_WRITE | FO_CREATE)) >= 3 && file_write(fd, "1", 1) == 1 && file_rename("c/x", "no/x") < 0 && file_write(fd, "2", 1) == 1 && !file_close(fd) && !file_info("c/x", &k, &n) && n == 2);
}
static void test_beyond(void) {
    start();
    static uint8_t got[12000];
    int fd = file_open("gap.bin", FO_READ_WRITE | FO_CREATE);
    CHECK(!file_seek(fd, 9000) && file_size(fd) == 0 && file_write(fd, "x", 1) == 1 && file_size(fd) == 9001);
    CHECK(file_read_at(fd, 0, got, sizeof got) == 9001 && got[9000] == 'x');
    for (int i = 0; i < 9000; ++i) CHECK(!got[i]);
}
static void test_resize(void) {
    start();
    static uint8_t some[10000], got[13000];
    for (int i = 0; i < 10000; ++i) some[i] = (uint8_t)(i ^ i >> 8);
    int fd = file_open("r.bin", FO_READ_WRITE | FO_CREATE);
    CHECK(file_write(fd, some, 10000) == 10000 && !file_resize(fd, 5000) && file_size(fd) == 5000 && file_read_at(fd, 0, got, 13000) == 5000 && !memcmp(got, some, 5000));
    CHECK(!file_sync(fd) && on_card("r.bin") == 5000);
    CHECK(!file_resize(fd, 12000) && file_read_at(fd, 0, got, 13000) == 12000 && !memcmp(got, some, 5000));
    for (int i = 5000; i < 12000; ++i) CHECK(!got[i]);
    CHECK(!file_resize(fd, 0) && file_size(fd) == 0 && !file_close(fd) && on_card("r.bin") == 0);
    char name[PATH_BYTES]; int n = 0;
    while (file_entry(".", (uint32_t)n, name, sizeof name) == 1) ++n;
    CHECK(n == 1);                      // no second file is left
}
static void test_full(void) {
    start();
    int fd = file_open("f.bin", FO_WRITE | FO_CREATE), bad = 0;
    CHECK(fd >= 3);
    plat_room = 5000;
    for (int i = 0; i < 40000 && !bad; ++i) bad = file_write(fd, "y", 1) == -E_FULL;
    CHECK(bad);
    fd = file_open("g.bin", FO_WRITE | FO_CREATE);
    plat_room = 0;
    CHECK(file_write(fd, "y", 1) == 1 && file_close(fd) == -E_FULL);
    // another file needs the memory: the owner hears of the failure
    int owner = file_open("h.bin", FO_WRITE | FO_CREATE), other = file_open("f.bin", 0);
    char c;
    CHECK(file_write(owner, "y", 1) == 1 && other >= 3);
    plat_room = 1 << 20;
    int big = file_open("big.bin", FO_READ_WRITE | FO_CREATE);
    CHECK(!file_resize(big, 40000));
    CHECK(file_write(owner, "y", 1) == 1);
    CHECK(!file_sync(big));
    plat_room = 0;
    for (uint32_t i = 0; i < 40000; i += 4096) CHECK(file_read_at(big, i, &c, 1) == 1);
    CHECK(file_write(owner, "y", 1) == -E_FULL && file_close(owner) == 0);
}
static void test_names(void) {
    start();
    PathKind k; uint32_t n; char full[PATH_BYTES], root[PATH_BYTES];
    CHECK(!file_full_path("/a//b/./c/../d/", full) && !strcmp(full, "/a/b/d") && !file_full_path("/../..", full) && !strcmp(full, "/"));
    CHECK(!file_full_path("", root) && !file_full_path("z", full) && !strncmp(full, root, strlen(root)) && !strcmp(full + strlen(root), "/z"));
    memset(full, 'a', 255); full[255] = 0;
    char longer[400]; memset(longer, 'a', 399); longer[399] = 0;
    CHECK(file_open(longer, 0) == -E_NAME);
    CHECK(file_open("none", 0) == -E_MISSING && file_open("no/folder", FO_WRITE | FO_CREATE) == -E_MISSING && !file_info("none", &k, &n) && k == PATH_NONE);
    CHECK(file_make_folder("no/d") == -E_MISSING && !file_info("no", &k, &n) && k == PATH_NONE);
    CHECK(!file_make_folder("d") && file_make_folder("d") == -E_EXISTS && file_open("d", 0) == -E_FOLDER && !file_info("d", &k, &n) && k == PATH_FOLDER);
    int fd = file_open("d/one", FO_WRITE | FO_CREATE | FO_NEW);
    CHECK(fd >= 3 && file_open("d/one", FO_WRITE | FO_CREATE | FO_NEW) == -E_EXISTS && !file_close(fd));
    CHECK(file_remove("d") == -E_NOT_EMPTY && file_remove("none") == -E_MISSING);
    fd = file_open("two", FO_WRITE | FO_CREATE);
    CHECK(file_write(fd, "22", 2) == 2 && !file_close(fd) && !file_rename("two", "d/one") && on_card("d/one") == 2 && file_rename("two", "x") == -E_MISSING);
    CHECK(file_rename("d/one", "d/ONE") == 0 && on_card("d/one") == 2);
    CHECK(!file_remove("d/one") && !file_remove("d"));
    fd = file_open("end", FO_WRITE | FO_CREATE);
    CHECK(file_write(fd, "ab", 2) == 2 && on_card("end") == 0);
    files_end();
    CHECK(on_card("end") == 2);
}
static void test_many(void) {
    start();
    enum { MOST = 288 };                // Minecraft keeps up to 256 region files open
    int fd[MOST]; char name[20];
    for (int i = 0; i < MOST; ++i) { snprintf(name, sizeof name, "m%d", i); fd[i] = file_open(name, FO_WRITE | FO_CREATE); CHECK(fd[i] >= 3 && file_write(fd[i], name, 2) == 2); }
    CHECK(file_open("more", FO_WRITE | FO_CREATE) == -E_MANY);
    for (int i = 0; i < MOST; ++i) CHECK(!file_close(fd[i]));
    for (int i = 0; i < MOST; ++i) { snprintf(name, sizeof name, "m%d", i); CHECK(on_card(name) == 2); }
}
static void test_random_bytes(void) {
    start();
    uint8_t a[64], b[64]; int fd = file_open("/dev/urandom", 0);
    CHECK(file_read(fd, a, 64) == 64 && file_read(fd, b, 64) == 64 && memcmp(a, b, 64) && file_size(fd) == 0 && !file_close(fd));
    PathKind k; uint32_t n; CHECK(!file_info("/dev/random", &k, &n) && k == PATH_FILE);
}
static uint32_t seed = 12345;
static uint32_t pick(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
static void test_model(void) {
    start();
    enum { COUNT = 6, MOST = 30000 };
    static uint8_t want[COUNT][MOST * 2], some[9000], got[9000];
    uint32_t size[COUNT] = {0}, at[COUNT] = {0}; int fd[COUNT]; char name[20];
    for (int i = 0; i < COUNT; ++i) { snprintf(name, sizeof name, "f%d", i); fd[i] = file_open(name, FO_READ_WRITE | FO_CREATE); }
    for (int step = 0; step < 15000; ++step) {
        uint32_t f = pick(COUNT), n = pick(10) ? pick(40) : pick(9000);
        switch (pick(12)) {
        case 0: at[f] = pick(MOST); CHECK(!file_seek(fd[f], at[f])); break;
        case 1: case 2: case 3: case 4: case 5:
            if (at[f] + n > MOST) break;
            for (uint32_t i = 0; i < n; ++i) some[i] = (uint8_t)pick(256);
            CHECK(file_write(fd[f], some, n) == (int)n);
            if (n) { if (at[f] > size[f]) memset(want[f] + size[f], 0, at[f] - size[f]); memcpy(want[f] + at[f], some, n); at[f] += n; if (at[f] > size[f]) size[f] = at[f]; }
            break;
        case 6: case 7: case 8: case 9: {
            uint32_t there = at[f] >= size[f] ? 0 : size[f] - at[f] < n ? size[f] - at[f] : n;
            CHECK(file_read(fd[f], got, n) == (int)there && !memcmp(got, want[f] + at[f], there)); at[f] += there; break; }
        case 10: if (!pick(30)) { uint32_t s = pick(MOST); CHECK(!file_resize(fd[f], s)); if (s > size[f]) memset(want[f] + size[f], 0, s - size[f]); size[f] = s; if (at[f] > s) at[f] = s; } break;
        default: if (!pick(20)) { snprintf(name, sizeof name, "f%u", f); CHECK(!file_sync(fd[f]) && on_card(name) == size[f]); if (!pick(3)) { CHECK(!file_close(fd[f])); fd[f] = file_open(name, FO_READ_WRITE); at[f] = 0; CHECK(fd[f] >= 3); } }
        }
        CHECK(file_size(fd[f]) == size[f] && file_position(fd[f]) == at[f]);
    }
}
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(bytes), T(same_file), T(deleted_open), T(renamed_open), T(beyond), T(resize), T(full), T(names), T(many), T(random_bytes), T(model)};
const int test_count = sizeof tests / sizeof *tests;
