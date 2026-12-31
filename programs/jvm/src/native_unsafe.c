// sun.misc.Unsafe. An address is an object plus an offset, or for a null object an address in the VM's own space.
#include "native.h"

static uint32_t address(NativeCall *c) { return c->args[1] + c->args[2]; }                 // (object, long offset)
static bool raw(NativeCall *c) { return !c->args[1]; }
static NativeResult get1(NativeCall *c) { return return_int(c, (uint32_t)(int8_t)mem_r8(address(c))); }
static NativeResult get2(NativeCall *c) { return return_int(c, METHOD_GET(c->method, RETURN) == 'C' ? mem_r16(address(c)) : (uint32_t)(int16_t)mem_r16(address(c))); }
static NativeResult get4(NativeCall *c) { return return_int(c, mem_r32(address(c))); }
static NativeResult get8(NativeCall *c) { uint64_t v; if (raw(c)) mem_read(address(c), &v, 8); else v = mem_r64(address(c)); return return_long(c, v); }
static NativeResult put1(NativeCall *c) { mem_w8(address(c), (uint8_t)c->args[4]); return NAT_DONE; }
static NativeResult put2(NativeCall *c) { mem_w16(address(c), (uint16_t)c->args[4]); return NAT_DONE; }
static NativeResult put4(NativeCall *c) { mem_w32(address(c), c->args[4]); return NAT_DONE; }
static NativeResult put8(NativeCall *c) { uint64_t v = arg64(c->args + 4); if (raw(c)) mem_write(address(c), &v, 8); else mem_w64(address(c), v); return NAT_DONE; }
static NativeResult put_ref(NativeCall *c) { if (raw(c)) mem_w32(address(c), c->args[4]); else heap_store(c->args[1], c->args[2], c->args[4]); return NAT_DONE; }
// (long address): may be unaligned
static NativeResult read1(NativeCall *c) { return return_int(c, (uint32_t)(int8_t)mem_r8(c->args[1])); }
static NativeResult read2(NativeCall *c) { uint16_t v; mem_read(c->args[1], &v, 2); return return_int(c, METHOD_GET(c->method, RETURN) == 'C' ? v : (uint32_t)(int16_t)v); }
static NativeResult read4(NativeCall *c) { uint32_t v; mem_read(c->args[1], &v, 4); return return_int(c, v); }
static NativeResult read8(NativeCall *c) { uint64_t v; mem_read(c->args[1], &v, 8); return return_long(c, v); }
static NativeResult write1(NativeCall *c) { mem_w8(c->args[1], (uint8_t)c->args[3]); return NAT_DONE; }
static NativeResult write2(NativeCall *c) { uint16_t v = (uint16_t)c->args[3]; mem_write(c->args[1], &v, 2); return NAT_DONE; }
static NativeResult write4(NativeCall *c) { mem_write(c->args[1], c->args + 3, 4); return NAT_DONE; }
static NativeResult write8(NativeCall *c) { mem_write(c->args[1], c->args + 3, 8); return NAT_DONE; }

static NativeResult swap_int(NativeCall *c) { Ref a = address(c); bool same = mem_r32(a) == c->args[4]; if (same) mem_w32(a, c->args[5]); return return_int(c, same); }
static NativeResult swap_ref(NativeCall *c) { bool same = mem_r32(address(c)) == c->args[4]; if (same) heap_store(c->args[1], c->args[2], c->args[5]); return return_int(c, same); }
static NativeResult swap_long(NativeCall *c) { Ref a = address(c); bool same = mem_r64(a) == arg64(c->args + 4); if (same) mem_w64(a, arg64(c->args + 6)); return return_int(c, same); }

static Ref field_of(NativeCall *c, Ref *cls) {      // from a java.lang.reflect.Field
    Ref f = c->args[1], k = object_class(f);
    *cls = mirror_class(mem_r32(f + field_offset(k, "clazz", "Ljava/lang/Class;")));
    return class_field(*cls, mem_r32(f + field_offset(k, "slot", "I")));
}
static NativeResult field_place(NativeCall *c) { Ref cls, f = field_of(c, &cls); return return_long(c, FIELD_GET(f, OFFSET)); }
static NativeResult field_base(NativeCall *c) { Ref cls; field_of(c, &cls); return return_int(c, class_mirror(cls)); }
static NativeResult ensure(NativeCall *c) { return class_ready(c->thread, mirror_class(c->args[1])) ? NAT_DONE : NAT_CALL; }
static NativeResult should(NativeCall *c) { return return_int(c, CLASS_GET(mirror_class(c->args[1]), STATE) != S_READY); }
static NativeResult array_base(NativeCall *c) { return return_int(c, array_data((uint8_t)CLASS_GET(mirror_class(c->args[1]), TYPE))); }
static NativeResult array_scale(NativeCall *c) { return return_int(c, type_size((uint8_t)CLASS_GET(mirror_class(c->args[1]), TYPE))); }
static NativeResult four(NativeCall *c) { return return_int(c, 4); }
static NativeResult page(NativeCall *c) { return return_int(c, PAGE); }
static NativeResult instance(NativeCall *c) {
    Ref cls = mirror_class(c->args[1]);
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    Ref o = heap_object(cls);
    return o ? return_int(c, o) : throw_memory(c->thread);
}
static NativeResult allocate(NativeCall *c) {
    uint64_t n = arg64(c->args + 1);
    if (!n) return return_long(c, 0);
    Ref at = n >> 28 ? 0 : native_alloc((uint32_t)n);
    return at ? return_long(c, at) : vm_throw(c->thread, "java/lang/OutOfMemoryError", NULL);
}
static NativeResult release(NativeCall *c) { native_free(c->args[1]); return NAT_DONE; }
static NativeResult reallocate(NativeCall *c) {
    Ref old = c->args[1];
    uint64_t n = arg64(c->args + 3);
    if (!n) { native_free(old); return return_long(c, 0); }
    Ref at = n >> 28 ? 0 : native_alloc((uint32_t)n);
    if (!at) return vm_throw(c->thread, "java/lang/OutOfMemoryError", NULL);
    if (old) { uint32_t room = (1u << mem_r32(old - 8)) - 8; mem_copy(at, old, room < n ? room : (uint32_t)n); native_free(old); }
    return return_long(c, at);
}
static NativeResult fill(NativeCall *c) {           // (object, offset, bytes, value)
    uint32_t at = address(c), n = c->args[4];
    uint8_t v = (uint8_t)c->args[6];
    if (!v) mem_clear(at, n); else while (n--) mem_w8(at++, v);
    return NAT_DONE;
}
static NativeResult copy(NativeCall *c) { mem_copy(c->args[4] + c->args[5], c->args[1] + c->args[2], c->args[7]); return NAT_DONE; }     // only used for numbers
static NativeResult throw_it(NativeCall *c) { return throw_object(c->thread, c->args[1]); }
static NativeResult enter(NativeCall *c) { return lock_enter(c->thread, c->args[1]) ? NAT_DONE : NAT_WAIT; }
static NativeResult leave(NativeCall *c) { return lock_exit(c->thread, c->args[1]) ? NAT_DONE : vm_throw(c->thread, "java/lang/IllegalMonitorStateException", NULL); }

#define U "sun/misc/Unsafe"
#define BOTH(kind, letter, size) \
    {U, "get" kind, "(Ljava/lang/Object;J)" letter, get##size}, {U, "put" kind, "(Ljava/lang/Object;J" letter ")V", put##size}, \
    {U, "get" kind "Volatile", NULL, get##size}, {U, "put" kind "Volatile", NULL, put##size}
#define PLAIN(kind, letter, size) {U, "get" kind, "(J)" letter, read##size}, {U, "put" kind, "(J" letter ")V", write##size}
static const NativeEntry table[] = {
    BOTH("Boolean", "Z", 1), BOTH("Byte", "B", 1), BOTH("Char", "C", 2), BOTH("Short", "S", 2), BOTH("Int", "I", 4), BOTH("Float", "F", 4), BOTH("Long", "J", 8), BOTH("Double", "D", 8),
    PLAIN("Byte", "B", 1), PLAIN("Char", "C", 2), PLAIN("Short", "S", 2), PLAIN("Int", "I", 4), PLAIN("Float", "F", 4), PLAIN("Long", "J", 8), PLAIN("Double", "D", 8),
    {U, "getObject", NULL, get4}, {U, "getObjectVolatile", NULL, get4}, {U, "putObject", NULL, put_ref}, {U, "putObjectVolatile", NULL, put_ref},
    {U, "putOrderedObject", NULL, put_ref}, {U, "putOrderedInt", NULL, put4}, {U, "putOrderedLong", NULL, put8},
    {U, "compareAndSwapInt", NULL, swap_int}, {U, "compareAndSwapLong", NULL, swap_long}, {U, "compareAndSwapObject", NULL, swap_ref},
    {U, "objectFieldOffset", NULL, field_place}, {U, "staticFieldOffset", NULL, field_place}, {U, "staticFieldBase", NULL, field_base},
    {U, "ensureClassInitialized", NULL, ensure}, {U, "shouldBeInitialized", NULL, should}, {U, "arrayBaseOffset", NULL, array_base}, {U, "arrayIndexScale", NULL, array_scale},
    {U, "addressSize", NULL, four}, {U, "pageSize", NULL, page}, {U, "allocateInstance", NULL, instance},
    {U, "allocateMemory", NULL, allocate}, {U, "freeMemory", NULL, release}, {U, "reallocateMemory", NULL, reallocate}, {U, "setMemory", NULL, fill}, {U, "copyMemory", NULL, copy},
    {U, "throwException", NULL, throw_it}, {U, "loadFence", NULL, native_nothing}, {U, "storeFence", NULL, native_nothing}, {U, "fullFence", NULL, native_nothing},
    {U, "monitorEnter", NULL, enter}, {U, "monitorExit", NULL, leave},
};
void native_unsafe_start(void) { native_table(table, sizeof table / sizeof *table); }
