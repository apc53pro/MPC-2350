#include "heap.h"
#include "jar.h"
#include "handles.h"
#include "plat.h"
#include <stdio.h>
#include <stdarg.h>

void test_replace(Ref cls);
Ref known[K_COUNT], primitive_class[128], all_classes;
char load_detail[600];

enum { ENTRIES = 1024 };
static Ref entries[ENTRIES];                // {next, name, loader, class}

static Ref *entry_head(Ref name, uint32_t loader) { return &entries[(name >> 2 ^ name >> 12 ^ loader * 37) % ENTRIES]; }
Ref class_known(Ref name, uint32_t loader) {
    for (Ref e = *entry_head(name, loader); e; e = mem_r32(e)) if (mem_r32(e + 4) == name && mem_r32(e + 8) == loader) return mem_r32(e + 12);
    return 0;
}
void class_record(Ref name, uint32_t loader, Ref cls) {
    Ref *head = entry_head(name, loader), e = class_alloc(16);
    mem_w32(e, *head); mem_w32(e + 4, name); mem_w32(e + 8, loader); mem_w32(e + 12, cls);
    *head = e;
}
static void class_forget(Ref cls) {
    for (Ref e = *entry_head(CLASS_GET(cls, NAME), CLASS_GET(cls, LOADER)); e; e = mem_r32(e)) if (mem_r32(e + 12) == cls) { mem_w32(e + 4, 0); return; }
}
static LoadResult fail(LoadResult r, const char *format, ...) __attribute__((format(printf, 2, 3)));
static LoadResult fail(LoadResult r, const char *format, ...) {
    va_list a;
    va_start(a, format);
    vsnprintf(load_detail, sizeof load_detail, format, a);
    va_end(a);
    return r;
}

uint8_t method_return(Ref desc) {
    Ref p = sym_bytes(desc) + sym_length(desc) - 1;
    uint8_t last = mem_r8(p);
    if (mem_r8(p - 1) == ')') return last;
    if (last == ';') return 'L';            // or an array of objects: a reference either way
    return '[';
}

// ---- lookup ----

Ref method_declared(Ref c, Ref name, Ref desc) {
    Ref m = CLASS_GET(c, METHODS);
    for (uint32_t n = CLASS_GET(c, METHOD_COUNT); n--; m += 4 * M_WORDS) if (METHOD_GET(m, NAME) == name && METHOD_GET(m, DESC) == desc) return m;
    return 0;
}
static bool is_interface(Ref c) { return CLASS_GET(c, ACCESS) & ACC_INTERFACE; }

// The most specific methods with this name among the interfaces of a class: none is overridden by another.
typedef struct { Ref m[64]; uint32_t n; } Specific;
static void add_specific(Specific *s, Ref c, Ref name, Ref desc) {
    Ref list = CLASS_GET(c, IFACES);
    for (uint32_t n = CLASS_GET(c, IFACE_COUNT); n--; list += 4) {
        Ref i = mem_r32(list), m = method_declared(i, name, desc);
        if (m && !(METHOD_GET(m, ACCESS) & (ACC_STATIC | ACC_PRIVATE))) {
            bool overridden = false;
            for (uint32_t k = 0; k < s->n; ++k) if (class_is_sub(METHOD_GET(s->m[k], CLASS), i)) overridden = true;
            if (!overridden) {
                uint32_t left = 0;
                for (uint32_t k = 0; k < s->n; ++k) if (!class_is_sub(i, METHOD_GET(s->m[k], CLASS))) s->m[left++] = s->m[k];
                if (left == 64) vm_fatal("more than 64 unrelated interfaces have the method %s", sym_text(name));
                s->m[left++] = m;
                s->n = left;
            }
        }
        add_specific(s, i, name, desc);
    }
}
static Ref default_method(Ref c, Ref name, Ref desc, bool conflicts) {      // 1: several with code, if `conflicts` is set
    Specific s = {.n = 0};
    for (Ref k = c; k; k = CLASS_GET(k, SUPER)) add_specific(&s, k, name, desc);
    Ref code = 0;
    for (uint32_t k = 0; k < s.n; ++k) {
        if (METHOD_GET(s.m[k], ACCESS) & ACC_ABSTRACT) continue;
        if (code) return conflicts ? 1 : code;
        code = s.m[k];
    }
    return code ? code : s.n ? s.m[0] : 0;
}

Ref method_find(Ref c, Ref name, Ref desc) {
    for (Ref k = c; k; k = CLASS_GET(k, SUPER)) { Ref m = method_declared(k, name, desc); if (m) return m; }
    return default_method(c, name, desc, false);
}
Ref method_named(Ref c, const char *name, const char *desc) {
    Ref m = method_find(c, sym(name), sym(desc));
    if (!m) vm_fatal("the class library has no %s.%s%s", sym_text(CLASS_GET(c, NAME)), name, desc);
    return m;
}
Ref method_select(Ref c, Ref method) {
    Ref name = METHOD_GET(method, NAME), desc = METHOD_GET(method, DESC);
    for (Ref k = c; k; k = CLASS_GET(k, SUPER)) {
        Ref m = method_declared(k, name, desc);
        if (m && !(METHOD_GET(m, ACCESS) & (ACC_STATIC | ACC_PRIVATE))) return m;
    }
    return default_method(c, name, desc, true);
}
Ref field_find(Ref c, Ref name, Ref desc) {
    for (; c; c = CLASS_GET(c, SUPER)) {
        Ref f = CLASS_GET(c, FIELDS);
        for (uint32_t n = CLASS_GET(c, FIELD_COUNT); n--; f += 4 * F_WORDS) if (FIELD_GET(f, NAME) == name && FIELD_GET(f, DESC) == desc) return f;
        Ref list = CLASS_GET(c, IFACES);
        for (uint32_t n = CLASS_GET(c, IFACE_COUNT); n--; list += 4) { Ref r = field_find(mem_r32(list), name, desc); if (r) return r; }
    }
    return 0;
}
uint32_t field_offset(Ref c, const char *name, const char *desc) {
    Ref f = field_find(c, sym(name), sym(desc));
    if (!f) vm_fatal("the class library has no field %s.%s", sym_text(CLASS_GET(c, NAME)), name);
    return FIELD_GET(f, OFFSET);
}
bool class_same_package(Ref a, Ref b) {
    if (CLASS_GET(a, LOADER) != CLASS_GET(b, LOADER)) return false;
    while (CLASS_GET(a, HOST)) a = CLASS_GET(a, HOST);      // its own name has one '/' more
    while (CLASS_GET(b, HOST)) b = CLASS_GET(b, HOST);
    char x[512], y[512];
    sym_copy(CLASS_GET(a, NAME), x, sizeof x); sym_copy(CLASS_GET(b, NAME), y, sizeof y);
    char *p = strrchr(x, '/'), *q = strrchr(y, '/');
    if (!p || !q) return p == q;
    return p - x == q - y && !memcmp(x, y, (size_t)(p - x));
}
bool class_is_sub(Ref c, Ref of) {
    if (c == of) return true;
    if (CLASS_GET(of, FLAGS) & CF_ARRAY) {
        if (!(CLASS_GET(c, FLAGS) & CF_ARRAY)) return false;
        Ref a = CLASS_GET(c, ELEM), b = CLASS_GET(of, ELEM);
        return !(CLASS_GET(a, FLAGS) & CF_PRIMITIVE) && !(CLASS_GET(b, FLAGS) & CF_PRIMITIVE) && class_is_sub(a, b);
    }
    bool face = is_interface(of);
    if (face && is_interface(c) && of == known[K_OBJECT]) return true;
    for (; c; c = CLASS_GET(c, SUPER)) {
        if (c == of) return true;
        if (!face) continue;
        Ref list = CLASS_GET(c, IFACES);
        for (uint32_t n = CLASS_GET(c, IFACE_COUNT); n--; list += 4) if (class_is_sub(mem_r32(list), of)) return true;
    }
    return false;
}

// ---- linking ----

// Places fields after `from`, large ones first, and fills the gap before the first 8-byte field.
static uint32_t place_fields(Ref c, uint32_t from, uint32_t want_static, uint32_t *refs) {
    uint32_t at = from, n = CLASS_GET(c, FIELD_COUNT), left[4] = {0};
    for (uint32_t i = 0; i < n; ++i) {
        Ref f = class_field(c, i);
        if ((FIELD_GET(f, ACCESS) & ACC_STATIC) == want_static) { uint32_t s = type_size(mem_r8(sym_bytes(FIELD_GET(f, DESC)))); ++left[s == 8 ? 0 : s == 4 ? 1 : s == 2 ? 2 : 3]; }
    }
    uint32_t next[4] = {0};
    while (left[0] | left[1] | left[2] | left[3]) {
        uint32_t k = 0;
        while (k < 4 && (!left[k] || at % (8u >> k))) ++k;
        if (k == 4) { ++at; continue; }
        for (uint32_t i = next[k]; i < n; ++i) {
            Ref f = class_field(c, i);
            uint8_t type = mem_r8(sym_bytes(FIELD_GET(f, DESC)));
            if ((FIELD_GET(f, ACCESS) & ACC_STATIC) != want_static || type_size(type) != 8u >> k) continue;
            FIELD_SET(f, OFFSET, at);
            if (type_is_ref(type)) ++*refs;
            at += 8u >> k;
            next[k] = i + 1;
            break;
        }
        --left[k];
    }
    return at;
}
static void list_refs(Ref c, uint32_t want_static, Ref list) {
    for (uint32_t i = 0, n = CLASS_GET(c, FIELD_COUNT); i < n; ++i) {
        Ref f = class_field(c, i);
        if ((FIELD_GET(f, ACCESS) & ACC_STATIC) == want_static && type_is_ref(mem_r8(sym_bytes(FIELD_GET(f, DESC))))) { mem_w32(list, FIELD_GET(f, OFFSET)); list += 4; }
    }
}

static bool overrides(Ref m, Ref above) {
    uint32_t a = METHOD_GET(above, ACCESS);
    if (a & (ACC_PUBLIC | ACC_PROTECTED)) return true;
    return class_same_package(METHOD_GET(m, CLASS), METHOD_GET(above, CLASS));
}
static void make_vtable(Ref c, Ref super) {
    uint32_t inherited = super ? CLASS_GET(super, VLEN) : 0, n = CLASS_GET(c, METHOD_COUNT), extra = 0;
    Ref old = super ? CLASS_GET(super, VTABLE) : 0;
    bool changed = false;
    for (uint32_t i = 0; i < n; ++i) {
        Ref m = class_method(c, i);
        if (METHOD_GET(m, ACCESS) & (ACC_STATIC | ACC_PRIVATE) || METHOD_GET(m, FLAGS) & (MF_INIT | MF_CLINIT)) continue;
        Ref name = METHOD_GET(m, NAME), desc = METHOD_GET(m, DESC);
        uint32_t found = 0xffffffff;
        for (uint32_t k = 0; k < inherited; ++k) {
            Ref a = mem_r32(old + 4 * k);
            if (METHOD_GET(a, NAME) == name && METHOD_GET(a, DESC) == desc && overrides(m, a)) { found = k; break; }
        }
        METHOD_SET(m, VINDEX, found == 0xffffffff ? inherited + extra++ : found);
        changed = true;
    }
    if (!changed) { CLASS_SET(c, VTABLE, old); CLASS_SET(c, VLEN, inherited); return; }
    Ref table = class_alloc(4 * (inherited + extra));
    mem_copy(table, old, 4 * inherited);
    for (uint32_t i = 0; i < n; ++i) {
        Ref m = class_method(c, i);
        uint32_t at = METHOD_GET(m, VINDEX);
        if (at == 0xffffffff) continue;
        mem_w32(table + 4 * at, m);
        if (at >= inherited) continue;      // the same method may fill further places: made public by a class in between
        for (uint32_t k = at + 1; k < inherited; ++k) {
            Ref a = mem_r32(old + 4 * k);
            if (METHOD_GET(a, NAME) == METHOD_GET(m, NAME) && METHOD_GET(a, DESC) == METHOD_GET(m, DESC) && overrides(m, a)) mem_w32(table + 4 * k, m);
        }
    }
    CLASS_SET(c, VTABLE, table);
    CLASS_SET(c, VLEN, inherited + extra);
}

static void mark_annotated(Ref c) {         // @CallerSensitive decides what Reflection.getCallerClass sees, @Hidden what stack traces show
    static Ref sensitive, hidden;
    if (!sensitive) { sensitive = sym("Lsun/reflect/CallerSensitive;"); hidden = sym("Ljava/lang/invoke/LambdaForm$Hidden;"); }
    for (uint32_t i = 0, n = CLASS_GET(c, METHOD_COUNT); i < n; ++i) {
        Ref m = class_method(c, i), a = METHOD_GET(m, ANNOTATIONS);
        if (!a) continue;
        uint32_t left = (uint32_t)mem_r8(a + 4) << 8 | mem_r8(a + 5), flags = 0;
        for (a += 6; left--; a += 4) {
            uint32_t name = (uint32_t)mem_r8(a) << 8 | mem_r8(a + 1);
            if (!name || name >= CLASS_GET(c, CP_COUNT)) break;
            if (cp_value(c, name) == sensitive) flags |= MF_CALLER_SENSITIVE;
            if (cp_value(c, name) == hidden) flags |= MF_HIDDEN;
            if (mem_r8(a + 2) | mem_r8(a + 3)) break;       // one with values; the wanted ones have none and stand before such
        }
        if (flags) METHOD_SET(m, FLAGS, METHOD_GET(m, FLAGS) | flags);
    }
}

static void set_constants(Ref c, Ref mirror) {
    for (uint32_t i = 0, n = CLASS_GET(c, FIELD_COUNT); i < n; ++i) {
        Ref f = class_field(c, i);
        uint32_t k = FIELD_GET(f, CONST);
        if (!k || !(FIELD_GET(f, ACCESS) & ACC_STATIC)) continue;
        Ref at = mirror + FIELD_GET(f, OFFSET);
        uint32_t v = cp_value(c, k);
        switch (mem_r8(sym_bytes(FIELD_GET(f, DESC)))) {
        case 'Z': case 'B': mem_w8(at, (uint8_t)v); break;
        case 'C': case 'S': mem_w16(at, (uint16_t)v); break;
        case 'I': case 'F': mem_w32(at, v); break;
        case 'J': case 'D': mem_w32(at, v); mem_w32(at + 4, cp_value(c, k + 1)); break;
        default: { Ref s = string_constant(v); if (s) mem_w32(at, s); }
        }
    }
}
static void make_mirror(Ref c) {            // even when the heap is full: a class cannot be half made
    heap_unlimited = true;
    Ref m = heap_object_old(known[K_CLASS], CLASS_GET(c, STATIC_SIZE));
    if (!m) vm_fatal("no address space is left for the classes; use a larger -Xmx");
    CLASS_SET(c, MIRROR, m);
    mem_w32(m + MIRROR_CLASS, c);
    if (CLASS_GET(c, LOADER)) heap_store(m, field_offset(known[K_CLASS], "classLoader", "Ljava/lang/ClassLoader;"), loader_object(CLASS_GET(c, LOADER)));
    if (CLASS_GET(c, FIELD_COUNT)) set_constants(c, m);
    heap_unlimited = false;
}
Ref class_mirror(Ref c) { return CLASS_GET(c, MIRROR); }
Ref mirror_class(Ref mirror) { return mem_r32(mirror + MIRROR_CLASS); }

static void add_to_all(Ref c) { CLASS_SET(c, ALL, all_classes); all_classes = c; }

static __attribute__((noinline)) void say_loaded(Ref name) {    // apart, because link() nests as deep as a class has classes above it
    char line[700];
    plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "[Loaded %.600s]\n", sym_text(name)));
}
static LoadResult link(Ref c, Ref *ask) {
    Ref super = 0, name = CLASS_GET(c, NAME), other;
    uint32_t loader = CLASS_GET(c, LOADER);
    LoadResult r;
    if (CLASS_GET(c, SUPER_NAME)) {
        if ((r = class_load(CLASS_GET(c, SUPER_NAME), loader, &super))) { *ask = super; return r; }
        if (is_interface(super) != 0) return fail(LOAD_CHANGED, "class %s has interface %s as super class", sym_text(name), sym_text(CLASS_GET(super, NAME)));
    } else if (!sym_is(name, "java/lang/Object")) return fail(LOAD_FORMAT, "Invalid superclass index 0 in class file %s", sym_text(name));
    Ref list = CLASS_GET(c, IFACES);
    for (uint32_t i = 0, n = CLASS_GET(c, IFACE_COUNT); i < n; ++i) {
        if ((r = class_load(mem_r32(list + 4 * i), loader, &other))) { *ask = other; return r; }
        if (!is_interface(other)) return fail(LOAD_CHANGED, "Implementing class");
    }
    for (uint32_t i = 0, n = CLASS_GET(c, IFACE_COUNT); i < n; ++i) { class_load(mem_r32(list + 4 * i), loader, &other); mem_w32(list + 4 * i, other); }
    CLASS_SET(c, SUPER, super);

    bool is_class = sym_is(name, "java/lang/Class") && !loader;
    uint32_t start = is_class ? OBJ_FIELDS + 8 : super ? CLASS_GET(super, SIZE) : OBJ_FIELDS, refs = 0;
    uint32_t size = place_fields(c, start, 0, &refs), above = super ? CLASS_GET(super, REF_COUNT) : 0;
    if (size > 60000) return fail(LOAD_BIG, "objects of %s are too large", sym_text(name));
    if (!loader && sym_is(name, "java/lang/invoke/MemberName")) size = ((size + 3) & ~3u) + MEMBER_EXTRA;
    CLASS_SET(c, SIZE, size);
    if (is_class) ++refs;                           // the protection domain
    Ref all = refs ? class_alloc(4 * (above + refs)) : above ? CLASS_GET(super, REFS) : 0;
    if (refs) { mem_copy(all, CLASS_GET(super, REFS), 4 * above); list_refs(c, 0, all + 4 * above); if (is_class) mem_w32(all + 4 * (above + refs - 1), MIRROR_DOMAIN); }
    CLASS_SET(c, REFS, all);
    CLASS_SET(c, REF_COUNT, above + refs);
    make_vtable(c, super);
    if (!loader) mark_annotated(c);

    uint32_t flags = super ? CLASS_GET(super, FLAGS) & (CF_REFERENCE | CF_FINALIZER) : 0;
    if (!loader) {
        if (sym_is(name, "java/lang/ref/SoftReference")) flags |= CF_SOFT;
        if (sym_is(name, "java/lang/ref/WeakReference")) flags |= CF_WEAK;
        if (sym_is(name, "java/lang/ref/FinalReference")) flags |= CF_FINAL;
        if (sym_is(name, "java/lang/ref/PhantomReference")) flags |= CF_PHANTOM;
        if (is_class) flags |= CF_MIRROR;
    }
    if (super) {
        Ref f = method_declared(c, sym("finalize"), sym("()V"));
        if (f && METHOD_GET(f, CODE_LEN) > 1) flags |= CF_FINALIZER;
    }
    if (is_interface(c)) {
        for (uint32_t i = 0, n = CLASS_GET(c, METHOD_COUNT); i < n; ++i) if (!(METHOD_GET(class_method(c, i), ACCESS) & (ACC_ABSTRACT | ACC_STATIC))) flags |= CF_DEFAULTS;
    }
    CLASS_SET(c, FLAGS, flags);

    if (is_class) known[K_CLASS] = c;
    add_to_all(c);
    CLASS_SET(c, STATE, S_LINKED);
    if (known[K_CLASS]) {
        refs = 0;
        uint32_t bytes = place_fields(c, (CLASS_GET(known[K_CLASS], SIZE) + 7) & ~7u, ACC_STATIC, &refs);
        CLASS_SET(c, STATIC_SIZE, bytes);
        if (refs) { Ref s = class_alloc(4 * refs); list_refs(c, ACC_STATIC, s); CLASS_SET(c, STATIC_REFS, s); CLASS_SET(c, STATIC_REF_COUNT, refs); }
        if (primitive_class['I']) make_mirror(c);
    }
    if (config.test && sym_is(name, "T")) test_replace(c);
    if (config.verbose_class) say_loaded(name);
    return LOAD_OK;
}

static LoadResult parse(Ref bytes, uint32_t length, Ref name, uint32_t loader, Ref *c) {
    switch (class_parse(bytes, length, name, loader, c)) {
    case DEFINE_OK: break;
    case DEFINE_FORMAT: return fail(LOAD_FORMAT, "Truncated or damaged class file %s", name ? sym_text(name) : "");
    case DEFINE_VERSION: return fail(LOAD_VERSION, "%s has been compiled by a more recent version of the Java Runtime (class file version %u.%u), this version of the Java Runtime only recognizes class file versions up to 52.0",
                                     name ? sym_text(name) : "A class", mem_r8(bytes + 6) * 256u + mem_r8(bytes + 7), mem_r8(bytes + 4) * 256u + mem_r8(bytes + 5));
    case DEFINE_NAME: return fail(LOAD_NAME, "%s (wrong name: %s)", sym_text(name), sym_text(CLASS_GET(*c, NAME)));
    }
    return LOAD_OK;
}
LoadResult class_prepare(Ref bytes, uint32_t length, Ref name, uint32_t loader, Ref *out) {
    Ref c;
    LoadResult r = parse(bytes, length, name, loader, &c);
    if (r) return r;
    Ref own = CLASS_GET(c, NAME);
    if (class_known(own, loader)) return fail(LOAD_TWICE, "duplicate class definition for name: \"%s\"", sym_text(own));
    *out = c;
    return LOAD_OK;
}
LoadResult class_anonymous(Ref bytes, uint32_t length, Ref host, Ref *out) {
    static uint32_t number;
    Ref c;
    LoadResult r = parse(bytes, length, 0, CLASS_GET(host, LOADER), &c);
    if (r) return r;
    Ref own = CLASS_GET(c, NAME);
    uint32_t n = sym_length(own);
    char end[16];
    snprintf(end, sizeof end, "/%u", (unsigned)++number);
    Ref text = native_alloc(n + sizeof end);
    if (!text) return fail(LOAD_BIG, "no memory for a name");
    mem_copy(text, sym_bytes(own), n);
    mem_write(text + n, end, (uint32_t)strlen(end));
    CLASS_SET(c, NAME, sym_from(text, n + (uint32_t)strlen(end)));
    native_free(text);
    CLASS_SET(c, HOST, host);
    CLASS_SET(c, PLACE, CLASS_GET(host, PLACE));
    for (uint32_t i = 1, count = CLASS_GET(c, CP_COUNT); i < count; ++i) if (cp_tag(c, i) == CP_CLASS && cp_value(c, i) == own) mem_w32(cp_slot(c, i), c);     // it means itself
    *out = c;
    return LOAD_OK;
}
LoadResult class_link(Ref c, Ref *ask) {
    class_record(CLASS_GET(c, NAME), CLASS_GET(c, LOADER), c);      // a superclass that needs this class finds it unfinished
    LoadResult r = link(c, ask);
    if (r) class_forget(c);
    return r;
}
LoadResult class_define(Ref bytes, uint32_t length, Ref name, uint32_t loader, Ref *out) {
    Ref ask;
    LoadResult r = class_prepare(bytes, length, name, loader, out);
    return r ? r : class_link(*out, &ask);
}

static bool of_library(Ref name) {                      // only then can the library have it: a program's own classes are not looked for there
    static const char *const starts[] = {"java/", "javax/", "sun/", "com/sun/", "com/oracle/", "jdk/", "vm/", "org/ietf/", "org/jcp/", "org/lwjgl/", "org/omg/", "org/w3c/", "org/xml/"};
    char start[12];
    sym_copy(name, start, sizeof start);
    for (unsigned i = 0; i < sizeof starts / sizeof *starts; ++i) if (!strncmp(start, starts[i], strlen(starts[i]))) return true;
    return false;
}
LoadResult class_load(Ref name, uint32_t loader, Ref *out) {
    Ref c = class_known(name, loader), bytes;
    if (c) {
        *out = c;
        return CLASS_GET(c, STATE) == S_PARSED ? fail(LOAD_CIRCULAR, "%s", sym_text(name)) : LOAD_OK;
    }
    if (plat_stack_low()) return fail(LOAD_DEEP, "%s", sym_text(name));
    Ref text = sym_bytes(name);
    if (mem_r8(text) == '[') {
        uint32_t n = sym_length(name);
        uint8_t type = n > 1 ? mem_r8(text + 1) : 0;
        Ref element = 0;
        if (type == 'L' && n > 3 && mem_r8(text + n - 1) == ';') { LoadResult r = class_load(sym_from(text + 2, n - 3), loader, &element); if (r) { *out = element; return r; } }
        else if (type == '[') { LoadResult r = class_load(sym_from(text + 1, n - 1), loader, &element); if (r) { *out = element; return r; } }
        else if (n == 2 && type < 128 && primitive_class[type] && type != 'V') element = primitive_class[type];
        else return fail(LOAD_MISSING, "%s", sym_text(name));
        *out = class_array_of(element);
        if (CLASS_GET(*out, LOADER) != loader) class_record(name, loader, *out);
        return LOAD_OK;
    }
    if (loader == PROGRAM && of_library(name)) {
        LoadResult r = class_load(name, 0, out);
        if (r != LOAD_MISSING || strcmp(load_detail, sym_text(name))) return r;
    }
    uint32_t length, place = loader > PROGRAM ? 0 : path_find(name, !loader, &bytes, &length);
    if (!place && loader) { *out = name; return LOAD_ASK; }
    if (!place) return fail(LOAD_MISSING, "%s", sym_text(name));
    LoadResult r = class_prepare(bytes, length, name, loader, out);
    native_free(bytes);
    if (r) return r;
    Ref made = *out, ask = 0;
    CLASS_SET(made, PLACE, place);
    r = class_link(made, &ask);
    if (r == LOAD_ASK) *out = ask;
    return r;
}
Ref class_find(Ref name, uint32_t loader) { Ref c; return class_load(name, loader, &c) ? 0 : c; }

// ---- classes without a file ----

static Ref bare_class(Ref name, uint32_t loader, uint32_t flags, uint32_t access) {
    Ref c = class_alloc(4 * C_WORDS);
    CLASS_SET(c, NAME, name); CLASS_SET(c, LOADER, loader); CLASS_SET(c, FLAGS, flags); CLASS_SET(c, ACCESS, access);
    CLASS_SET(c, STATE, S_READY);
    if (known[K_CLASS]) CLASS_SET(c, STATIC_SIZE, CLASS_GET(known[K_CLASS], SIZE));
    add_to_all(c);
    return c;
}
Ref class_array_of(Ref element) {
    Ref c = CLASS_GET(element, ARRAY);
    if (c) return c;
    char name[600];
    uint32_t n = 0;
    name[n++] = '[';
    uint32_t flags = CLASS_GET(element, FLAGS);
    if (flags & CF_PRIMITIVE) { name[n++] = (char)CLASS_GET(element, TYPE); name[n] = 0; }
    else if (flags & CF_ARRAY) sym_copy(CLASS_GET(element, NAME), name + n, sizeof name - n);
    else { name[n++] = 'L'; sym_copy(CLASS_GET(element, NAME), name + n, sizeof name - n - 1); strcat(name, ";"); }
    Ref bottom = element;
    while (CLASS_GET(bottom, FLAGS) & CF_ARRAY) bottom = CLASS_GET(bottom, ELEM);
    c = bare_class(sym(name), CLASS_GET(element, LOADER), CF_ARRAY, ACC_FINAL | ACC_ABSTRACT | (CLASS_GET(bottom, ACCESS) & ACC_PUBLIC));
    CLASS_SET(c, SUPER, known[K_OBJECT]);
    static Ref faces;
    if (!faces) { faces = class_alloc(8); mem_w32(faces, known[K_CLONEABLE]); mem_w32(faces + 4, known[K_SERIALIZABLE]); }
    CLASS_SET(c, IFACES, faces); CLASS_SET(c, IFACE_COUNT, 2);
    CLASS_SET(c, VTABLE, CLASS_GET(known[K_OBJECT], VTABLE)); CLASS_SET(c, VLEN, CLASS_GET(known[K_OBJECT], VLEN));
    CLASS_SET(c, ELEM, element); CLASS_SET(c, DIMS, CLASS_GET(element, DIMS) + 1);
    CLASS_SET(c, TYPE, flags & CF_PRIMITIVE ? CLASS_GET(element, TYPE) : flags & CF_ARRAY ? '[' : 'L');
    CLASS_SET(element, ARRAY, c);
    class_record(CLASS_GET(c, NAME), CLASS_GET(c, LOADER), c);
    make_mirror(c);
    return c;
}

Ref method_new(Ref c, const char *name, const char *desc, uint32_t access, uint32_t native, uint32_t flags) {
    Ref m = class_alloc(4 * M_WORDS);
    METHOD_SET(m, CLASS, c); METHOD_SET(m, NAME, sym(name)); METHOD_SET(m, DESC, sym(desc)); METHOD_SET(m, ACCESS, access | ACC_NATIVE); METHOD_SET(m, NATIVE, native);
    METHOD_SET(m, FLAGS, flags);
    uint32_t words = !(access & ACC_STATIC);
    for (const char *p = desc + 1; *p != ')'; ++p) { words += *p == 'J' || *p == 'D' ? 2 : 1; while (*p == '[') ++p; if (*p == 'L') while (*p != ';') ++p; }
    METHOD_SET(m, ARGS, words);
    METHOD_SET(m, RETURN, mem_r8(sym_bytes(METHOD_GET(m, DESC)) + (uint32_t)(strchr(desc, ')') - desc) + 1));
    return m;
}

static Ref need(const char *name) {
    Ref c;
    if (class_load(sym(name), 0, &c)) vm_fatal("the class library cannot be used: %s: %s", name, load_detail);
    return c;
}
void link_start(void) {
    known[K_OBJECT] = need("java/lang/Object");
    known[K_CLASS] = need("java/lang/Class");
    known[K_CLONEABLE] = need("java/lang/Cloneable");
    known[K_SERIALIZABLE] = need("java/io/Serializable");
    // The classes so far have no java.lang.Class yet. Strings, which some constants need, come first.
    uint32_t base = (CLASS_GET(known[K_CLASS], SIZE) + 7) & ~7u;
    known[K_STRING] = need("java/lang/String");
    static const struct { char type; const char *name; } types[] = {{'Z', "boolean"}, {'B', "byte"}, {'C', "char"}, {'S', "short"}, {'I', "int"}, {'J', "long"}, {'F', "float"}, {'D', "double"}, {'V', "void"}};
    for (unsigned i = 0; i < sizeof types / sizeof *types; ++i) {
        Ref c = primitive_class[(int)types[i].type] = bare_class(sym(types[i].name), 0, CF_PRIMITIVE, ACC_PUBLIC | ACC_FINAL | ACC_ABSTRACT);
        CLASS_SET(c, TYPE, (uint8_t)types[i].type);
    }
    for (Ref c = all_classes; c; c = CLASS_GET(c, ALL)) {
        if (!CLASS_GET(c, STATIC_SIZE)) {
            uint32_t refs = 0;
            CLASS_SET(c, STATIC_SIZE, place_fields(c, base, ACC_STATIC, &refs));
            if (refs) { Ref s = class_alloc(4 * refs); list_refs(c, ACC_STATIC, s); CLASS_SET(c, STATIC_REFS, s); CLASS_SET(c, STATIC_REF_COUNT, refs); }
        }
    }
    for (Ref c = all_classes; c; c = CLASS_GET(c, ALL)) if (!CLASS_GET(c, MIRROR)) make_mirror(c);
    known[K_THROWABLE] = need("java/lang/Throwable");
    known[K_REFERENCE] = need("java/lang/ref/Reference");
    known[K_THREAD] = need("java/lang/Thread");
}
