// java.lang.Class and java.lang.reflect.
#include "native.h"
#include "interp.h"
#include <stdio.h>

static Ref self(NativeCall *c) { return mirror_class(c->args[0]); }
static uint32_t big16(Ref at) { return (uint32_t)mem_r8(at) << 8 | mem_r8(at + 1); }
static Ref class_named(const char *name) { return class_find(sym(name), 0); }
static NativeResult full(NativeCall *c) { return throw_memory(c->thread); }
static NativeResult null_pointer(NativeCall *c) { return vm_throw(c->thread, "java/lang/NullPointerException", NULL); }
static NativeResult illegal(NativeCall *c, const char *text) { return vm_throw(c->thread, "java/lang/IllegalArgumentException", text); }
static void put(Ref o, const char *field, const char *desc, Ref v) { heap_store(o, field_offset(object_class(o), field, desc), v); }
static uint32_t get(Ref o, const char *field, const char *desc) { return mem_r32(o + field_offset(object_class(o), field, desc)); }
static Ref class_array(void) { return class_array_of(known[K_CLASS]); }

static const char *box_name(uint8_t t) {
    switch (t) { case 'Z': return "java/lang/Boolean"; case 'B': return "java/lang/Byte"; case 'C': return "java/lang/Character"; case 'S': return "java/lang/Short"; case 'I': return "java/lang/Integer";
                 case 'J': return "java/lang/Long"; case 'F': return "java/lang/Float"; default: return "java/lang/Double"; }
}
static uint8_t unboxed_type(Ref o) {                // 0: not a box
    static const char letters[] = "ZBCSIJFD";
    char name[100];
    sym_copy(CLASS_GET(object_class(o), NAME), name, sizeof name);
    if (strncmp(name, "java/lang/", 10) || CLASS_GET(object_class(o), LOADER)) return 0;
    for (const char *p = letters; *p; ++p) if (!strcmp(name, box_name((uint8_t)*p))) return (uint8_t)*p;
    return 0;
}
static uint32_t box_offset(uint8_t t) { char d[2] = {(char)t, 0}; return field_offset(class_named(box_name(t)), "value", d); }
static void load(Ref at, uint8_t t, uint32_t *v) {
    v[1] = 0;
    switch (t) {
    case 'Z': case 'B': v[0] = (uint32_t)(int8_t)mem_r8(at); break;
    case 'C': v[0] = mem_r16(at); break;
    case 'S': v[0] = (uint32_t)(int16_t)mem_r16(at); break;
    case 'J': case 'D': { uint64_t w = mem_r64(at); v[0] = (uint32_t)w; v[1] = (uint32_t)(w >> 32); break; }
    default: v[0] = mem_r32(at);
    }
}
static void store(Ref at, uint8_t t, const uint32_t *v) {
    switch (type_size(t)) { case 1: mem_w8(at, (uint8_t)v[0]); break; case 2: mem_w16(at, (uint16_t)v[0]); break; case 4: mem_w32(at, v[0]); break; default: mem_w64(at, arg64(v)); }
}
static Ref box(uint8_t t, const uint32_t *v) { Ref o = heap_object(class_named(box_name(t))); if (o) store(o + box_offset(t), t, v); return o; }
static bool widen(uint8_t from, uint8_t to, uint32_t *v) {      // as an assignment in Java would
    static const char order[] = "BSIJFD";
    if (from == to) return true;
    const char *a = strchr(order, from == 'C' ? 'S' : from), *b = strchr(order, to);
    if (!a || !b || a > b || from == 'Z' || (from == 'C' && a == b)) return false;
    if (to == 'S' || to == 'I') return true;
    int64_t n = from == 'J' ? (int64_t)arg64(v) : (int32_t)v[0];
    uint64_t w;
    if (to == 'J') w = (uint64_t)n;
    else if (to == 'F') { float f = from == 'J' ? (float)n : (float)(int32_t)n; memcpy(v, &f, 4); return true; }
    else { double d; if (from == 'F') { float f; memcpy(&f, v, 4); d = f; } else d = (double)n; memcpy(&w, &d, 8); }
    v[0] = (uint32_t)w; v[1] = (uint32_t)(w >> 32);
    return true;
}
static bool boxes_ready(NativeCall *c, uint8_t t) { return type_is_ref(t) || t == 'V' || class_ready(c->thread, class_named(box_name(t))); }

// ---- simple questions about a class ----

static NativeResult is_instance_of(NativeCall *c) { return return_int(c, is_instance(c->args[1], self(c))); }
static NativeResult is_assignable(NativeCall *c) {
    if (!c->args[1]) return null_pointer(c);
    Ref a = self(c), b = mirror_class(c->args[1]);
    return return_int(c, a == b || (!((CLASS_GET(a, FLAGS) | CLASS_GET(b, FLAGS)) & CF_PRIMITIVE) && class_is_sub(b, a)));
}
static NativeResult is_interface(NativeCall *c) { return return_int(c, !!(CLASS_GET(self(c), ACCESS) & ACC_INTERFACE)); }
static NativeResult is_array(NativeCall *c) { return return_int(c, !!(CLASS_GET(self(c), FLAGS) & CF_ARRAY)); }
static NativeResult is_primitive(NativeCall *c) { return return_int(c, !!(CLASS_GET(self(c), FLAGS) & CF_PRIMITIVE)); }
static NativeResult superclass(NativeCall *c) {
    Ref k = self(c), s = CLASS_GET(k, ACCESS) & ACC_INTERFACE ? 0 : CLASS_GET(k, SUPER);
    return return_int(c, s ? class_mirror(s) : 0);
}
static NativeResult component(NativeCall *c) { Ref k = self(c); return return_int(c, CLASS_GET(k, FLAGS) & CF_ARRAY ? class_mirror(CLASS_GET(k, ELEM)) : 0); }
static NativeResult interfaces(NativeCall *c) {
    uint32_t n = CLASS_GET(self(c), IFACE_COUNT);
    Ref a = heap_array(class_array(), n);
    if (!a) return full(c);
    for (uint32_t i = 0; i < n; ++i) heap_store(a, 12 + 4 * i, class_mirror(mem_r32(CLASS_GET(self(c), IFACES) + 4 * i)));
    return return_int(c, a);
}
// The class's own line in its InnerClasses attribute: {inner, outer, name, flags}. False: it is not a member of anything.
static bool inner_row(Ref k, uint32_t *row) {
    Ref a = CLASS_GET(k, INNER);
    if (!a) return false;
    for (uint32_t i = 0, n = big16(a + 4); i < n; ++i) {
        for (uint32_t j = 0; j < 4; ++j) row[j] = big16(a + 6 + 8 * i + 2 * j);
        if (row[0] && cp_value(k, row[0]) == CLASS_GET(k, NAME)) return true;
    }
    return false;
}
static NativeResult modifiers(NativeCall *c) {
    uint32_t row[4], k = self(c), flags = CLASS_GET(k, ACCESS);
    if (inner_row(k, row)) flags = row[3];
    if (CLASS_GET(k, FLAGS) & CF_ARRAY) {
        Ref e = k;
        while (CLASS_GET(e, FLAGS) & CF_ARRAY) e = CLASS_GET(e, ELEM);
        flags = ((inner_row(e, row) ? row[3] : CLASS_GET(e, ACCESS)) & 7) | ACC_FINAL | ACC_ABSTRACT;
    }
    return return_int(c, flags & ~(uint32_t)ACC_SUPER);
}
static NativeResult access_flags(NativeCall *c) { return return_int(c, CLASS_GET(self(c), ACCESS) & ~(uint32_t)ACC_SUPER); }
static NativeResult declaring_class(NativeCall *c) {
    uint32_t row[4], k = self(c);
    Ref outer;
    if (!inner_row(k, row) || !row[1]) return return_int(c, 0);
    return cp_class(c->thread, k, row[1], &outer) ? return_int(c, class_mirror(outer)) : NAT_CALL;
}
static NativeResult enclosing_method(NativeCall *c) {
    Ref k = self(c), a = CLASS_GET(k, ENCLOSING), outer;
    if (!a) return return_int(c, 0);
    uint32_t cls = big16(a + 4), method = big16(a + 6);
    if (!cp_class(c->thread, k, cls, &outer)) return NAT_CALL;
    if (!(c->keep[0] = heap_array(class_array_of(known[K_OBJECT]), 3))) return full(c);
    heap_store(c->keep[0], 12, class_mirror(outer));
    for (uint32_t i = 0; method && i < 2; ++i) {
        uint32_t nt = cp_value(k, method);
        Ref s = string_constant(cp_value(k, i ? nt & 0xffff : nt >> 16));
        if (!s) return full(c);
        heap_store(c->keep[0], 16 + 4 * i, s);
    }
    return return_int(c, c->keep[0]);
}
static NativeResult member_classes(NativeCall *c) {
    Ref k = self(c), a = CLASS_GET(k, INNER), inner;
    uint32_t n = a ? big16(a + 4) : 0, count = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass && !(c->keep[0] = heap_array(class_array(), count))) return full(c);
        count = 0;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t in = big16(a + 6 + 8 * i), out = big16(a + 8 + 8 * i);
            if (!out || cp_value(k, out) != CLASS_GET(k, NAME)) continue;
            if (!cp_class(c->thread, k, in, &inner)) return NAT_CALL;
            if (pass) heap_store(c->keep[0], 12 + 4 * count, class_mirror(inner));
            ++count;
        }
    }
    return return_int(c, c->keep[0]);
}
static NativeResult nothing(NativeCall *c) { return return_int(c, 0); }
static NativeResult class_signature(NativeCall *c) {
    Ref s = CLASS_GET(self(c), SIGNATURE);
    if (!s) return return_int(c, 0);
    s = string_from_sym(s);
    return s ? return_int(c, s) : full(c);
}
static Ref bytes_new(Ref kept) {                    // a byte[] of an attribute; 0 also when the heap is full
    uint32_t n = mem_r32(kept);
    Ref a = heap_array(class_array_of(primitive_class['B']), n);
    if (a) mem_copy(a + 12, kept + 4, n);
    return a;
}
static NativeResult class_annotations(NativeCall *c) {
    Ref a = CLASS_GET(self(c), ANNOTATIONS);
    if (!a) return return_int(c, 0);
    a = bytes_new(a);
    return a ? return_int(c, a) : full(c);
}
static NativeResult constant_pool(NativeCall *c) {
    Ref cls = class_named("sun/reflect/ConstantPool");
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    Ref o = heap_object(cls);
    if (!o) return full(c);
    put(o, "constantPoolOop", "Ljava/lang/Object;", c->args[0]);
    return return_int(c, o);
}
static bool pool_entry(NativeCall *c, uint32_t tag, Ref *cls) { *cls = mirror_class(c->args[1]); return c->args[2] < CLASS_GET(*cls, CP_COUNT) && cp_tag(*cls, c->args[2]) == tag; }
static NativeResult pool_utf8(NativeCall *c) {
    Ref k, s;
    if (!pool_entry(c, sym_is(METHOD_GET(c->method, NAME), "getUTF8At0") ? CP_UTF8 : CP_STRING, &k)) return illegal(c, "Wrong type at constant pool index");
    s = string_constant(cp_value(k, c->args[2]));
    return s ? return_int(c, s) : full(c);
}
static NativeResult pool_word(NativeCall *c) { Ref k; if (!pool_entry(c, METHOD_GET(c->method, RETURN) == 'I' ? CP_INT : CP_FLOAT, &k)) return illegal(c, "Wrong type at constant pool index"); return return_int(c, cp_value(k, c->args[2])); }
static NativeResult pool_long(NativeCall *c) { Ref k; if (!pool_entry(c, METHOD_GET(c->method, RETURN) == 'J' ? CP_LONG : CP_DOUBLE, &k)) return illegal(c, "Wrong type at constant pool index"); return return_long(c, cp_value(k, c->args[2]) | (uint64_t)cp_value(k, c->args[2] + 1) << 32); }
static NativeResult pool_size(NativeCall *c) { return return_int(c, CLASS_GET(mirror_class(c->args[1]), CP_COUNT)); }

// ---- fields, methods and constructors as objects ----

// The class for one type of a descriptor; moves *at past it. False: as class_ready.
static bool next_type(Thread *t, Ref *at, uint32_t loader, Ref *out) {
    Ref p = *at;
    uint8_t c = mem_r8(p);
    if (c != 'L' && c != '[') { *at = p + 1; *out = primitive_class[c]; return true; }
    Ref from = p;
    while (mem_r8(p) == '[') ++p;
    if (mem_r8(p) == 'L') while (mem_r8(p) != ';') ++p;
    ++p;
    Ref name = c == 'L' ? sym_from(from + 1, p - from - 2) : sym_from(from, p - from);
    if (!class_resolve(t, name, loader, out)) return false;
    *at = p;
    return true;
}
// The Class[] for a method's parameters in keep[slot]. False: something was pushed; `failed` tells whether to throw.
static bool parameter_types(NativeCall *c, Ref desc, uint32_t loader, uint32_t slot, Ref *result_class) {
    uint32_t n = 0;
    Ref p = sym_bytes(desc) + 1, k;
    for (; mem_r8(p) != ')'; ++n) if (!next_type(c->thread, &p, loader, &k)) return false;
    ++p;
    if (!next_type(c->thread, &p, loader, result_class)) return false;
    if (!(c->keep[slot] = heap_array(class_array(), n))) { throw_memory(c->thread); return false; }
    p = sym_bytes(desc) + 1;
    for (uint32_t i = 0; i < n; ++i) { next_type(c->thread, &p, loader, &k); heap_store(c->keep[slot], 12 + 4 * i, class_mirror(k)); }
    return true;
}
static bool put_optional(NativeCall *c, Ref o, const char *field, const char *desc, Ref value, bool text) {      // o is in keep[1]
    if (!value) return true;
    Ref v = text ? string_from_sym(value) : bytes_new(value);
    if (!v) { throw_memory(c->thread); return false; }
    (void)o;
    put(c->keep[1], field, desc, v);
    return true;
}
static NativeResult declared_fields(NativeCall *c) {
    Ref cls = self(c), type, array = class_array_of(class_named("java/lang/reflect/Field"));
    uint32_t n = CLASS_GET(cls, FIELD_COUNT), count = 0, loader = CLASS_GET(cls, LOADER);
    for (uint32_t i = 0; i < n; ++i) {              // first load all types: that may take several attempts
        Ref f = class_field(cls, i), p = sym_bytes(FIELD_GET(f, DESC));
        if (c->args[1] && !(FIELD_GET(f, ACCESS) & ACC_PUBLIC)) continue;
        if (!next_type(c->thread, &p, loader, &type)) return NAT_CALL;
        ++count;
    }
    if (!class_ready(c->thread, CLASS_GET(array, ELEM))) return NAT_CALL;
    if (!(c->keep[0] = heap_array(array, count))) return full(c);
    count = 0;
    for (uint32_t i = 0; i < n; ++i) {
        Ref f = class_field(cls, i), p = sym_bytes(FIELD_GET(f, DESC)), o, s;
        if (c->args[1] && !(FIELD_GET(f, ACCESS) & ACC_PUBLIC)) continue;
        if (!(o = c->keep[1] = heap_object(CLASS_GET(array, ELEM)))) return full(c);
        next_type(c->thread, &p, loader, &type);
        o = c->keep[1];
        put(o, "clazz", "Ljava/lang/Class;", class_mirror(cls));
        put(o, "type", "Ljava/lang/Class;", class_mirror(type));
        mem_w32(o + field_offset(object_class(o), "slot", "I"), i);
        mem_w32(o + field_offset(object_class(o), "modifiers", "I"), FIELD_GET(f, ACCESS) & 0xffff);
        if (!(s = string_constant(FIELD_GET(f, NAME)))) return full(c);
        put(c->keep[1], "name", "Ljava/lang/String;", s);
        if (!put_optional(c, o, "signature", "Ljava/lang/String;", FIELD_GET(f, SIGNATURE), true) || !put_optional(c, o, "annotations", "[B", FIELD_GET(f, ANNOTATIONS), false)) return NAT_THROW;
        heap_store(c->keep[0], 12 + 4 * count++, c->keep[1]);
    }
    return return_int(c, c->keep[0]);
}
static NativeResult declared_methods(NativeCall *c) {       // also constructors
    bool making = sym_is(METHOD_GET(c->method, NAME), "getDeclaredConstructors0");
    Ref cls = self(c), type, k, array = class_array_of(class_named(making ? "java/lang/reflect/Constructor" : "java/lang/reflect/Method"));
    uint32_t n = CLASS_GET(cls, FLAGS) & (CF_ARRAY | CF_PRIMITIVE) ? 0 : CLASS_GET(cls, METHOD_COUNT), loader = CLASS_GET(cls, LOADER), count = 0;
    if (!class_ready(c->thread, CLASS_GET(array, ELEM))) return NAT_CALL;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass && !(c->keep[0] = heap_array(array, count))) return full(c);
        count = 0;
        for (uint32_t i = 0; i < n; ++i) {
            Ref m = class_method(cls, i), o, s, throws = METHOD_GET(m, THROWS);
            uint32_t flags = METHOD_GET(m, FLAGS), thrown = throws ? big16(throws + 4) : 0;
            if (flags & MF_CLINIT || !(flags & MF_INIT) == making || (c->args[1] && !(METHOD_GET(m, ACCESS) & ACC_PUBLIC))) continue;
            if (!parameter_types(c, METHOD_GET(m, DESC), loader, 2, &type)) return NAT_CALL;
            for (uint32_t j = 0; j < thrown; ++j) if (!cp_class(c->thread, cls, big16(throws + 6 + 2 * j), &k)) return NAT_CALL;
            ++count;
            if (!pass) continue;
            if (!(c->keep[3] = heap_array(class_array(), thrown))) return full(c);
            for (uint32_t j = 0; j < thrown; ++j) { cp_class(c->thread, cls, big16(throws + 6 + 2 * j), &k); heap_store(c->keep[3], 12 + 4 * j, class_mirror(k)); }
            if (!(o = c->keep[1] = heap_object(CLASS_GET(array, ELEM)))) return full(c);
            put(o, "clazz", "Ljava/lang/Class;", class_mirror(cls));
            put(o, "parameterTypes", "[Ljava/lang/Class;", c->keep[2]);
            put(o, "exceptionTypes", "[Ljava/lang/Class;", c->keep[3]);
            mem_w32(o + field_offset(object_class(o), "slot", "I"), i);
            mem_w32(o + field_offset(object_class(o), "modifiers", "I"), METHOD_GET(m, ACCESS) & 0xffff);
            if (!making) {
                put(o, "returnType", "Ljava/lang/Class;", class_mirror(type));
                if (!(s = string_constant(METHOD_GET(m, NAME)))) return full(c);
                put(c->keep[1], "name", "Ljava/lang/String;", s);
            }
            if (!put_optional(c, o, "signature", "Ljava/lang/String;", METHOD_GET(m, SIGNATURE), true) || !put_optional(c, o, "annotations", "[B", METHOD_GET(m, ANNOTATIONS), false)
                || !put_optional(c, o, "parameterAnnotations", "[B", METHOD_GET(m, PARAM_ANNOTATIONS), false) || (!making && !put_optional(c, o, "annotationDefault", "[B", METHOD_GET(m, DEFAULT), false))) return NAT_THROW;
            heap_store(c->keep[0], 12 + 4 * (count - 1), c->keep[1]);
        }
    }
    return return_int(c, c->keep[0]);
}

// ---- calls ----

// Fills args from an Object[] as the method's parameter types want. Returns NULL or what is wrong.
static const char *unpack(Ref m, Ref list, uint32_t *args, uint32_t loader, Thread *t) {
    uint32_t n = 0, given = list ? array_length(list) : 0;
    Ref p = sym_bytes(METHOD_GET(m, DESC)) + 1, k;
    for (; mem_r8(p) != ')'; ++n) {
        uint8_t type = mem_r8(p);
        next_type(t, &p, loader, &k);
        if (n >= given) return "wrong number of arguments";
        Ref o = mem_r32(list + 12 + 4 * n);
        if (type_is_ref(type)) { if (o && !is_instance(o, k)) return "argument type mismatch"; *args++ = o; continue; }
        uint8_t from = o ? unboxed_type(o) : 0;
        uint32_t v[2];
        if (!from) return "argument type mismatch";
        load(o + box_offset(from), from, v);
        if (!widen(from, type, v)) return "argument type mismatch";
        *args++ = v[0];
        if (type_words(type) == 2) *args++ = v[1];
    }
    return n == given ? NULL : "wrong number of arguments";
}
static NativeResult wrap_thrown(NativeCall *c) { return throw_with(c->thread, sym("java/lang/reflect/InvocationTargetException"), 0, c->result[0]); }
static bool types_loaded(NativeCall *c, Ref m) {
    Ref p = sym_bytes(METHOD_GET(m, DESC)) + 1, k;
    while (mem_r8(p) != ')') if (!next_type(c->thread, &p, CLASS_GET(METHOD_GET(m, CLASS), LOADER), &k)) return false;
    return true;
}
static NativeResult invoke(NativeCall *c) {         // invoke0(Method, object, arguments). raw[0]: 1 after the call
    if (c->threw) return c->raw[0] ? wrap_thrown(c) : throw_object(c->thread, c->result[0]);
    Ref cls = mirror_class(get(c->args[0], "clazz", "Ljava/lang/Class;")), m = class_method(cls, get(c->args[0], "slot", "I"));
    uint8_t type = (uint8_t)METHOD_GET(m, RETURN);
    if (c->raw[0]) {
        if (type_is_ref(type)) return NAT_DONE;
        if (type == 'V') return return_int(c, 0);
        uint32_t v[2] = {c->result[0], c->result[1]};
        Ref o = box(type, v);
        return o ? return_int(c, o) : full(c);
    }
    bool fixed = METHOD_GET(m, ACCESS) & ACC_STATIC;
    if (!types_loaded(c, m) || !boxes_ready(c, type)) return NAT_CALL;
    uint32_t args[256];
    if (fixed) { if (!class_ready(c->thread, cls)) return NAT_CALL; }
    else {
        if (!c->args[1]) return null_pointer(c);
        if (!is_instance(c->args[1], cls)) return illegal(c, "object is not an instance of declaring class");
        args[0] = c->args[1];
        if (METHOD_GET(m, ACCESS) & ACC_PRIVATE) {}
        else if (CLASS_GET(cls, ACCESS) & ACC_INTERFACE) { if (!(m = interface_target(c->thread, object_class(args[0]), m))) return NAT_THROW; }
        else if (METHOD_GET(m, VINDEX) != 0xffffffff) m = mem_r32(CLASS_GET(object_class(args[0]), VTABLE) + 4 * METHOD_GET(m, VINDEX));
    }
    const char *wrong = unpack(m, c->args[2], args + !fixed, CLASS_GET(METHOD_GET(m, CLASS), LOADER), c->thread);
    if (wrong) return illegal(c, wrong);
    c->raw[0] = 1;
    frame_push(c->thread, m, args);
    return NAT_CALL;
}
static NativeResult construct(NativeCall *c) {      // newInstance0(Constructor, arguments)
    if (c->threw) return c->raw[0] ? wrap_thrown(c) : throw_object(c->thread, c->result[0]);
    if (c->raw[0]) return return_int(c, c->keep[0]);
    Ref cls = mirror_class(get(c->args[0], "clazz", "Ljava/lang/Class;")), m = class_method(cls, get(c->args[0], "slot", "I"));
    if (CLASS_GET(cls, ACCESS) & ACC_ABSTRACT) return vm_throw(c->thread, "java/lang/InstantiationException", NULL);
    if (!types_loaded(c, m) || !class_ready(c->thread, cls)) return NAT_CALL;
    if (!(c->keep[0] = heap_object(cls))) return full(c);
    uint32_t args[256];
    args[0] = c->keep[0];
    const char *wrong = unpack(m, c->args[1], args + 1, CLASS_GET(cls, LOADER), c->thread);
    if (wrong) return illegal(c, wrong);
    c->raw[0] = 1;
    frame_push(c->thread, m, args);
    return NAT_CALL;
}

// ---- java.lang.reflect.Array ----

static bool array_place(NativeCall *c, Ref *at, uint8_t *type) {     // args: array, index. False: thrown
    Ref a = c->args[0];
    if (!a) { null_pointer(c); return false; }
    if (!(CLASS_GET(object_class(a), FLAGS) & CF_ARRAY)) { illegal(c, "Argument is not an array"); return false; }
    *type = (uint8_t)CLASS_GET(object_class(a), TYPE);
    if (c->args[1] >= array_length(a)) { vm_throw(c->thread, "java/lang/ArrayIndexOutOfBoundsException", NULL); return false; }
    *at = a + array_data(*type) + type_size(*type) * c->args[1];
    return true;
}
static NativeResult array_length_of(NativeCall *c) {
    Ref a = c->args[0];
    if (!a) return null_pointer(c);
    return CLASS_GET(object_class(a), FLAGS) & CF_ARRAY ? return_int(c, array_length(a)) : illegal(c, "Argument is not an array");
}
static NativeResult array_get(NativeCall *c) {
    Ref at;
    uint8_t type, want = (uint8_t)METHOD_GET(c->method, RETURN);
    if (!array_place(c, &at, &type)) return NAT_THROW;
    uint32_t v[2];
    if (type_is_ref(want)) {
        if (type_is_ref(type)) return return_int(c, mem_r32(at));
        if (!boxes_ready(c, type)) return NAT_CALL;
        load(at, type, v);
        Ref o = box(type, v);
        return o ? return_int(c, o) : full(c);
    }
    if (type_is_ref(type)) return illegal(c, "Argument is not an array of primitive type");
    load(at, type, v);
    if (!widen(type, want, v)) return illegal(c, "argument type mismatch");
    return return_long(c, arg64(v));
}
static NativeResult array_set(NativeCall *c) {
    Ref at;
    uint8_t type, from = mem_r8(sym_bytes(METHOD_GET(c->method, DESC)) + 20);     // (Ljava/lang/Object;I?
    if (!array_place(c, &at, &type)) return NAT_THROW;
    uint32_t v[2] = {c->args[2], METHOD_GET(c->method, ARGS) > 3 ? c->args[3] : 0};
    if (from == 'L') {
        if (type_is_ref(type)) {
            if (v[0] && !is_instance(v[0], CLASS_GET(object_class(c->args[0]), ELEM))) return illegal(c, "array element type mismatch");
            heap_store(at, 0, v[0]);
            return NAT_DONE;
        }
        from = v[0] ? unboxed_type(v[0]) : 0;
        if (!from) return illegal(c, "argument type mismatch");
        load(v[0] + box_offset(from), from, v);
    }
    if (type_is_ref(type) || !widen(from, type, v)) return illegal(c, "argument type mismatch");
    store(at, type, v);
    return NAT_DONE;
}
static NativeResult array_new(NativeCall *c) {
    if (!c->args[0]) return null_pointer(c);
    Ref k = mirror_class(c->args[0]);
    if (k == primitive_class['V']) return illegal(c, NULL);
    if ((int32_t)c->args[1] < 0) return vm_throw(c->thread, "java/lang/NegativeArraySizeException", NULL);
    Ref a = heap_array(class_array_of(k), c->args[1]);
    return a ? return_int(c, a) : full(c);
}
static NativeResult array_multi(NativeCall *c) {
    if (!c->args[0] || !c->args[1]) return null_pointer(c);
    uint32_t n = array_length(c->args[1]), sizes[255];
    Ref k = mirror_class(c->args[0]);
    if (!n || n > 255 || k == primitive_class['V']) return illegal(c, "Wrong number of dimensions");
    mem_read(c->args[1] + 12, sizes, 4 * n);
    for (uint32_t i = 0; i < n; ++i) k = class_array_of(k);
    Ref a;
    return multi_array(c->thread, k, sizes, n, &a) ? return_int(c, a) : NAT_THROW;
}

#define K "java/lang/Class"
#define A "java/lang/reflect/Array"
#define P "sun/reflect/ConstantPool"
static const NativeEntry table[] = {
    {K, "isInstance", NULL, is_instance_of}, {K, "isAssignableFrom", NULL, is_assignable}, {K, "isInterface", NULL, is_interface}, {K, "isArray", NULL, is_array}, {K, "isPrimitive", NULL, is_primitive},
    {K, "getSuperclass", NULL, superclass}, {K, "getComponentType", NULL, component}, {K, "getInterfaces0", NULL, interfaces}, {K, "getModifiers", NULL, modifiers},
    {K, "getDeclaringClass0", NULL, declaring_class}, {K, "getEnclosingMethod0", NULL, enclosing_method}, {K, "getDeclaredClasses0", NULL, member_classes},
    {K, "getSigners", NULL, nothing}, {K, "setSigners", NULL, native_nothing}, {K, "getRawTypeAnnotations", NULL, nothing},
    {K, "getGenericSignature0", NULL, class_signature}, {K, "getRawAnnotations", NULL, class_annotations}, {K, "getConstantPool", NULL, constant_pool},
    {K, "getDeclaredFields0", NULL, declared_fields}, {K, "getDeclaredMethods0", NULL, declared_methods}, {K, "getDeclaredConstructors0", NULL, declared_methods},
    {P, "getUTF8At0", NULL, pool_utf8}, {P, "getStringAt0", NULL, pool_utf8}, {P, "getIntAt0", NULL, pool_word}, {P, "getFloatAt0", NULL, pool_word}, {P, "getLongAt0", NULL, pool_long}, {P, "getDoubleAt0", NULL, pool_long}, {P, "getSize0", NULL, pool_size},
    {"sun/reflect/Reflection", "getClassAccessFlags", NULL, access_flags}, {"java/lang/reflect/Executable", "getParameters0", NULL, nothing},
    {"java/lang/reflect/Executable", "getTypeAnnotationBytes0", NULL, nothing}, {"java/lang/reflect/Field", "getTypeAnnotationBytes0", NULL, nothing},
    {"sun/reflect/NativeMethodAccessorImpl", "invoke0", NULL, invoke, true}, {"sun/reflect/NativeConstructorAccessorImpl", "newInstance0", NULL, construct, true},
    {A, "getLength", NULL, array_length_of}, {A, "get", NULL, array_get}, {A, "getBoolean", NULL, array_get}, {A, "getByte", NULL, array_get}, {A, "getChar", NULL, array_get}, {A, "getShort", NULL, array_get},
    {A, "getInt", NULL, array_get}, {A, "getLong", NULL, array_get}, {A, "getFloat", NULL, array_get}, {A, "getDouble", NULL, array_get},
    {A, "set", NULL, array_set}, {A, "setBoolean", NULL, array_set}, {A, "setByte", NULL, array_set}, {A, "setChar", NULL, array_set}, {A, "setShort", NULL, array_set},
    {A, "setInt", NULL, array_set}, {A, "setLong", NULL, array_set}, {A, "setFloat", NULL, array_set}, {A, "setDouble", NULL, array_set},
    {A, "newArray", NULL, array_new}, {A, "multiNewArray", NULL, array_multi},
};
void native_reflect_start(void) { native_table(table, sizeof table / sizeof *table); }
