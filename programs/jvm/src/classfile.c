// Reads .class files into class records. Code, line numbers and exception tables stay in their
// original form, in native memory, until the class is linked.
#include "class.h"

typedef struct { Ref at, end; bool bad; } Reader;
static bool has(Reader *r, uint32_t n) { if (r->end - r->at < n) { r->bad = true; r->at = r->end; return false; } return true; }
static uint32_t u1(Reader *r) { return has(r, 1) ? mem_r8(r->at++) : 0; }
static uint32_t u2(Reader *r) { uint32_t a = u1(r); return a << 8 | u1(r); }
static uint32_t u4(Reader *r) { uint32_t a = u2(r); return a << 16 | u2(r); }

static uint32_t utf8(Reader *r, Ref c, uint32_t i) {
    if (i && i < CLASS_GET(c, CP_COUNT) && cp_tag(c, i) == CP_UTF8) return cp_value(c, i);
    r->bad = true;
    return 0;
}
static uint32_t class_name(Reader *r, Ref c, uint32_t i) {
    if (i && i < CLASS_GET(c, CP_COUNT) && cp_tag(c, i) == CP_CLASS) return cp_value(c, i);
    r->bad = true;
    return 0;
}
// Bytes kept as they are: a length word and the bytes.
static Ref keep(Reader *r, uint32_t n) {
    if (!has(r, n)) return 0;
    Ref to = class_alloc(4 + n);
    mem_w32(to, n);
    mem_copy(to + 4, r->at, n);
    r->at += n;
    return to;
}
static Ref keep_native(Reader *r, uint32_t n) {
    if (!has(r, n)) return 0;
    Ref to = native_alloc(n ? n : 1);
    mem_copy(to, r->at, n);
    r->at += n;
    return to;
}

static void read_pool(Reader *r, Ref c) {
    uint32_t n = u2(r);
    if (!n) { r->bad = true; return; }
    Ref cp = class_alloc(4 * n), tags = class_alloc(n), slots = class_alloc(8 * n);
    CLASS_SET(c, CP, cp); CLASS_SET(c, TAGS, tags); CLASS_SET(c, SLOTS, slots); CLASS_SET(c, CP_COUNT, n);
    for (uint32_t i = 1; i < n && !r->bad; ++i) {
        uint32_t tag = u1(r), v = 0;
        mem_w8(tags + i, (uint8_t)tag);
        switch (tag) {
        case CP_UTF8: { uint32_t l = u2(r); if (has(r, l)) { v = sym_from(r->at, l); r->at += l; } break; }
        case CP_INT: case CP_FLOAT: v = u4(r); break;
        case CP_LONG: case CP_DOUBLE: {
            if (i + 1 >= n) { r->bad = true; return; }
            uint32_t high = u4(r);
            mem_w32(cp + 4 * i, u4(r));
            mem_w32(cp + 4 * ++i, high);
            continue;
        }
        case CP_CLASS: case CP_STRING: case CP_MTYPE: v = u2(r); break;
        case CP_FIELD: case CP_METHOD: case CP_IMETHOD: case CP_NAMETYPE: case CP_INDY: v = u4(r); break;
        case CP_HANDLE: v = u1(r) << 16; v |= u2(r); break;
        default: r->bad = true;
        }
        mem_w32(cp + 4 * i, v);
    }
    for (uint32_t i = 1; i < n && !r->bad; ++i) {
        uint32_t tag = cp_tag(c, i), v = cp_value(c, i), a = v >> 16, b = v & 0xffff;
        if (tag == CP_LONG || tag == CP_DOUBLE) ++i;
        else if (tag == CP_CLASS || tag == CP_STRING || tag == CP_MTYPE) mem_w32(cp + 4 * i, utf8(r, c, v));
        else if (tag == CP_NAMETYPE) { utf8(r, c, a); utf8(r, c, b); }
        else if (tag == CP_FIELD || tag == CP_METHOD || tag == CP_IMETHOD) { if (!a || a >= n || cp_tag(c, a) != CP_CLASS || !b || b >= n || cp_tag(c, b) != CP_NAMETYPE) r->bad = true; }
        else if (tag == CP_INDY) { if (!b || b >= n || cp_tag(c, b) != CP_NAMETYPE) r->bad = true; }
        else if (tag == CP_HANDLE) { if (!b || b >= n) r->bad = true; }
    }
}

typedef struct { Reader r; Ref name; } Attribute;
static bool attribute(Reader *r, Ref c, Attribute *a) {
    a->name = utf8(r, c, u2(r));
    uint32_t n = u4(r);
    if (!has(r, n)) return false;
    a->r = (Reader){r->at, r->at + n, false};
    r->at += n;
    return !r->bad;
}
static uint32_t rest(Attribute *a) { return a->r.end - a->r.at; }

static void read_code(Reader *r, Ref c, Ref m) {
    METHOD_SET(m, STACK, u2(r));
    METHOD_SET(m, LOCALS, u2(r));
    uint32_t n = u4(r);
    if (!n || n > 65535) { r->bad = true; return; }
    METHOD_SET(m, CODE_LEN, n);
    METHOD_SET(m, CODE, keep_native(r, n));
    n = u2(r);
    METHOD_SET(m, EXC_COUNT, n);
    METHOD_SET(m, EXC, keep_native(r, 8 * n));
    Attribute a;
    for (uint32_t k = u2(r); k-- && attribute(r, c, &a);) {
        if (!sym_is(a.name, "LineNumberTable")) continue;
        n = u2(&a.r);
        if (METHOD_GET(m, LINES)) continue;             // a second table is allowed and rare: the first is enough for traces
        METHOD_SET(m, LINES, keep_native(&a.r, 4 * n));
        METHOD_SET(m, LINE_COUNT, a.r.bad ? 0 : n);
        if (a.r.bad) r->bad = true;
    }
}

// Words of arguments without the receiver, and the letter of the result. 0xffff for a bad descriptor.
static uint32_t descriptor_words(Ref s, uint32_t *result) {
    Ref p = sym_bytes(s), end = p + sym_length(s);
    uint32_t words = 0;
    if (p == end || mem_r8(p++) != '(') return 0xffff;
    while (p < end && mem_r8(p) != ')') {
        uint8_t t = mem_r8(p);
        words += t == 'J' || t == 'D' ? 2 : 1;
        while (p < end && mem_r8(p) == '[') ++p;
        if (p < end && mem_r8(p) == 'L') while (p < end && mem_r8(p) != ';') ++p;
        ++p;
    }
    if (p + 1 >= end) return 0xffff;
    *result = mem_r8(p + 1);
    return words;
}

static DefineResult parse(Reader *r, Ref expected, uint32_t loader, Ref *out) {
    if (u4(r) != 0xcafebabe) return DEFINE_FORMAT;
    uint32_t minor = u2(r), major = u2(r);
    if (r->bad) return DEFINE_FORMAT;
    if (major > 52 || major < 45) return DEFINE_VERSION;
    Ref c = class_alloc(4 * C_WORDS);
    CLASS_SET(c, VERSION, minor << 16 | major);
    CLASS_SET(c, LOADER, loader);
    read_pool(r, c);
    if (r->bad) return DEFINE_FORMAT;
    CLASS_SET(c, ACCESS, u2(r));
    CLASS_SET(c, NAME, class_name(r, c, u2(r)));
    uint32_t super = u2(r);
    CLASS_SET(c, SUPER_NAME, super ? class_name(r, c, super) : 0);
    uint32_t n = u2(r);
    CLASS_SET(c, IFACE_COUNT, n);
    Ref list = class_alloc(4 * n);
    CLASS_SET(c, IFACES, list);
    for (uint32_t i = 0; i < n && !r->bad; ++i) mem_w32(list + 4 * i, class_name(r, c, u2(r)));
    if (r->bad) return DEFINE_FORMAT;
    if (expected && CLASS_GET(c, NAME) != expected) { *out = c; return DEFINE_NAME; }

    Attribute a;
    n = u2(r);
    CLASS_SET(c, FIELD_COUNT, n);
    CLASS_SET(c, FIELDS, class_alloc(4 * F_WORDS * n));
    for (uint32_t i = 0; i < n && !r->bad; ++i) {
        Ref f = class_field(c, i);
        FIELD_SET(f, CLASS, c);
        FIELD_SET(f, ACCESS, u2(r));
        FIELD_SET(f, NAME, utf8(r, c, u2(r)));
        FIELD_SET(f, DESC, utf8(r, c, u2(r)));
        for (uint32_t k = u2(r); k-- && attribute(r, c, &a);) {
            if (sym_is(a.name, "ConstantValue")) { uint32_t v = u2(&a.r); FIELD_SET(f, CONST, v); if (!v || v >= CLASS_GET(c, CP_COUNT)) r->bad = true; }
            else if (sym_is(a.name, "Signature")) FIELD_SET(f, SIGNATURE, utf8(r, c, u2(&a.r)));
            else if (sym_is(a.name, "RuntimeVisibleAnnotations")) FIELD_SET(f, ANNOTATIONS, keep(&a.r, rest(&a)));
        }
    }
    n = u2(r);
    CLASS_SET(c, METHOD_COUNT, n);
    CLASS_SET(c, METHODS, class_alloc(4 * M_WORDS * n));
    for (uint32_t i = 0; i < n && !r->bad; ++i) {
        Ref m = class_method(c, i);
        METHOD_SET(m, CLASS, c);
        METHOD_SET(m, SLOT, i);
        METHOD_SET(m, VINDEX, 0xffffffffu);
        uint32_t access = u2(r), result = 0;
        METHOD_SET(m, NAME, utf8(r, c, u2(r)));
        METHOD_SET(m, DESC, utf8(r, c, u2(r)));
        if (r->bad) return DEFINE_FORMAT;
        if (sym_is(METHOD_GET(m, NAME), "<clinit>")) { access |= ACC_STATIC; METHOD_SET(m, FLAGS, MF_CLINIT); }
        if (sym_is(METHOD_GET(m, NAME), "<init>")) METHOD_SET(m, FLAGS, MF_INIT);
        METHOD_SET(m, ACCESS, access);
        uint32_t words = descriptor_words(METHOD_GET(m, DESC), &result);
        if (words > 255) return DEFINE_FORMAT;
        METHOD_SET(m, ARGS, words + !(access & ACC_STATIC));
        METHOD_SET(m, RETURN, result);
        for (uint32_t k = u2(r); k-- && attribute(r, c, &a);) {
            if (sym_is(a.name, "Code")) { if (METHOD_GET(m, CODE)) return DEFINE_FORMAT; read_code(&a.r, c, m); if (a.r.bad) r->bad = true; }
            else if (sym_is(a.name, "Exceptions")) METHOD_SET(m, THROWS, keep(&a.r, rest(&a)));
            else if (sym_is(a.name, "Signature")) METHOD_SET(m, SIGNATURE, utf8(r, c, u2(&a.r)));
            else if (sym_is(a.name, "RuntimeVisibleAnnotations")) METHOD_SET(m, ANNOTATIONS, keep(&a.r, rest(&a)));
            else if (sym_is(a.name, "RuntimeVisibleParameterAnnotations")) METHOD_SET(m, PARAM_ANNOTATIONS, keep(&a.r, rest(&a)));
            else if (sym_is(a.name, "AnnotationDefault")) METHOD_SET(m, DEFAULT, keep(&a.r, rest(&a)));
        }
        if (!METHOD_GET(m, CODE) != !!(access & (ACC_NATIVE | ACC_ABSTRACT))) r->bad = true;
        if (METHOD_GET(m, CODE) && METHOD_GET(m, LOCALS) < METHOD_GET(m, ARGS)) r->bad = true;
    }
    for (uint32_t k = u2(r); k-- && attribute(r, c, &a);) {
        if (sym_is(a.name, "SourceFile")) CLASS_SET(c, SOURCE, utf8(r, c, u2(&a.r)));
        else if (sym_is(a.name, "Signature")) CLASS_SET(c, SIGNATURE, utf8(r, c, u2(&a.r)));
        else if (sym_is(a.name, "InnerClasses")) CLASS_SET(c, INNER, keep(&a.r, rest(&a)));
        else if (sym_is(a.name, "EnclosingMethod")) CLASS_SET(c, ENCLOSING, keep(&a.r, rest(&a)));
        else if (sym_is(a.name, "RuntimeVisibleAnnotations")) CLASS_SET(c, ANNOTATIONS, keep(&a.r, rest(&a)));
        else if (sym_is(a.name, "BootstrapMethods")) CLASS_SET(c, BOOTSTRAP, keep(&a.r, rest(&a)));
    }
    if (r->bad || r->at != r->end) return DEFINE_FORMAT;
    *out = c;
    return DEFINE_OK;
}

DefineResult class_parse(Ref bytes, uint32_t length, Ref expected, uint32_t loader, Ref *out) {
    Reader r = {bytes, bytes + length, false};
    return parse(&r, expected, loader, out);
}
