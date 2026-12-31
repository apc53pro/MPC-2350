#include "check.h"
#include "../../src/native.h"
#include "../../src/ops.h"
#include "../../src/jar.h"
static Ref keep;
static void start(uint32_t frames) {
    static char path[300];
    snprintf(path, sizeof path, "%s/swap.bin", getenv("VM_TEST_DIR"));
    VmConfig c = {.frames = frames, .nursery_pages = 2, .heap_max = 64u << 20, .swap_path = path};
    mem_start(&c); heap_start();
    path_add("C:/Program Files/Zulu/zulu-8/jre/lib/rt.jar", true); path_add(getenv("VM_CLASSES"), true);
    resolve_start(); exceptions_start(); native_base_start(); link_start(); throw_start();
    gc_root(&keep);
}
static uint32_t resident(Ref at, uint32_t pages) { uint32_t n = 0; while (pages--) { n += mem_resident(at); at += PAGE; } return n; }
static void test_data_not_read(void) {
    start(64);
    Ref bytes = class_array_of(primitive_class['B']);
    keep = heap_array(bytes, 1 << 20);
    for (uint32_t i = 0; i < 1 << 20; i += 4096) mem_w8(keep + 12 + i, (uint8_t)(i >> 12));
    for (uint32_t i = 0; i < 200; ++i) mem_w32(NATIVE_AT + 0x1000000 + i * PAGE, 1);
    CHECK(resident(keep, 256) == 0);
    gc_full(false);
    CHECK(resident(keep, 256) == 0);
    CHECK(gc_stats().full == 1 && gc_stats().live_bytes > 1 << 20);
    for (uint32_t i = 0; i < 1 << 20; i += 4096) CHECK(mem_r8(keep + 12 + i) == (uint8_t)(i >> 12));
    keep = 0; gc_full(false);
    CHECK(gc_stats().live_bytes < 1 << 20);
}
static void test_dead_page_not_written(void) {
    start(400);
    uint32_t used = heap_pages_used;
    Ref ints = class_array_of(primitive_class['I']);
    keep = heap_array(class_array_of(known[K_OBJECT]), 1000);
    for (uint32_t i = 0; i < 1000; ++i) { Ref a = heap_array(ints, 100); heap_store(keep, 12 + 4 * i, a); }
    gc_minor();
    CHECK(heap_pages_used > used + 90);
    uint64_t writes = mem_stats().writes;
    keep = 0; gc_full(false);
    CHECK(heap_pages_used <= used + 3); CHECK(mem_stats().writes == writes);
}
static void test_moves_once(void) {
    start(64);
    keep = heap_object(known[K_OBJECT]);
    CHECK(is_new(keep));
    uint32_t hash = object_hash(keep);
    gc_minor(); Ref at = keep;
    CHECK(!is_new(at)); gc_minor(); gc_full(false); CHECK(keep == at && object_hash(at) == hash && object_class(at) == known[K_OBJECT]);
}
static void test_compiled_allocations(void) {
    start(64);
    Ref object = known[K_OBJECT], refs = class_array_of(object);
    Ref ints = class_array_of(primitive_class['I']), wide = class_array_of(primitive_class['J']);
    Ref bytes = class_array_of(primitive_class['B']);
    gc_minor();
    uint32_t minor = gc_stats().minor;
    keep = heap_try_new(refs, 3, 'L');
    CHECK(keep && array_length(keep) == 3 && !mem_r32(keep + 12));
    Ref a = heap_try_new(object, CLASS_GET(object, SIZE), 0);
    Ref b = heap_try_new(wide, 2, 'J');
    Ref z = heap_try_new(ints, 0, 'I');
    CHECK(a && b && z && !((a | b | z) & 7));
    CHECK(!mem_r32(a + OBJ_FLAGS) && !array_length(z) && !mem_r64(b + 16));
    CHECK(object_size(b) == 32 && object_size(z) == 16);
    mem_w64(b + 24, UINT64_C(0x123456789abcdef0));
    heap_store(keep, 12, a); heap_store(keep, 16, b); heap_store(keep, 20, z);
    Ref top = nursery_top;
    CHECK(!heap_try_new(ints, UINT32_MAX, 'I') && !heap_try_new(wide, 0x20000001, 'J'));
    CHECK(!heap_try_new(ints, 510, 'I') && !heap_try_new(0, 1, 'B'));
    config.gc_always = true;
    CHECK(!heap_try_new(ints, 1, 'I'));
    config.gc_always = false;
    CHECK(nursery_top == top);
    // 2036 payload bytes fill exactly half a page with the header.
    for (int i = 0; i < 3; ++i) {
        Ref p = heap_try_new(bytes, 2036, 'B');
        CHECK(p && (p & (PAGE - 1)) <= PAGE / 2 && object_size(p) == PAGE / 2);
    }
    CHECK(nursery_top == nursery_end && !heap_try_new(ints, 1, 'I'));
    CHECK(gc_stats().minor == minor && is_new(keep));
    // The interpreter's retry collects, moves the whole graph and allocates.
    CHECK(heap_array(ints, 1) && gc_stats().minor == minor + 1 && !is_new(keep));
    CHECK(object_class(mem_r32(keep + 12)) == object);
    CHECK(mem_r64(mem_r32(keep + 16) + 24) == UINT64_C(0x123456789abcdef0));
    CHECK(object_class(mem_r32(keep + 20)) == ints && !array_length(mem_r32(keep + 20)));
}
// The bits before each call of T.<name> in method m
static void calls(const char *method, const char *desc, const char *name, uint32_t want, int32_t at_least) {
    Ref cls = class_find(sym("Merge"), 0), m = method_named(cls, method, desc);
    rewrite_method(m);
    int32_t seen = 0;
    for (uint32_t pc = 0, n = METHOD_GET(m, CODE_LEN); pc < n;) {
        uint32_t op = mem_r16(METHOD_GET(m, CODE) + 2 * pc) & 255;
        if (op == OP_INVOKESTATIC) {
            uint32_t cp = mem_r16(METHOD_GET(m, CODE) + 2 * pc + 2);
            if (sym_is(cp_value(cls, cp_value(cls, cp_value(cls, cp) & 0xffff) >> 16), name)) {
                uint32_t bits[FRAME_BITS];
                refmap_at(m, pc, bits); refmap_at(m, pc, bits);
                if (bits[0] != want) { printf("%s before %s: %x, wanted %x\n", method, name, bits[0], want); exit(1); }
                ++seen;
            }
        }
        pc += op_units[op];
    }
    CHECK(seen >= at_least);
}
static void test_refmap(void) {
    start(64);
    const char *a = "(ZLjava/lang/Object;)I", *b = "(Ljava/lang/Object;I)I";
    calls("merge", a, "i", 1 << 1, 1);                              // o; x is a number
    calls("merge", a, "s", 1 << 1 | 1 << 2 | 1 << 3, 1);            // o, x and the argument
    calls("merge", a, "l", 1 << 1, 1);                              // x was both
    calls("loop", b, "i", 1 << 0 | 1 << 2, 1);
    calls("loop", b, "s", 1 << 0 | 1 << 2 | 1 << 4, 1);
    calls("loop", b, "d", 1 << 0 | 1 << 2, 1);
    calls("loop", b, "l", 1 << 0 | 1 << 2 | 1 << 3, 1);             // in the handler, e too
}
#define T(n) {#n, test_##n, 0, NULL}
const Test tests[] = {T(data_not_read), T(dead_page_not_written), T(moves_once), T(compiled_allocations), T(refmap)};
const int test_count = sizeof tests / sizeof *tests;
