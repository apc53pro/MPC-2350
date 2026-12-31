// A call site's first run makes a class file `Outer$$Lambda$N`, as desktop Java does, but without Java code:
//     final synthetic class Outer$$Lambda$N implements Interface, Markers... {
//         final Type arg$1; ...                       the captured values
//         static Interface make(Type, ...)            without captured values it returns one object, made by the static initializer
//         public Result method(Types)                 and its bridges: converts, calls the target, converts
//     }
#include "lambda.h"
#include "class.h"
#include "heap.h"
#include "native.h"
#include <stdio.h>
#include <string.h>

enum { TEXT = 700, LONG_TEXT = 3000, MOST_BYTES = 8000 };         // a class or a member; the types of a method
typedef struct { uint8_t bytes[MOST_BYTES]; uint32_t used; } Out;
static Out pool, methods, code;
static uint32_t pool_count, method_count;
static bool too_big;

static void b1(Out *o, uint32_t v) { if (o->used < MOST_BYTES) o->bytes[o->used++] = (uint8_t)v; else too_big = true; }
static void b2(Out *o, uint32_t v) { b1(o, v >> 8); b1(o, v); }
static void b4(Out *o, uint32_t v) { b2(o, v >> 16); b2(o, v); }
static void append(Out *o, const Out *from) { for (uint32_t i = 0; i < from->used; ++i) b1(o, from->bytes[i]); }

static uint32_t utf(const char *s) {
    b1(&pool, CP_UTF8); b2(&pool, (uint32_t)strlen(s));
    while (*s) b1(&pool, (uint8_t)*s++);
    return pool_count++;
}
static uint32_t named(uint32_t tag, const char *s) { uint32_t u = utf(s); b1(&pool, tag); b2(&pool, u); return pool_count++; }      // a class, a string
static uint32_t member(uint32_t tag, const char *cls, const char *name, const char *desc) {
    uint32_t c = named(CP_CLASS, cls), n = utf(name), d = utf(desc);
    b1(&pool, CP_NAMETYPE); b2(&pool, n); b2(&pool, d);
    ++pool_count;
    b1(&pool, tag); b2(&pool, c); b2(&pool, pool_count - 1);
    return pool_count++;
}
static void op2(uint32_t op, uint32_t operand) { b1(&code, op); b2(&code, operand); }
enum { ALOAD_0 = 0x2a, ALOAD = 0x19, DUP = 0x59, LDC_W = 0x13, SIPUSH = 0x11, AASTORE = 0x53, GETSTATIC = 0xb2, PUTSTATIC, GETFIELD, PUTFIELD, CALL_VIRTUAL, CALL_SPECIAL, CALL_STATIC, CALL_INTERFACE, NEW = 0xbb, NEW_ARRAY = 0xbd, CAST = 0xc0, RETURN = 0xb1 };

// ---- types, as they are written in descriptors ----

typedef struct { char letter; uint8_t bits; const char *box, *get; } Primitive;
static const Primitive primitives[] = {
    {'Z', 1, "java/lang/Boolean", "booleanValue"}, {'B', 8, "java/lang/Byte", "byteValue"}, {'C', 16, "java/lang/Character", "charValue"}, {'S', 16, "java/lang/Short", "shortValue"},
    {'I', 32, "java/lang/Integer", "intValue"}, {'J', 64, "java/lang/Long", "longValue"}, {'F', 32, "java/lang/Float", "floatValue"}, {'D', 64, "java/lang/Double", "doubleValue"},
};
static const Primitive *primitive(const char *type) {
    for (unsigned i = 0; i < sizeof primitives / sizeof *primitives; ++i) if (primitives[i].letter == *type) return &primitives[i];
    return NULL;
}
static const char *next_type(const char *p, char *to) {     // copies one type and returns what follows; NULL at the end of the parameters
    const char *start = p;
    if (*p == ')') return NULL;
    while (*p == '[') ++p;
    if (*p == 'L') while (*p != ';') ++p;
    ++p;
    size_t n = (size_t)(p - start);
    if (n >= TEXT) { too_big = true; n = TEXT - 1; }
    memcpy(to, start, n);
    to[n] = 0;
    return p;
}
static const char *class_name(const char *type, char *to) {   // Lx; is x, arrays stay as they are
    if (*type != 'L') return type;
    size_t n = strlen(type) - 2;
    if (n >= TEXT) { too_big = true; n = TEXT - 1; }
    memcpy(to, type + 1, n);
    to[n] = 0;
    return to;
}
static const Primitive *boxed(const char *type) {
    if (*type == 'L') for (unsigned i = 0; i < sizeof primitives / sizeof *primitives; ++i) { size_t n = strlen(primitives[i].box); if (!strncmp(type + 1, primitives[i].box, n) && type[n + 1] == ';') return &primitives[i]; }
    return NULL;
}
static void load(const char *type, uint32_t slot) { b1(&code, *type == 'J' ? 0x16 : *type == 'F' ? 0x17 : *type == 'D' ? 0x18 : *type == 'L' || *type == '[' ? ALOAD : 0x15); b1(&code, slot); }
static void give(const char *type) { b1(&code, *type == 'J' ? 0xad : *type == 'F' ? 0xae : *type == 'D' ? 0xaf : *type == 'V' ? RETURN : *type == 'L' || *type == '[' ? 0xb0 : 0xac); }
static void cast(const char *from, const char *to) {
    char name[TEXT];
    if (strcmp(from, to) && strcmp(to, "Ljava/lang/Object;")) op2(CAST, named(CP_CLASS, class_name(to, name)));
}
static void widen(char from, char to) {
    uint32_t op = 0;
    if (from == 'J') op = to == 'F' ? 0x89 : to == 'D' ? 0x8a : 0;
    else if (from == 'F') op = to == 'D' ? 0x8d : 0;
    else if (from != 'D') op = to == 'J' ? 0x85 : to == 'F' ? 0x86 : to == 'D' ? 0x87 : 0;
    if (op) b1(&code, op);
}
static void box(const Primitive *p) {
    char desc[60];
    snprintf(desc, sizeof desc, "(%c)L%s;", p->letter, p->box);
    op2(CALL_STATIC, member(CP_METHOD, p->box, "valueOf", desc));
}
static void unbox(const char *type, const Primitive *p) {
    char desc[4] = {'(', ')', p->letter, 0}, name[TEXT];
    op2(CALL_VIRTUAL, member(CP_METHOD, class_name(type, name), p->get, desc));
}
// What is on the stack becomes the target's type: LambdaMetafactory's rules. `use` is the type at this use of the interface.
static void convert(const char *from, const char *to, const char *use) {
    if (*from == 'V' || *to == 'V') return;
    const Primitive *a = primitive(from), *b = primitive(to);
    if (a && b) { widen(a->letter, b->letter); return; }
    if (a) {
        const Primitive *wanted = boxed(to);
        if (wanted) widen(a->letter, wanted->letter);
        box(wanted ? wanted : a);
        return;
    }
    if (primitive(use)) use = from;
    cast(from, use);
    if (!b) { cast(use, to); return; }
    const Primitive *has = boxed(use);
    if (has && has->bits < b->bits) { unbox(use, has); widen(has->letter, b->letter); return; }
    if (has) { unbox(use, b); return; }
    const char *box_type = b->letter == 'Z' ? "Ljava/lang/Boolean;" : b->letter == 'C' ? "Ljava/lang/Character;" : "Ljava/lang/Number;";
    cast(use, box_type);
    unbox(box_type, b);
}

// ---- the class ----

typedef struct { uint32_t kind, tag; char cls[TEXT], name[TEXT], desc[LONG_TEXT]; } Target;
typedef struct {
    char outer[TEXT], own[TEXT + 30], interface[TEXT], method[TEXT];
    char made[LONG_TEXT];                       // what the site gives and gets: (captured)Interface
    char erased[LONG_TEXT], use[LONG_TEXT];           // the interface's method, and its types at this use
    Target target;
} Site;

static void add_method(uint32_t access, const char *name, const char *desc, uint32_t stack, uint32_t locals) {
    uint32_t n = utf(name), d = utf(desc);
    static uint32_t code_name;
    if (!method_count++) code_name = utf("Code");
    b2(&methods, access); b2(&methods, n); b2(&methods, d); b2(&methods, 1);
    b2(&methods, code_name); b4(&methods, 12 + code.used);
    b2(&methods, stack); b2(&methods, locals); b4(&methods, code.used);
    append(&methods, &code);
    b2(&methods, 0); b2(&methods, 0);
    code.used = 0;
}
static uint32_t words_of(const char *desc) {
    char type[TEXT];
    uint32_t n = 0;
    for (const char *p = desc + 1; (p = next_type(p, type));) n += type_words((uint8_t)*type);
    return n;
}
static uint32_t captured(const Site *s, uint32_t i, const char *type) { char name[16]; snprintf(name, sizeof name, "arg$%u", (unsigned)i + 1); return member(CP_FIELD, s->own, name, type); }

static void add_forwarding(const Site *s, const char *desc) {
    static char type[TEXT], to[TEXT], use[TEXT], receiver[TEXT];
    const Target *t = &s->target;
    bool instance = t->kind != 6 && t->kind != 8;
    const char *wanted = t->desc + 1, *uses = s->use + 1;           // the target's parameters still to be filled
    uint32_t i = 0, slot = 1;
    snprintf(receiver, sizeof receiver, *t->cls == '[' ? "%s" : "L%s;", t->cls);
    if (t->kind == 8) { op2(NEW, named(CP_CLASS, t->cls)); b1(&code, DUP); }
    for (const char *p = s->made + 1; (p = next_type(p, type)); ++i) {
        b1(&code, ALOAD_0);
        op2(GETFIELD, captured(s, i, type));
        if (instance && !i) continue;
        const char *next = next_type(wanted, to);
        if (next) wanted = next;
    }
    for (const char *p = desc + 1; (p = next_type(p, type)); ++i) {
        uses = next_type(uses, use);
        const char *into = receiver;
        if (!instance || i) { wanted = next_type(wanted, to); into = to; }
        load(type, slot);
        slot += type_words((uint8_t)*type);
        convert(type, into, use);
    }
    uint32_t m = member(t->tag, t->cls, t->name, t->desc), words = words_of(t->desc);
    op2(t->kind == 5 ? CALL_VIRTUAL : t->kind == 6 ? CALL_STATIC : t->kind == 9 ? CALL_INTERFACE : CALL_SPECIAL, m);
    if (t->kind == 9) { b1(&code, words + 1); b1(&code, 0); }
    const char *result = strchr(desc, ')') + 1;
    convert(t->kind == 8 ? receiver : strchr(t->desc, ')') + 1, result, strchr(s->use, ')') + 1);
    give(result);
    add_method(ACC_PUBLIC, s->method, desc, words + 6, slot);
}
static void add_make(const Site *s) {
    char type[TEXT];
    uint32_t i = 0, slot = 0, own = named(CP_CLASS, s->own);
    if (s->made[1] == ')') {
        char self[TEXT + 40];
        snprintf(self, sizeof self, "L%s;", s->own);
        uint32_t f = member(CP_FIELD, s->own, "one", self);
        op2(NEW, own); op2(PUTSTATIC, f); b1(&code, RETURN);
        add_method(ACC_STATIC, "<clinit>", "()V", 1, 0);
        op2(GETSTATIC, f);
    } else op2(NEW, own);
    for (const char *p = s->made + 1; (p = next_type(p, type)); ++i) {
        b1(&code, DUP);
        load(type, slot);
        slot += type_words((uint8_t)*type);
        op2(PUTFIELD, captured(s, i, type));
    }
    give("L");
    add_method(ACC_STATIC, "make", s->made, 4, slot);
}
static void push_text(const char *s) { op2(LDC_W, named(CP_STRING, s)); }
static void add_replace(const Site *s) {                // for serialization: what $deserializeLambda$ of the outer class makes it from
    static const char *const cls = "java/lang/invoke/SerializedLambda", *const text = "Ljava/lang/String;";
    char type[TEXT], desc[300];
    uint32_t i = 0, count = 0;
    for (const char *p = s->made + 1; (p = next_type(p, type));) ++count;
    op2(NEW, named(CP_CLASS, cls)); b1(&code, DUP);
    op2(LDC_W, named(CP_CLASS, s->outer));
    push_text(s->interface); push_text(s->method); push_text(s->erased);
    op2(SIPUSH, s->target.kind);
    push_text(s->target.cls); push_text(s->target.name); push_text(s->target.desc); push_text(s->use);
    op2(SIPUSH, count); op2(NEW_ARRAY, named(CP_CLASS, "java/lang/Object"));
    for (const char *p = s->made + 1; (p = next_type(p, type)); ++i) {
        b1(&code, DUP); op2(SIPUSH, i); b1(&code, ALOAD_0);
        op2(GETFIELD, captured(s, i, type));
        convert(type, "Ljava/lang/Object;", "Ljava/lang/Object;");
        b1(&code, AASTORE);
    }
    snprintf(desc, sizeof desc, "(Ljava/lang/Class;%s%s%sI%s%s%s%s[Ljava/lang/Object;)V", text, text, text, text, text, text, text);
    op2(CALL_SPECIAL, member(CP_METHOD, cls, "<init>", desc));
    give("L");
    add_method(ACC_PRIVATE | ACC_FINAL, "writeReplace", "()Ljava/lang/Object;", 18, 1);
}

static void text_of(Ref sym, char *to, uint32_t size) { if (sym_length(sym) >= size) too_big = true; sym_copy(sym, to, size); }
static uint32_t big2(Ref at) { return mem_r8(at) * 256u + mem_r8(at + 1); }
static void member_of(Ref cls, uint32_t cp, Target *t) {
    uint32_t v = cp_value(cls, cp), nt = cp_value(cls, v & 0xffff);
    t->tag = cp_tag(cls, cp);
    text_of(cp_value(cls, v >> 16), t->cls, sizeof t->cls); text_of(cp_value(cls, nt >> 16), t->name, sizeof t->name); text_of(cp_value(cls, nt & 0xffff), t->desc, sizeof t->desc);
}
static bool too_large(Thread *t, const Site *s) { vm_throwf(t, "java/lang/InternalError", "a lambda in %.400s is too large", s->outer); return false; }
static bool make_class(Thread *t, Ref cls, uint32_t cp, Ref *made) {
    static Site s;
    static Target boot;
    static char bridge[LONG_TEXT];
    static uint32_t number;
    uint32_t v = cp_value(cls, cp), nt = cp_value(cls, v & 0xffff);
    Ref at = CLASS_GET(cls, BOOTSTRAP), end;
    too_big = false;
    if (at) at += 4;                                    // after its length
    if (!at || (v >> 16) >= big2(at)) { vm_throw(t, "java/lang/ClassFormatError", "a call site without its bootstrap method"); return false; }
    at += 2;
    for (uint32_t i = v >> 16; i--;) at += 4 + 2 * big2(at + 2);
    uint32_t handle = cp_value(cls, big2(at)), count = big2(at + 2);
    member_of(cls, handle & 0xffff, &boot);
    bool alt = !strcmp(boot.name, "altMetafactory");
    at += 4; end = at + 2 * count;

    text_of(CLASS_GET(cls, NAME), s.outer, sizeof s.outer);
    text_of(cp_value(cls, nt >> 16), s.method, sizeof s.method);
    text_of(cp_value(cls, nt & 0xffff), s.made, sizeof s.made);
    if (too_big) return too_large(t, &s);               // a cut text is not looked into
    class_name(strchr(s.made, ')') + 1, s.interface);
    snprintf(s.own, sizeof s.own, "%s$$Lambda$%u", s.outer, (unsigned)++number);
    text_of(cp_value(cls, big2(at)), s.erased, sizeof s.erased);
    handle = cp_value(cls, big2(at + 2));
    s.target.kind = handle >> 16;
    member_of(cls, handle & 0xffff, &s.target);
    text_of(cp_value(cls, big2(at + 4)), s.use, sizeof s.use);
    at += 6;

    pool.used = methods.used = code.used = method_count = 0;
    pool_count = 1;
    if (too_big) return too_large(t, &s);
    uint32_t own = named(CP_CLASS, s.own), super = named(CP_CLASS, "java/lang/Object"), faces[40], face_count = 1, flags = 0;
    faces[0] = named(CP_CLASS, s.interface);
    if (alt && at < end) { flags = cp_value(cls, big2(at)); at += 2; }
    if (flags & 1 && strcmp(s.interface, "java/io/Serializable")) faces[face_count++] = named(CP_CLASS, "java/io/Serializable");
    if (flags & 2) {
        uint32_t n = cp_value(cls, big2(at));
        for (at += 2; n-- && at < end; at += 2) {
            text_of(cp_value(cls, big2(at)), bridge, sizeof bridge);
            if (face_count < 40 && !(flags & 1 && !strcmp(bridge, "java/io/Serializable"))) faces[face_count++] = named(CP_CLASS, bridge);
        }
    }
    add_make(&s);
    add_forwarding(&s, s.erased);
    if (flags & 4) {
        uint32_t n = cp_value(cls, big2(at));
        for (at += 2; n-- && at < end; at += 2) { text_of(cp_value(cls, big2(at)), bridge, sizeof bridge); if (strcmp(bridge, s.erased)) add_forwarding(&s, bridge); }
    }
    if (flags & 1) add_replace(&s);

    static Out file;                                    // fields and head
    file.used = 0;
    b2(&file, ACC_FINAL | ACC_SUPER | ACC_SYNTHETIC); b2(&file, own); b2(&file, super); b2(&file, face_count);
    for (uint32_t i = 0; i < face_count; ++i) b2(&file, faces[i]);
    static char type[TEXT + 40];
    uint32_t fields = 0;
    for (const char *p = s.made + 1; (p = next_type(p, type));) ++fields;
    b2(&file, fields ? fields : 1);
    if (!fields) {
        snprintf(type, sizeof type, "L%s;", s.own);
        uint32_t n = utf("one"), d = utf(type);
        b2(&file, ACC_STATIC | ACC_FINAL | ACC_PRIVATE); b2(&file, n); b2(&file, d); b2(&file, 0);
    }
    fields = 0;
    for (const char *p = s.made + 1; (p = next_type(p, type));) {
        char name[16];
        snprintf(name, sizeof name, "arg$%u", (unsigned)++fields);
        uint32_t n = utf(name), d = utf(type);
        b2(&file, ACC_FINAL | ACC_PRIVATE); b2(&file, n); b2(&file, d); b2(&file, 0);
    }
    b2(&file, method_count);
    append(&file, &methods);
    b2(&file, 0);
    uint32_t bytes = 10 + pool.used + file.used;
    if (too_big) return too_large(t, &s);
    Ref memory = native_alloc(bytes);
    if (!memory) { throw_memory(t); return false; }
    const uint8_t head[10] = {0xca, 0xfe, 0xba, 0xbe, 0, 0, 0, 52, (uint8_t)(pool_count >> 8), (uint8_t)pool_count};
    mem_write(memory, head, 10);
    mem_write(memory + 10, pool.bytes, pool.used);
    mem_write(memory + 10 + pool.used, file.bytes, file.used);
    LoadResult r = class_prepare(memory, bytes, 0, CLASS_GET(cls, LOADER), made);
    native_free(memory);
    if (r) { throw_load(t, r); return false; }
    CLASS_SET(*made, PLACE, CLASS_GET(cls, PLACE));
    for (uint32_t i = 0; i < method_count; ++i) { Ref m = class_method(*made, i); METHOD_SET(m, FLAGS, METHOD_GET(m, FLAGS) | MF_HIDDEN); }        // stack traces do not show them
    return true;
}

bool lambda_known(Ref cls, uint32_t cp) {
    Ref at = CLASS_GET(cls, BOOTSTRAP);
    uint32_t i = cp_value(cls, cp) >> 16;
    if (!at || i >= big2(at + 4)) return true;          // make_class says what is wrong
    for (at += 6; i--;) at += 4 + 2 * big2(at + 2);
    if (big2(at + 2) < 3 || cp_tag(cls, big2(at + 4)) != CP_MTYPE || cp_tag(cls, big2(at + 6)) != CP_HANDLE || cp_tag(cls, big2(at + 8)) != CP_MTYPE || cp_value(cls, big2(at + 6)) >> 16 < 5) return false;
    uint32_t v = cp_value(cls, cp_value(cls, big2(at)) & 0xffff);
    Ref name = cp_value(cls, cp_value(cls, v & 0xffff) >> 16);
    return sym_is(cp_value(cls, v >> 16), "java/lang/invoke/LambdaMetafactory") && (sym_is(name, "metafactory") || sym_is(name, "altMetafactory"));
}
bool lambda_site(Thread *t, Ref cls, uint32_t cp, Ref *factory) {
    Ref slot = cp_slot(cls, cp), made = mem_r32(slot + 4), ask;         // {the method, the class while it is not linked}
    if ((*factory = mem_r32(slot))) return true;
    if (!made) {
        if (!make_class(t, cls, cp, &made)) return false;
        mem_w32(slot + 4, made);
    }
    for (LoadResult r; (r = class_link(made, &ask));) {
        if (r == LOAD_ASK && class_resolve(t, ask, CLASS_GET(cls, LOADER), &ask)) continue;
        if (r != LOAD_ASK) { mem_w32(slot + 4, 0); throw_load(t, r); }
        return false;
    }
    static char desc[LONG_TEXT];
    text_of(cp_value(cls, cp_value(cls, cp_value(cls, cp) & 0xffff) & 0xffff), desc, sizeof desc);
    *factory = method_named(made, "make", desc);
    mem_w32(slot, *factory);
    return true;
}
