#include "check.h"
#include "../../src/class.h"
#include "../../src/jar.h"
static char rt[600];
#define RT (snprintf(rt, sizeof rt, "%s/../../library/jre/lib/rt.jar", getenv("VM_CLASSES")), rt)
static void start(void) {
    static char path[300];
    snprintf(path, sizeof path, "%s/swap.bin", getenv("VM_TEST_DIR"));
    VmConfig c = {.frames = 16, .nursery_pages = 2, .heap_max = 64u << 20, .swap_path = path};
    mem_start(&c);
}
static bool named(Ref s, const char *text) { return s && sym_is(s, text); }
static Ref load(const char *name, uint32_t *length) { Ref b; if (!path_find(sym(name), true, &b, length)) { printf("no %s\n", name); exit(1); } return b; }

static void test_symbols(void) {
    start();
    CHECK(sym("java/lang/Object") == sym("java/lang/Object"));
    static Ref all[5000]; char t[20];
    for (int i = 0; i < 5000; ++i) { snprintf(t, 20, "n%d", i); all[i] = sym(t); }
    for (int i = 0; i < 5000; ++i) { snprintf(t, 20, "n%d", i); CHECK(sym(t) == all[i] && named(all[i], t)); }
    for (int i = 1; i < 5000; ++i) CHECK(all[i] != all[i - 1]);
}
static void test_jar_index(void) {
    start(); path_add(RT, true);
    Ref b; uint32_t n;
    CHECK(path_find(sym("java/lang/Object"), true, &b, &n) && n == 1497 && mem_r32(b) == 0xbebafeca);
    CHECK(path_find(sym("java/lang/String"), true, &b, &n)); CHECK(path_find(sym("sun/misc/Unsafe"), true, &b, &n));
    CHECK(!path_find(sym("missing/Name"), true, &b, &n));
}
static void test_parse_string(void) {
    start(); path_add(RT, true);
    uint32_t n; Ref b = load("java/lang/String", &n), c;
    CHECK(class_parse(b, n, sym("java/lang/String"), 0, &c) == DEFINE_OK);
    CHECK(named(CLASS_GET(c, SUPER_NAME), "java/lang/Object")); CHECK(CLASS_GET(c, IFACE_COUNT) == 3);
    bool value = false;
    for (uint32_t i = 0; i < CLASS_GET(c, FIELD_COUNT); ++i) { Ref f = class_field(c, i); value |= named(FIELD_GET(f, NAME), "value") && named(FIELD_GET(f, DESC), "[C"); }
    CHECK(value);
}
static void parse_part(uint32_t part, uint32_t parts) {
    start(); path_add(RT, true);
    uint32_t total = 0; char name[300]; JarEntry e;
    for (uint32_t i = 0; jar_entry(path_jar(1), i, &e); ++i) {
        CHECK(e.name_length < sizeof name && jar_text(path_jar(1), e.central + 46, name, e.name_length));
        name[e.name_length] = 0;
        if (strncmp(name, "java/lang", 9) && strncmp(name, "java/util", 9) && strncmp(name, "java/io", 7)) continue;
        size_t l = strlen(name);
        if (l < 6 || strcmp(name + l - 6, ".class")) continue;
        name[l - 6] = 0;
        if (total++ % parts != part) continue;
        uint32_t n; Ref b = load(name, &n), c;
        DefineResult r = class_parse(b, n, sym(name), 0, &c);
        if (r != DEFINE_OK) { printf("%s: %d\n", name, r); exit(1); }
        native_free(b);
    }
    CHECK(total == 1952);
}
static void test_parse_all_core_1(void) { parse_part(0, 3); }
static void test_parse_all_core_2(void) { parse_part(1, 3); }
static void test_parse_all_core_3(void) { parse_part(2, 3); }
static void test_damaged(void) {
    start(); path_add(RT, true);
    uint32_t n; Ref b = load("java/lang/Object", &n), c;
    for (uint32_t i = 0; i < n; ++i) CHECK(class_parse(b, i, sym("java/lang/Object"), 0, &c) == DEFINE_FORMAT);
    CHECK(class_parse(b, n, sym("java/lang/Object"), 0, &c) == DEFINE_OK);
    CHECK(class_parse(b, n, sym("Other"), 0, &c) == DEFINE_NAME);
    mem_w8(b + 7, 53);
    CHECK(class_parse(b, n, sym("java/lang/Object"), 0, &c) == DEFINE_VERSION);
}
static void test_noise(void) {      // changed bytes must never crash the reader
    start(); path_add(RT, true);
    uint32_t n; Ref b = load("java/lang/Object", &n), c; uint32_t r = 7;
    for (int i = 0; i < 4000; ++i) {
        r = r * 1664525u + 1013904223u;
        uint32_t at = b + 8 + (r >> 8) % (n - 8); uint8_t old = mem_r8(at);
        mem_w8(at, (uint8_t)(r >> 24)); (void)class_parse(b, n, sym("java/lang/Object"), 0, &c); mem_w8(at, old);
    }
}
static void test_missing_jar(void) { start(); path_add("no-such.jar", true); Ref b; uint32_t n; CHECK(!path_find(sym("A"), true, &b, &n)); }
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(symbols), T(jar_index), T(parse_string), T(parse_all_core_1), T(parse_all_core_2), T(parse_all_core_3), T(damaged), T(noise), T(missing_jar)};
const int test_count = sizeof tests / sizeof *tests;
