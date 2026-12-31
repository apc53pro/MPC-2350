// Loading classes through Java class loaders, and running static initializers.
#include "native.h"
#include <stdio.h>

enum { TABLES = 32, HELPERS = 64, LOADERS = 65535 };
static struct { const NativeEntry *entries; uint32_t count, first; } tables[TABLES];
static uint32_t table_count, native_count = HELPERS + 1;
static NativeFn helpers[HELPERS];
static uint32_t helper_count;
static Ref helper_class, initializer, asker;

// ---- native methods ----

void native_table(const NativeEntry *e, uint32_t count) {
    if (table_count == TABLES) vm_fatal("too many tables of native methods");
    tables[table_count].entries = e; tables[table_count].count = count; tables[table_count++].first = native_count;
    native_count += count;
}
uint32_t native_find(Ref cls, Ref name, Ref desc) {
    char c[300], n[200];
    sym_copy(CLASS_GET(cls, NAME), c, sizeof c);
    sym_copy(name, n, sizeof n);
    for (uint32_t t = 0; t < table_count; ++t) for (uint32_t i = 0; i < tables[t].count; ++i) {
        const NativeEntry *e = &tables[t].entries[i];
        if (!strcmp(e->name, n) && !strcmp(e->cls, c) && (!e->desc || sym_is(desc, e->desc))) return tables[t].first + i;
    }
    if (!strcmp(n, "registerNatives") || !strcmp(n, "initIDs")) { static uint32_t nothing; if (!nothing) { helpers[helper_count++] = native_nothing; nothing = helper_count; } return nothing; }
    return 0;
}
static const NativeEntry *entry(uint32_t k) {
    uint32_t t = 0;
    while (k >= tables[t].first + tables[t].count) ++t;
    return &tables[t].entries[k - tables[t].first];
}
NativeFn native_function(uint32_t k) { return k <= HELPERS ? helpers[k - 1] : entry(k)->run; }
bool native_catches(uint32_t k) { return k > HELPERS && entry(k)->catches; }
NativeResult native_nothing(NativeCall *c) { (void)c; return NAT_DONE; }
Ref helper_method(const char *name, const char *desc, NativeFn run, uint32_t flags) {
    if (!helper_class) { helper_class = class_alloc(4 * C_WORDS); CLASS_SET(helper_class, NAME, sym("VM")); CLASS_SET(helper_class, STATE, S_READY); }
    if (helper_count == HELPERS) vm_fatal("too many helpers");
    helpers[helper_count++] = run;
    return method_new(helper_class, name, desc, ACC_STATIC, helper_count, flags);
}

// ---- Java class loaders have numbers; 0 is the VM's own ----

static Ref loaders;                 // a table in the classes' memory, which grows
static uint32_t loader_count = 1, loader_room;
Ref loader_object(uint32_t i) { return i && i < loader_count ? mem_r32(loaders + 4 * i) : 0; }
uint32_t loader_number(Ref o) {
    if (!o) return 0;
    for (uint32_t i = loader_count; --i;) if (loader_object(i) == o) return i;
    if (loader_count == LOADERS) vm_fatal("more than %d class loaders", LOADERS - 1);
    if (loader_count >= loader_room) {
        uint32_t room = loader_room ? 2 * loader_room : 64;
        Ref more = class_alloc(4 * room);
        if (loader_room) mem_copy(more, loaders, 4 * loader_room);
        loaders = more; loader_room = room;
    }
    mem_w32(loaders + 4 * loader_count, o);
    return loader_count++;
}
void loader_each_root(Ref (*visit)(Ref)) { for (uint32_t i = 1; i < loader_count; ++i) { Ref o = visit(loader_object(i)); mem_w32(loaders + 4 * i, o); } }

// ask(name, loader): calls loader.loadClass(name) and records the answer.
static NativeResult ask_steps(NativeCall *c) {
    Ref name = c->args[0];
    uint32_t loader = c->args[1];
    char text[700];
    if (c->step == 0) {
        sym_copy(name, text, sizeof text);
        Ref s = string_new(dotted(text));
        if (!s) return throw_memory(c->thread);
        uint32_t args[2] = {loader_object(loader), s};
        Ref m = method_named(known[K_CLASS] ? class_find(sym("java/lang/ClassLoader"), 0) : 0, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        frame_push(c->thread, method_select(object_class(args[0]), m), args);
        return NAT_CALL;
    }
    if (c->threw) {
        Ref e = c->result[0];
        c->keep[0] = e;
        if (!is_instance(e, class_find(sym("java/lang/ClassNotFoundException"), 0))) return throw_object(c->thread, c->keep[0]);
    } else if (c->result[0]) {
        Ref cls = mirror_class(c->result[0]);
        if (CLASS_GET(cls, NAME) == name) { if (!class_known(name, loader)) class_record(name, loader, cls); return NAT_DONE; }
    }
    Ref s = string_from_sym(name);
    return throw_with(c->thread, sym("java/lang/NoClassDefFoundError"), s, c->keep[0]);
}
bool class_resolve(Thread *t, Ref name, uint32_t loader, Ref *out) {
    LoadResult r = class_load(name, loader, out);
    if (!r) return true;
    if (r == LOAD_ASK) { uint32_t args[2] = {*out, loader}; frame_push(t, asker, args); }
    else throw_load(t, r);
    return false;
}

// ---- initialization: JVM specification 5.5 ----

enum { AT_START, AT_SUPER, AT_RUN, AT_END };
// initialize(class). raw[0]: where we are; raw[1]: the next interface to look at.
static NativeResult initialize_steps(NativeCall *c) {
    Ref cls = c->args[0], super = CLASS_GET(cls, SUPER);
    Thread *t = c->thread;
    if (c->raw[0] == AT_START) {
        uint32_t state = CLASS_GET(cls, STATE);
        if (state == S_READY) return NAT_DONE;
        if (state == S_RUNNING) {
            if (CLASS_GET(cls, INIT_THREAD) == t->id) return NAT_DONE;
            t->lock = class_mirror(cls);
            thread_wait_until(t, T_BLOCKED, 0);         // woken below
            return NAT_WAIT;
        }
        char name[512];
        sym_copy(CLASS_GET(cls, NAME), name, sizeof name);
        if (state == S_FAILED) return vm_throwf(t, "java/lang/NoClassDefFoundError", "Could not initialize class %s", dotted(name));
        for (Ref k = super; k; k = CLASS_GET(k, SUPER)) if (CLASS_GET(k, STATE) == S_FAILED) return throw_with(t, sym("java/lang/NoClassDefFoundError"), string_from_sym(CLASS_GET(k, NAME)), 0);
        CLASS_SET(cls, STATE, S_RUNNING);
        CLASS_SET(cls, INIT_THREAD, t->id);
        c->raw[0] = AT_SUPER;
    }
    if (c->raw[0] == AT_SUPER && !c->threw) {
        if (!(CLASS_GET(cls, ACCESS) & ACC_INTERFACE)) {
            if (super && CLASS_GET(super, STATE) != S_READY && !class_ready(t, super)) return NAT_CALL;
            // Interfaces with default methods, the furthest ones first
            Ref list[64];
            uint32_t n = 0;
            for (uint32_t i = 0, k = CLASS_GET(cls, IFACE_COUNT); i < k && n < 64; ++i) list[n++] = mem_r32(CLASS_GET(cls, IFACES) + 4 * i);
            for (uint32_t i = 0; i < n; ++i) for (uint32_t j = 0, k = CLASS_GET(list[i], IFACE_COUNT); j < k && n < 64; ++j) list[n++] = mem_r32(CLASS_GET(list[i], IFACES) + 4 * j);
            for (uint32_t direct = CLASS_GET(cls, IFACE_COUNT), i = 0; i < direct && i < 64; ++i) {
                for (uint32_t j = n; j-- > 0;) {
                    if (j != i && (j < direct || !class_is_sub(list[i], list[j]))) continue;
                    if (CLASS_GET(list[j], FLAGS) & CF_DEFAULTS && CLASS_GET(list[j], STATE) != S_READY && !class_ready(t, list[j])) return NAT_CALL;
                }
            }
        }
        c->raw[0] = AT_RUN;
    }
    if (c->raw[0] == AT_RUN && !c->threw) {
        c->raw[0] = AT_END;
        Ref m = method_declared(cls, sym("<clinit>"), sym("()V"));
        if (m) { frame_push(t, m, NULL); return NAT_CALL; }
    }
    CLASS_SET(cls, STATE, c->threw ? S_FAILED : S_READY);
    for (uint32_t i = 1; i < THREADS; ++i) if (threads[i] && threads[i]->state == T_BLOCKED && threads[i]->lock == class_mirror(cls)) { threads[i]->state = T_READY; threads[i]->lock = 0; }
    if (!c->threw) return NAT_DONE;
    if (is_instance(c->result[0], class_find(sym("java/lang/Error"), 0))) return throw_object(t, c->result[0]);
    return throw_with(t, sym("java/lang/ExceptionInInitializerError"), 0, c->result[0]);
}
bool class_ready(Thread *t, Ref cls) {
    uint32_t state = CLASS_GET(cls, STATE);
    if (state == S_READY || (state == S_RUNNING && CLASS_GET(cls, INIT_THREAD) == t->id)) return true;
    uint32_t args[1] = {cls};
    frame_push(t, initializer, args);
    return false;
}
void resolve_start(void) {
    initializer = helper_method("initialize", "(I)V", initialize_steps, MF_HIDDEN | MF_CATCHES);
    asker = helper_method("ask", "(II)V", ask_steps, MF_HIDDEN | MF_CATCHES);
}
