#include "handles.h"
#include <stdio.h>

#define INVOKE "java/lang/invoke/"
static const char LINK[] = INVOKE "VmLink", NATIVES[] = INVOKE "MethodHandleNatives", MEMBER[] = INVOKE "MemberName", HANDLE[] = INVOKE "MethodHandle";
static Ref named(const char *name) { return class_find(sym(name), 0); }
static NativeResult null_pointer(NativeCall *c) { return vm_throw(c->thread, "java/lang/NullPointerException", NULL); }

// ---- sites: a table in the classes' memory, which grows ----

static Ref sites;                               // {method, object}
static uint32_t site_count = 1, site_room;      // 0 is no site
static uint32_t site_new(Ref method, Ref object) {
    if (site_count >= site_room) {
        uint32_t room = site_room ? 2 * site_room : 64;
        Ref more = class_alloc(8 * room);
        if (site_room) mem_copy(more, sites, 8 * site_room);
        sites = more; site_room = room;
    }
    mem_w32(sites + 8 * site_count, method); mem_w32(sites + 8 * site_count + 4, object);
    return site_count++;
}
Ref site_method(uint32_t i) { return mem_r32(sites + 8 * i); }
Ref site_object(uint32_t i) { return mem_r32(sites + 8 * i + 4); }
void handles_each_root(Ref (*visit)(Ref)) {
    for (uint32_t i = 1; i < site_count; ++i) {
        Ref o = site_object(i), now = visit(o);
        if (now != o) mem_w32(sites + 8 * i + 4, now);
    }
}

// ---- calls ----

uint32_t handle_call(Ref cls, uint32_t cp) {
    static const struct { const char *name; uint32_t how; } calls[] = {
        {"invoke", HC_INVOKE}, {"invokeExact", HC_INVOKE}, {"invokeBasic", HC_BASIC},
        {"linkToStatic", HC_DIRECT}, {"linkToSpecial", HC_DIRECT}, {"linkToVirtual", HC_SELECT}, {"linkToInterface", HC_SELECT}};
    enum { CALLS = sizeof calls / sizeof *calls };
    static Ref owner, names[CALLS];
    if (!owner) { owner = sym(HANDLE); for (int i = 0; i < CALLS; ++i) names[i] = sym(calls[i].name); }
    uint32_t v = cp_value(cls, cp);
    if (cp_value(cls, v >> 16) != owner) return HC_NONE;
    Ref name = cp_value(cls, cp_value(cls, v & 0xffff) >> 16);
    for (int i = 0; i < CALLS; ++i) if (names[i] == name) return calls[i].how;
    return HC_NONE;
}
static uint32_t target_offset(void) { static uint32_t at; if (!at) at = CLASS_GET(named(MEMBER), SIZE) - MEMBER_EXTRA; return at; }
Ref member_target(Ref member) { return mem_r32(member + target_offset()); }
Ref handle_entry(Ref handle) {
    static uint32_t form, entry;
    if (!entry) { form = field_offset(named(HANDLE), "form", "L" INVOKE "LambdaForm;"); entry = field_offset(named(INVOKE "LambdaForm"), "vmentry", "L" INVOKE "MemberName;"); }
    return member_target(mem_r32(mem_r32(handle + form) + entry));
}

static Ref linker;
// link(class, constant pool index, what): VmLink works it out in Java
static NativeResult link_steps(NativeCall *c) {
    Ref cls = c->args[0], link = named(LINK), slot = cp_slot(cls, c->args[1]) + 4;
    uint32_t what = c->args[2];
    if (!c->raw[0]) {
        if (!class_ready(c->thread, link)) return NAT_CALL;
        c->raw[0] = 1;
        if (!(c->keep[0] = heap_array(class_array_of(known[K_OBJECT]), 1))) return throw_memory(c->thread);
        uint32_t args[4] = {class_mirror(cls), c->args[1], what == SITE_DYNAMIC, c->keep[0]};
        frame_push(c->thread, what == SITE_CONSTANT ? method_named(link, "constant", "(Ljava/lang/Class;I)Ljava/lang/Object;")
                                                   : method_named(link, "call", "(Ljava/lang/Class;IZ[Ljava/lang/Object;)Ljava/lang/invoke/MemberName;"), args);
        return NAT_CALL;
    }
    if (mem_r32(slot)) return NAT_DONE;                 // another thread was faster, and what it found counts
    mem_w32(slot, what == SITE_CONSTANT ? site_new(0, c->result[0]) : site_new(member_target(c->result[0]), mem_r32(c->keep[0] + 12)));
    return NAT_DONE;
}
bool handle_site(Thread *t, Ref cls, uint32_t cp, uint32_t what, uint32_t *site) {
    Ref slot = cp_slot(cls, cp) + 4;
    if ((*site = mem_r32(slot))) {
        if (what == SITE_DYNAMIC) mem_w32(slot, 0);     // each instruction is a site of its own, also when two share the entry
        return true;
    }
    uint32_t args[3] = {cls, cp, what};
    frame_push(t, linker, args);
    return false;
}

// ---- VmLink: the constant pool ----

static Ref self(NativeCall *c) { return mirror_class(c->args[0]); }
static NativeResult link_tag(NativeCall *c) { return return_int(c, cp_tag(self(c), c->args[1])); }
static NativeResult link_word(NativeCall *c) { return return_int(c, cp_value(self(c), c->args[1])); }
static NativeResult link_text(NativeCall *c) { Ref s = string_from_sym(cp_value(self(c), c->args[1])); return s ? return_int(c, s) : throw_memory(c->thread); }
static NativeResult link_class(NativeCall *c) {
    Ref cls = self(c), slot = cp_slot(cls, c->args[1]), k = mem_r32(slot);
    if (!k) {
        if (!class_resolve(c->thread, cp_value(cls, c->args[1]), CLASS_GET(cls, LOADER), &k)) return NAT_CALL;
        mem_w32(slot, k);
    }
    return return_int(c, class_mirror(k));
}
static uint32_t big2(Ref at) { return mem_r8(at) * 256u + mem_r8(at + 1); }
static NativeResult link_boot(NativeCall *c) {          // bootstrap method number args[1]: 0 its handle, 1 how many constants, then these
    Ref at = CLASS_GET(self(c), BOOTSTRAP) + 6;         // after length and count
    for (uint32_t i = c->args[1]; i--;) at += 4 + 2 * big2(at + 2);
    return return_int(c, big2(at + 2 * c->args[2]));
}

// ---- MethodHandleNatives ----

static uint32_t type_length(Ref mirror) {
    Ref k = mirror_class(mirror);
    uint32_t flags = CLASS_GET(k, FLAGS);
    return flags & CF_PRIMITIVE ? 1 : sym_length(CLASS_GET(k, NAME)) + (flags & CF_ARRAY ? 0 : 2);
}
static Ref put_type(Ref to, Ref mirror) {               // returns where it ends
    Ref k = mirror_class(mirror), name = CLASS_GET(k, NAME);
    uint32_t flags = CLASS_GET(k, FLAGS), n = sym_length(name);
    if (flags & CF_PRIMITIVE) { mem_w8(to, (uint8_t)CLASS_GET(k, TYPE)); return to + 1; }
    if (flags & CF_ARRAY) { mem_copy(to, sym_bytes(name), n); return to + n; }
    mem_w8(to, 'L'); mem_copy(to + 1, sym_bytes(name), n); mem_w8(to + n + 1, ';');
    return to + n + 2;
}
static Ref descriptor(Ref type) {                       // of a MethodType, a Class or a String. 0: no memory
    Ref k = object_class(type), parameters = 0, result = type;
    if (k == known[K_STRING]) return string_symbol(type);
    if (k != known[K_CLASS]) { parameters = mem_r32(type + field_offset(k, "ptypes", "[Ljava/lang/Class;")); result = mem_r32(type + field_offset(k, "rtype", "Ljava/lang/Class;")); }
    uint32_t n = parameters ? array_length(parameters) : 0, bytes = type_length(result) + 2;
    for (uint32_t i = 0; i < n; ++i) bytes += type_length(mem_r32(parameters + 12 + 4 * i));
    Ref text = native_alloc(bytes), at = text;
    if (!text) return 0;
    if (parameters) {
        mem_w8(at++, '(');
        for (uint32_t i = 0; i < n; ++i) at = put_type(at, mem_r32(parameters + 12 + 4 * i));
        mem_w8(at++, ')');
    }
    at = put_type(at, result);
    Ref s = sym_from(text, at - text);
    native_free(text);
    return s;
}

enum { IS_METHOD = 0x10000, IS_CONSTRUCTOR = 0x20000, IS_FIELD = 0x40000, IS_CALLER_SENSITIVE = 0x100000 };
enum { GET_FIELD = 1, GET_STATIC, PUT_FIELD, PUT_STATIC, VIRTUAL, STATIC, SPECIAL, NEW_SPECIAL, INTERFACE };      // reference kinds
static uint32_t member_offset(const char *field, const char *desc) { return field_offset(named(MEMBER), field, desc); }
static uint32_t member_flags(void) { return member_offset("flags", "I"); }
static void set_member(Ref member, Ref target, uint32_t flags, Ref cls) {
    mem_w32(member + member_flags(), flags);
    heap_store(member, member_offset("clazz", "Ljava/lang/Class;"), class_mirror(cls));
    mem_w32(member + target_offset(), target);
}
static void set_method(Ref member, Ref m, uint32_t kind, Ref cls) {        // cls: the class in which it was looked for
    uint32_t access = METHOD_GET(m, ACCESS), flags = METHOD_GET(m, FLAGS), out = (access & 0xffff) | (flags & MF_CALLER_SENSITIVE ? IS_CALLER_SENSITIVE : 0);
    Ref owner = METHOD_GET(m, CLASS);
    if (flags & MF_INIT) { out |= IS_CONSTRUCTOR; kind = SPECIAL; }
    else {
        out |= IS_METHOD;
        if (access & ACC_STATIC) kind = STATIC;
        else if (access & ACC_PRIVATE) kind = SPECIAL;
        else if (kind != SPECIAL) {
            kind = VIRTUAL;
            if (CLASS_GET(owner, ACCESS) & ACC_INTERFACE) { if (CLASS_GET(cls, ACCESS) & ACC_INTERFACE) kind = INTERFACE; else owner = cls; }
        }
    }
    set_member(member, m, out | kind << 24, owner);
}
static void set_field(Ref member, Ref f, bool put) {
    uint32_t access = FIELD_GET(f, ACCESS);
    set_member(member, f, (access & 0xffff) | IS_FIELD | (uint32_t)((access & ACC_STATIC ? GET_STATIC : GET_FIELD) + (put ? 2 : 0)) << 24, FIELD_GET(f, CLASS));
}
static NativeResult init(NativeCall *c) {               // from a Field, Method or Constructor
    Ref o = c->args[1];
    if (!c->args[0] || !o) return null_pointer(c);
    Ref k = object_class(o), cls = mirror_class(mem_r32(o + field_offset(k, "clazz", "Ljava/lang/Class;")));
    uint32_t i = mem_r32(o + field_offset(k, "slot", "I"));
    if (sym_is(CLASS_GET(k, NAME), "java/lang/reflect/Field")) set_field(c->args[0], class_field(cls, i), false);
    else set_method(c->args[0], class_method(cls, i), VIRTUAL, cls);
    return NAT_DONE;
}
// JVM specification 5.4.4. No caller: the library itself asks.
static bool may_use(Ref caller, Ref cls, uint32_t access) {
    if (!caller || access & ACC_PUBLIC) return true;
    for (Ref k = mirror_class(caller); k; k = CLASS_GET(k, HOST)) {
        if (k == cls) return true;
        if (!(access & ACC_PRIVATE) && (class_same_package(k, cls) || (access & ACC_PROTECTED && class_is_sub(k, cls)))) return true;
    }
    return false;
}
static NativeResult cannot(NativeCall *c, const char *error, const char *format, Ref cls, Ref name, Ref desc) {
    char owner[300];
    sym_copy(CLASS_GET(cls, NAME), owner, sizeof owner);
    return vm_throwf(c->thread, error, format, dotted(owner), sym_text(name), sym_text(desc));
}
static NativeResult resolve(NativeCall *c) {            // (member, the class that wants it or null)
    Ref member = c->args[0];
    if (!member) return null_pointer(c);
    Ref mirror = mem_r32(member + member_offset("clazz", "Ljava/lang/Class;")), string = mem_r32(member + member_offset("name", "Ljava/lang/String;")), type = mem_r32(member + member_offset("type", "Ljava/lang/Object;"));
    if (!mirror || !string || !type) return vm_throw(c->thread, "java/lang/IllegalArgumentException", "nothing to resolve");
    uint32_t flags = mem_r32(member + member_flags()), kind = flags >> 24 & 15;
    Ref cls = mirror_class(mirror), name = string_symbol(string), desc = descriptor(type);
    if (!desc) return throw_memory(c->thread);
    if (cls == named(HANDLE) && !(flags & IS_FIELD)) {  // the methods that take any types
        Ref m = method_declared(cls, name, sym("([Ljava/lang/Object;)Ljava/lang/Object;"));
        if (m && METHOD_GET(m, ACCESS) & ACC_NATIVE) { set_method(member, m, kind, cls); return return_int(c, member); }
    }
    if (flags & IS_FIELD) {
        Ref f = field_find(cls, name, desc);
        if (!f) return vm_throw(c->thread, "java/lang/NoSuchFieldError", sym_text(name));       // whether it is static and who may use it, the library checks itself
        set_field(member, f, kind == PUT_FIELD || kind == PUT_STATIC);
    } else {
        Ref m = kind == NEW_SPECIAL || flags & IS_CONSTRUCTOR ? method_declared(cls, name, desc) : method_find(cls, name, desc);
        if (!m) return cannot(c, "java/lang/NoSuchMethodError", "%s.%s%s", cls, name, desc);
        if (!(METHOD_GET(m, ACCESS) & ACC_STATIC) == (kind == STATIC))
            return cannot(c, "java/lang/IncompatibleClassChangeError", kind == STATIC ? "Expected static method %s.%s%s" : "Expecting %s.%s%s to be an instance method", cls, name, desc);
        if (!may_use(c->args[1], METHOD_GET(m, CLASS), METHOD_GET(m, ACCESS))) return cannot(c, "java/lang/IllegalAccessError", "tried to access method %s.%s%s", METHOD_GET(m, CLASS), name, desc);
        set_method(member, m, kind, cls);
    }
    return return_int(c, member);
}
static NativeResult expand(NativeCall *c) {             // fills in the name and the type of a resolved member
    Ref target = c->args[0] ? member_target(c->args[0]) : 0, s;
    if (!target) return vm_throw(c->thread, "java/lang/IllegalArgumentException", "nothing to expand");
    bool field = mem_r32(c->args[0] + member_flags()) & IS_FIELD;
    if (!(s = string_constant(field ? FIELD_GET(target, NAME) : METHOD_GET(target, NAME)))) return throw_memory(c->thread);
    heap_store(c->args[0], member_offset("name", "Ljava/lang/String;"), s);
    if (!(s = string_constant(field ? FIELD_GET(target, DESC) : METHOD_GET(target, DESC)))) return throw_memory(c->thread);
    heap_store(c->args[0], member_offset("type", "Ljava/lang/Object;"), s);
    return NAT_DONE;
}
static NativeResult vm_info(NativeCall *c) {            // {a number, the member or the field's class}, for the library's own checks
    Ref box = named("java/lang/Long"), o;
    if (!class_ready(c->thread, box)) return NAT_CALL;
    Ref target = c->args[0] ? member_target(c->args[0]) : 0;
    if (!target) return return_int(c, 0);
    uint32_t flags = mem_r32(c->args[0] + member_flags()), kind = flags >> 24 & 15;
    int64_t number = flags & IS_FIELD ? (int64_t)FIELD_GET(target, OFFSET) : kind == VIRTUAL || kind == INTERFACE ? (int64_t)(METHOD_GET(target, VINDEX) & 0x7fffffff) : -2;
    if (!(c->keep[0] = heap_array(class_array_of(known[K_OBJECT]), 2)) || !(o = heap_object(box))) return throw_memory(c->thread);
    mem_w64(o + field_offset(box, "value", "J"), (uint64_t)number);
    heap_store(c->keep[0], 12, o);
    heap_store(c->keep[0], 16, flags & IS_FIELD ? class_mirror(FIELD_GET(target, CLASS)) : c->args[0]);
    return return_int(c, c->keep[0]);
}
static NativeResult field_place(NativeCall *c) { return return_long(c, FIELD_GET(member_target(c->args[0]), OFFSET)); }
static NativeResult field_base(NativeCall *c) { return return_int(c, class_mirror(FIELD_GET(member_target(c->args[0]), CLASS))); }
static NativeResult nothing(NativeCall *c) { return return_int(c, 0); }                     // no features, no constants, no list of members: the library then does without
static NativeResult set_target(NativeCall *c) {
    if (!c->args[0]) return null_pointer(c);
    heap_store(c->args[0], field_offset(named(INVOKE "CallSite"), "target", "L" INVOKE "MethodHandle;"), c->args[1]);
    return NAT_DONE;
}
static NativeResult only_by_a_call(NativeCall *c) { return vm_throwf(c->thread, "java/lang/UnsupportedOperationException", "MethodHandle.%s cannot be invoked reflectively", sym_text(METHOD_GET(c->method, NAME))); }

// ---- Unsafe.defineAnonymousClass(host, bytes, patches): a class that no name finds ----

static NativeResult anonymous(NativeCall *c) {
    if (!c->args[1] || !c->args[2]) return null_pointer(c);
    Ref host = mirror_class(c->args[1]), patches = c->args[3], ask, made;
    uint32_t loader = CLASS_GET(host, LOADER);
    if (!c->raw[0]) {
        uint32_t n = array_length(c->args[2]);
        Ref bytes = native_alloc(n + 1);
        if (!bytes) return throw_memory(c->thread);
        mem_copy(bytes, c->args[2] + 12, n);
        LoadResult r = class_anonymous(bytes, n, host, &made);
        native_free(bytes);
        if (r) return throw_load(c->thread, r);
        for (uint32_t i = patches ? array_length(patches) : 0; i--;) {
            Ref o = mem_r32(patches + 12 + 4 * i);
            if (!o || i >= CLASS_GET(made, CP_COUNT)) continue;
            uint32_t tag = cp_tag(made, i);
            if (tag == CP_CLASS && object_class(o) == known[K_CLASS]) mem_w32(cp_slot(made, i), mirror_class(o));
            else if (tag == CP_STRING) { mem_w8(CLASS_GET(made, TAGS) + i, CP_HANDLE); mem_w32(cp_slot(made, i) + 4, site_new(0, o)); }        // an object in place of a text
            else return vm_throw(c->thread, "java/lang/IllegalArgumentException", "this kind of patch is not supported");
        }
        c->raw[0] = made;
    }
    for (LoadResult r; (r = class_link(c->raw[0], &ask));) {
        if (r != LOAD_ASK) return throw_load(c->thread, r);
        if (!class_resolve(c->thread, ask, loader, &ask)) return NAT_CALL;
    }
    return return_int(c, class_mirror(c->raw[0]));
}

static const NativeEntry table[] = {
    {LINK, "tag", NULL, link_tag}, {LINK, "word", NULL, link_word}, {LINK, "text", NULL, link_text}, {LINK, "classAt", NULL, link_class}, {LINK, "boot", NULL, link_boot},
    {NATIVES, "init", NULL, init}, {NATIVES, "expand", NULL, expand}, {NATIVES, "resolve", NULL, resolve}, {NATIVES, "getMembers", NULL, nothing},
    {NATIVES, "objectFieldOffset", NULL, field_place}, {NATIVES, "staticFieldOffset", NULL, field_place}, {NATIVES, "staticFieldBase", NULL, field_base},
    {NATIVES, "getMemberVMInfo", NULL, vm_info}, {NATIVES, "getConstant", NULL, nothing}, {NATIVES, "getNamedCon", NULL, nothing},
    {NATIVES, "setCallSiteTargetNormal", NULL, set_target}, {NATIVES, "setCallSiteTargetVolatile", NULL, set_target},
    {HANDLE, "invoke", NULL, only_by_a_call}, {HANDLE, "invokeExact", NULL, only_by_a_call},
    {"sun/misc/Unsafe", "defineAnonymousClass", NULL, anonymous},
};
void handles_start(void) {
    native_table(table, sizeof table / sizeof *table);
    linker = helper_method("link", "(III)V", link_steps, MF_HIDDEN);
}
