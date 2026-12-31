// What even programs without the library's startup need: Object, System.arraycopy, Class basics, Float and Double bits.
#include "native.h"
#include "plat.h"

static NativeResult object_get_class(NativeCall *c) { return return_int(c, class_mirror(object_class(c->args[0]))); }
static NativeResult object_hash_code(NativeCall *c) { return return_int(c, object_hash(c->args[0])); }
static NativeResult object_clone(NativeCall *c) {
    Ref o = c->args[0], cls = object_class(o), copy;
    uint32_t flags = CLASS_GET(cls, FLAGS);
    if (!class_is_sub(cls, known[K_CLONEABLE])) {
        char name[512];
        sym_copy(CLASS_GET(cls, NAME), name, sizeof name);
        return vm_throw(c->thread, "java/lang/CloneNotSupportedException", dotted(name));
    }
    copy = flags & CF_ARRAY ? heap_array(cls, array_length(o)) : heap_object(cls);
    if (!copy) return throw_memory(c->thread);
    o = c->args[0];                                 // it may have moved
    uint32_t bytes = object_size(o);
    c->result[0] = copy;
    if (flags & CF_ARRAY && CLASS_GET(cls, TYPE) != 'L' && CLASS_GET(cls, TYPE) != '[') { mem_copy(copy + 8, o + 8, bytes - 8); return NAT_DONE; }
    if (is_new(copy)) { mem_copy(copy + 8, o + 8, bytes - 8); return NAT_DONE; }
    // An old copy has to remember references to new objects.
    if (flags & CF_ARRAY) { for (uint32_t i = 0, n = array_length(o); i < n; ++i) heap_store(copy, 12 + 4 * i, mem_r32(o + 12 + 4 * i)); return NAT_DONE; }
    mem_copy(copy + 8, o + 8, bytes - 8);
    Ref list = CLASS_GET(cls, REFS);
    for (uint32_t n = CLASS_GET(cls, REF_COUNT); n--; list += 4) heap_store(copy, mem_r32(list), mem_r32(o + mem_r32(list)));
    return NAT_DONE;
}
static NativeResult array_copy(NativeCall *c) {
    Ref from = c->args[0], to = c->args[2];
    int32_t i = (int32_t)c->args[1], j = (int32_t)c->args[3], n = (int32_t)c->args[4];
    if (!from || !to) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
    Ref a = object_class(from), b = object_class(to);
    if (!(CLASS_GET(a, FLAGS) & CF_ARRAY) || !(CLASS_GET(b, FLAGS) & CF_ARRAY)) return vm_throw(c->thread, "java/lang/ArrayStoreException", NULL);
    uint8_t s = (uint8_t)CLASS_GET(a, TYPE), t = (uint8_t)CLASS_GET(b, TYPE);
    bool refs = type_is_ref(s);
    if (refs != type_is_ref(t) || (!refs && s != t)) return vm_throw(c->thread, "java/lang/ArrayStoreException", NULL);
    if (i < 0 || j < 0 || n < 0 || (uint32_t)i + (uint32_t)n > array_length(from) || (uint32_t)j + (uint32_t)n > array_length(to)) return vm_throw(c->thread, "java/lang/ArrayIndexOutOfBoundsException", NULL);
    uint32_t size = type_size(s);
    Ref x = from + array_data(s) + size * (uint32_t)i, y = to + array_data(t) + size * (uint32_t)j;
    bool check = refs && !class_is_sub(CLASS_GET(a, ELEM), CLASS_GET(b, ELEM));
    if (!refs || (is_new(to) && !check)) { mem_copy(y, x, size * (uint32_t)n); return NAT_DONE; }
    Ref wanted = CLASS_GET(b, ELEM);
    if (from == to && i < j) { for (uint32_t k = (uint32_t)n; k--;) heap_store(y + 4 * k, 0, mem_r32(x + 4 * k)); return NAT_DONE; }
    for (uint32_t k = 0; k < (uint32_t)n; ++k) {
        Ref v = mem_r32(x + 4 * k);
        if (check && v && !is_instance(v, wanted)) return vm_throw(c->thread, "java/lang/ArrayStoreException", NULL);
        heap_store(y + 4 * k, 0, v);
    }
    return NAT_DONE;
}
static NativeResult same_bits(NativeCall *c) { c->result[0] = c->args[0]; c->result[1] = METHOD_GET(c->method, ARGS) > 1 ? c->args[1] : 0; return NAT_DONE; }
static NativeResult identity_hash(NativeCall *c) { return return_int(c, object_hash(c->args[0])); }
static NativeResult primitive(NativeCall *c) {
    char name[20];
    string_utf8(c->args[0], name, sizeof name);
    for (int i = 0; i < 128; ++i) if (primitive_class[i] && sym_is(CLASS_GET(primitive_class[i], NAME), name)) return return_int(c, class_mirror(primitive_class[i]));
    return vm_throw(c->thread, "java/lang/ClassNotFoundException", name);
}
static NativeResult no(NativeCall *c) { return return_int(c, 0); }
static NativeResult class_name(NativeCall *c) {
    char name[700], *end;
    Ref cls = mirror_class(c->args[0]);
    sym_copy(CLASS_GET(cls, NAME), name, sizeof name);
    dotted(name);
    if (CLASS_GET(cls, HOST) && (end = strrchr(name, '.'))) *end = '/';         // the library knows an anonymous class by that
    Ref s = string_new(name);
    return s ? return_int(c, s) : throw_memory(c->thread);
}
static NativeResult class_for_name(NativeCall *c) { // (name, initialize, loader, caller)
    if (!c->args[0]) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
    char name[700];
    string_utf8(c->args[0], name, sizeof name);
    bool wrong = false;
    for (char *p = name; *p; ++p) { if (*p == '/') wrong = true; if (*p == '.') *p = '/'; }
    if (c->threw) {                                 // the loader or the initializer failed
        Ref e = c->result[0], missing = class_find(sym("java/lang/NoClassDefFoundError"), 0);
        // Only a missing class with just this name becomes a ClassNotFoundException. For an array, its elements' class counts.
        char what[700] = "";
        Ref text = mem_r32(e + field_offset(known[K_THROWABLE], "detailMessage", "Ljava/lang/String;"));
        if (text) string_utf8(text, what, sizeof what);
        const char *wanted = name;
        while (*wanted == '[') ++wanted;
        size_t n = strlen(what);
        bool same = !strcmp(what, name) || (wanted > name && *wanted == 'L' && !strncmp(wanted + 1, what, n) && !strcmp(wanted + 1 + n, ";"));
        if (c->raw[0] || object_class(e) != missing || !same) return throw_object(c->thread, c->result[0]);
        Ref cause = mem_r32(c->result[0] + field_offset(known[K_THROWABLE], "cause", "Ljava/lang/Throwable;"));
        if (cause && cause != c->result[0]) return throw_object(c->thread, cause);
        return vm_throw(c->thread, "java/lang/ClassNotFoundException", dotted(what));
    }
    Ref cls = c->raw[0];
    if (!cls) {
        if (wrong) return throw_with(c->thread, sym("java/lang/ClassNotFoundException"), c->args[0], 0);
        if (!class_resolve(c->thread, sym(name), loader_number(c->args[2]), &cls)) return NAT_CALL;
        c->raw[0] = cls;
    }
    if (c->args[1] && !class_ready(c->thread, cls)) return NAT_CALL;
    return return_int(c, class_mirror(cls));
}
static NativeResult intern(NativeCall *c) { return return_int(c, string_intern(c->args[0])); }
// The class whose method called the method that asks, past the frames of reflection.
static bool of_reflection(Ref m) {
    Ref c = METHOD_GET(m, CLASS);
    if (METHOD_GET(m, FLAGS) & MF_HIDDEN) return true;
    if (sym_is(CLASS_GET(c, NAME), "java/lang/reflect/Method") && sym_is(METHOD_GET(m, NAME), "invoke")) return true;
    for (; c; c = CLASS_GET(c, SUPER)) if (sym_is(CLASS_GET(c, NAME), "sun/reflect/MethodAccessorImpl")) return true;
    return false;
}
static NativeResult caller_class(NativeCall *c) {
    Ref f = mem_r32(mem_r32(c->thread->frame + 4 * FR_PREV) + 4 * FR_PREV);
    int32_t depth = METHOD_GET(c->method, ARGS) ? (int32_t)c->args[0] - 1 : 1;       // the old form counts frames
    for (; f; f = mem_r32(f + 4 * FR_PREV)) if (!of_reflection(mem_r32(f + 4 * FR_METHOD)) && --depth <= 0) return return_int(c, class_mirror(METHOD_GET(mem_r32(f + 4 * FR_METHOD), CLASS)));
    return return_int(c, 0);
}
static NativeResult class_context(NativeCall *c) {      // SecurityManager: the classes of all running methods, the newest first
    uint32_t n = 0;
    Ref a = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass && !(a = heap_array(class_array_of(known[K_CLASS]), n))) return throw_memory(c->thread);
        n = 0;
        for (Ref f = c->thread->frame; f; f = mem_r32(f + 4 * FR_PREV)) {
            Ref m = mem_r32(f + 4 * FR_METHOD);
            if (METHOD_GET(m, ACCESS) & ACC_NATIVE || of_reflection(m)) continue;
            if (pass) heap_store(a, 12 + 4 * n, class_mirror(METHOD_GET(m, CLASS)));
            ++n;
        }
    }
    return return_int(c, a);
}
static const NativeEntry table[] = {
    {"java/lang/SecurityManager", "getClassContext", NULL, class_context},
    {"java/lang/Object", "getClass", NULL, object_get_class, false}, {"java/lang/Object", "hashCode", NULL, object_hash_code}, {"java/lang/Object", "clone", NULL, object_clone},
    {"java/lang/System", "arraycopy", NULL, array_copy}, {"java/lang/System", "identityHashCode", NULL, identity_hash},
    {"java/lang/Float", "floatToRawIntBits", NULL, same_bits}, {"java/lang/Float", "intBitsToFloat", NULL, same_bits},
    {"java/lang/Double", "doubleToRawLongBits", NULL, same_bits}, {"java/lang/Double", "longBitsToDouble", NULL, same_bits},
    {"java/lang/Class", "getPrimitiveClass", NULL, primitive}, {"java/lang/Class", "desiredAssertionStatus0", NULL, no}, {"java/lang/Class", "getName0", NULL, class_name},
    {"java/lang/Class", "forName0", NULL, class_for_name, true},
    {"sun/reflect/Reflection", "getCallerClass", NULL, caller_class}, {"sun/misc/VM", "initialize", NULL, native_nothing}, {"java/lang/String", "intern", NULL, intern},
};
void native_base_start(void) { native_table(table, sizeof table / sizeof *table); }
