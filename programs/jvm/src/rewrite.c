// Turns bytecode into the internal form (ops.inc) the first time a method runs.
//
// - Operand types are decided here, and jumps hold their target's unit number.
// - An instruction never crosses a page: PAGE_END continues on the next one.
// - Each jsr gets its own copy of the subroutine, so that every instruction has one set of types.
#include "ops.h"
#include "heap.h"
#include "handles.h"
#include "lambda.h"

#define OP(name, units, take, put) units,
const uint8_t op_units[OP_COUNT_ALL] = {
#include "ops.inc"
};
#undef OP

typedef struct { Ref m, c, code; uint32_t length; bool grows; } Source;       // grows: a call site puts one more word on the stack
static uint32_t b1(Source *s, uint32_t at) { return at < s->length ? mem_r8(s->code + at) : 0; }
static uint32_t b2(Source *s, uint32_t at) { return b1(s, at) << 8 | b1(s, at + 1); }
static uint32_t b4(Source *s, uint32_t at) { return b2(s, at) << 16 | b2(s, at + 2); }

static uint32_t original_length(Source *s, uint32_t pc) {
    static const uint8_t lengths[202] = {
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 2,3,2,3,3,2,2,2,2,2,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,2,2,2,2,2,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,3,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,3,3,3,3,3,3,3, 3,3,3,3,3,3,3,3,3,2,0,0,1,1,1,1, 1,1,3,3,3,3,3,3,3,5,5,3,2,3,1,1,
        3,3,1,1,0,4,3,3,5,5};
    uint32_t op = b1(s, pc), at = (pc + 4) & ~3u;
    if (op == 0xaa) return at + 12 + 4 * (b4(s, at + 8) - b4(s, at + 4) + 1) - pc;
    if (op == 0xab) return at + 8 + 8 * b4(s, at + 4) - pc;
    if (op == 0xc4) return b1(s, pc + 1) == 0x84 ? 6 : 4;
    return op < 202 ? lengths[op] : 1;
}

enum { CONTEXTS = 256 };
typedef struct { uint32_t caller, sub, back; Ref map; } Context;      // map: for each original pc its unit number + 1, while marking: 1 if reached
static Context contexts[CONTEXTS];
static uint32_t context_count;

static uint32_t new_context(Source *s, uint32_t caller, uint32_t sub, uint32_t back) {
    if (context_count == CONTEXTS) vm_fatal("%s.%s has too many jsr instructions", sym_text(CLASS_GET(s->c, NAME)), sym_text(METHOD_GET(s->m, NAME)));
    Context *x = &contexts[context_count];
    *x = (Context){caller, sub, back, native_alloc(4 * (s->length + 1))};
    mem_clear(x->map, 4 * (s->length + 1));
    return context_count++;
}
// The copy of subroutine `sub` that returns to `back` in context x. A subroutine cannot call itself, so when it seems to,
// an exception handler has left it.
static uint32_t context_for(Source *s, uint32_t x, uint32_t sub, uint32_t back, uint32_t *caller) {
    for (uint32_t k = x; k; k = contexts[k].caller) if (contexts[k].sub == sub) { x = contexts[k].caller; break; }
    *caller = x;
    for (uint32_t k = 1; k < context_count; ++k) if (contexts[k].caller == x && contexts[k].sub == sub && contexts[k].back == back) return k;
    return new_context(s, x, sub, back);
}
static uint32_t get(uint32_t x, uint32_t pc) { return mem_r32(contexts[x].map + 4 * pc); }
static bool set(Source *s, uint32_t x, uint32_t pc) {       // true if new
    if (pc >= s->length || get(x, pc)) return false;
    mem_w32(contexts[x].map + 4 * pc, 1);
    return true;
}

static void mark_reached(Source *s) {
    set(s, 0, 0);
    Ref table = METHOD_GET(s->m, EXC);
    for (bool again = true; again;) {
        again = false;
        for (uint32_t x = 0; x < context_count; ++x) {
            uint32_t visited = 0;
            for (uint32_t pc = 0; pc < s->length; ++pc) {
                if (!get(x, pc)) continue;
                ++visited;
                uint32_t op = b1(s, pc), next = pc + original_length(s, pc), target = pc + (uint32_t)(int16_t)b2(s, pc + 1), caller;
                bool falls = true;
                if ((op >= 0x99 && op <= 0xa6) || op == 0xc6 || op == 0xc7) again |= set(s, x, target);
                else if (op == 0xa7) { again |= set(s, x, target); falls = false; }
                else if (op == 0xc8) { again |= set(s, x, pc + b4(s, pc + 1)); falls = false; }
                else if (op == 0xa8 || op == 0xc9) {
                    if (op == 0xc9) target = pc + b4(s, pc + 1);
                    uint32_t k = context_for(s, x, target, next, &caller);
                    again |= set(s, k, target);
                    again |= set(s, caller, next);
                    falls = false;
                } else if (op == 0xaa || op == 0xab) {
                    uint32_t at = (pc + 4) & ~3u;
                    again |= set(s, x, pc + b4(s, at));
                    uint32_t n = op == 0xaa ? b4(s, at + 8) - b4(s, at + 4) + 1 : b4(s, at + 4);
                    for (uint32_t i = 0; i < n; ++i) again |= set(s, x, pc + b4(s, op == 0xaa ? at + 12 + 4 * i : at + 12 + 8 * i));
                    falls = false;
                } else if ((op >= 0xac && op <= 0xb1) || op == 0xbf || op == 0xa9 || (op == 0xc4 && b1(s, pc + 1) == 0xa9)) falls = false;
                if (falls) again |= set(s, x, next);
            }
            if (!visited) continue;
            for (uint32_t i = 0, n = METHOD_GET(s->m, EXC_COUNT); i < n; ++i) {
                uint32_t start = b2(&(Source){0, 0, table, 8 * n}, 8 * i), end = b2(&(Source){0, 0, table, 8 * n}, 8 * i + 2), to = b2(&(Source){0, 0, table, 8 * n}, 8 * i + 4);
                for (uint32_t pc = start; pc < end && pc < s->length; ++pc) if (get(x, pc)) { again |= set(s, x, to); break; }
            }
        }
    }
}

// ---- one instruction ----

typedef struct { uint16_t u[8]; uint32_t n; } Piece;
static void put(Piece *p, uint32_t op, uint32_t x) { p->u[p->n++] = (uint16_t)(op | x << 8); }
static void put16(Piece *p, uint32_t v) { p->u[p->n++] = (uint16_t)v; }
static void put32(Piece *p, uint32_t v) { put16(p, v); put16(p, v >> 16); }
static void constant(Piece *p, int32_t v) {
    if (v == (int8_t)v) put(p, OP_ICONST8, (uint8_t)v);
    else if (v == (int16_t)v) { put(p, OP_ICONST16, 0); put16(p, (uint16_t)v); }
    else { put(p, OP_ICONST32, 0); put32(p, (uint32_t)v); }
}
static void local(Piece *p, uint32_t op, uint32_t n) {
    if (n < 256) put(p, op, n);
    else { put(p, op + (OP_ILOAD_W - OP_ILOAD), 0); put16(p, n); }
}
static void jump(Piece *p, uint32_t op, uint32_t x, uint32_t pc) { put(p, op, 0); put32(p, get(x, pc) - 1); }
static void bound(Piece *p, uint32_t op, uint32_t x, uint32_t cp, uint32_t v) { put(p, op, x); put16(p, cp); put32(p, v); }
static void linked(Piece *p, uint32_t op, uint32_t x, uint32_t cp) { put(p, op, x); put16(p, cp); put32(p, 0); }

static Ref member_type(Source *s, uint32_t cp) { return cp_value(s->c, cp_value(s->c, cp_value(s->c, cp) & 0xffff) & 0xffff); }
static uint32_t field_letter(Source *s, uint32_t cp) { return mem_r8(sym_bytes(member_type(s, cp))); }
static uint32_t argument_words(Ref desc) {
    uint32_t words = 0;
    for (Ref p = sym_bytes(desc) + 1; mem_r8(p) != ')'; ++p) {
        uint8_t t = mem_r8(p);
        words += type_words(t);
        while (mem_r8(p) == '[') ++p;
        if (mem_r8(p) == 'L') while (mem_r8(p) != ';') ++p;
    }
    return words;
}

static Ref make_switch(Source *s, uint32_t x, uint32_t pc) {
    uint32_t at = (pc + 4) & ~3u, op = b1(s, pc);
    if (op == 0xaa) {
        uint32_t low = b4(s, at + 4), n = b4(s, at + 8) - low + 1;
        Ref t = class_alloc(12 + 4 * n);
        mem_w32(t, get(x, pc + b4(s, at)) - 1); mem_w32(t + 4, low); mem_w32(t + 8, low + n - 1);
        for (uint32_t i = 0; i < n; ++i) mem_w32(t + 12 + 4 * i, get(x, pc + b4(s, at + 12 + 4 * i)) - 1);
        return t;
    }
    uint32_t n = b4(s, at + 4);
    Ref t = class_alloc(8 + 8 * n);
    mem_w32(t, get(x, pc + b4(s, at)) - 1); mem_w32(t + 4, n);
    for (uint32_t i = 0; i < n; ++i) { mem_w32(t + 8 + 8 * i, b4(s, at + 8 + 8 * i)); mem_w32(t + 12 + 8 * i, get(x, pc + b4(s, at + 12 + 8 * i)) - 1); }
    return t;
}

// Writes the instruction at pc. While measuring, jump targets are still unknown, but the length is right.
static void translate(Source *s, uint32_t x, uint32_t pc, Piece *p, bool measuring) {
    static const uint8_t simple[] = {       // 0x2e to 0x83
        OP_IALOAD, OP_LALOAD, OP_IALOAD, OP_LALOAD, OP_AALOAD, OP_BALOAD, OP_CALOAD, OP_SALOAD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        OP_IASTORE, OP_LASTORE, OP_IASTORE, OP_LASTORE, OP_AASTORE, OP_BASTORE, OP_CASTORE, OP_CASTORE,
        OP_POP, OP_POP2, OP_DUP, OP_DUP_X1, OP_DUP_X2, OP_DUP2, OP_DUP2_X1, OP_DUP2_X2, OP_SWAP,
        OP_IADD, OP_LADD, OP_FADD, OP_DADD, OP_ISUB, OP_LSUB, OP_FSUB, OP_DSUB, OP_IMUL, OP_LMUL, OP_FMUL, OP_DMUL, OP_IDIV, OP_LDIV, OP_FDIV, OP_DDIV,
        OP_IREM, OP_LREM, OP_FREM, OP_DREM, OP_INEG, OP_LNEG, OP_FNEG, OP_DNEG, OP_ISHL, OP_LSHL, OP_ISHR, OP_LSHR, OP_IUSHR, OP_LUSHR,
        OP_IAND, OP_LAND, OP_IOR, OP_LOR, OP_IXOR, OP_LXOR};
    static const uint8_t convert[] = {OP_I2L, OP_I2F, OP_I2D, OP_L2I, OP_L2F, OP_L2D, OP_F2I, OP_F2L, OP_F2D, OP_D2I, OP_D2L, OP_D2F, OP_I2B, OP_I2C, OP_I2S,
        OP_LCMP, OP_FCMPL, OP_FCMPG, OP_DCMPL, OP_DCMPG};
    static const uint8_t load_ops[] = {OP_ILOAD, OP_LLOAD, OP_ILOAD, OP_LLOAD, OP_ALOAD}, store_ops[] = {OP_ISTORE, OP_LSTORE, OP_ISTORE, OP_LSTORE, OP_ASTORE};
    _Static_assert(sizeof simple == 0x84 - 0x2e, "one entry for each");
    uint32_t op = b1(s, pc), v = b1(s, pc + 1), w = b2(s, pc + 1), target = pc + (uint32_t)(int16_t)w, caller;
    p->n = 0;
    if (config.count) { put(p, OP_COUNT, op); if (op == 0xc4) put(p, OP_COUNT, v); }
    if (op >= 0x2e && op <= 0x83 && simple[op - 0x2e]) { put(p, simple[op - 0x2e], 0); return; }
    if (op >= 0x85 && op <= 0x98) { put(p, convert[op - 0x85], 0); return; }
    if (op >= 0x99 && op <= 0xa6) { jump(p, OP_IFEQ + (op - 0x99), x, target); return; }
    if (op >= 0x1a && op <= 0x2d) { local(p, load_ops[(op - 0x1a) / 4], (op - 0x1a) % 4); return; }
    if (op >= 0x3b && op <= 0x4e) { local(p, store_ops[(op - 0x3b) / 4], (op - 0x3b) % 4); return; }
    if (op >= 0x02 && op <= 0x08) { put(p, OP_ICONST8, (uint8_t)(op - 3)); return; }
    switch (op) {
    case 0x01: put(p, OP_ACONST_NULL, 0); return;
    case 0x09: case 0x0a: put(p, OP_LCONST8, op - 0x09); return;
    case 0x0b: put(p, OP_ICONST8, 0); return;
    case 0x0c: constant(p, 0x3f800000); return;
    case 0x0d: constant(p, 0x40000000); return;
    case 0x0e: put(p, OP_LCONST8, 0); return;
    case 0x0f: put(p, OP_LCONST64, 0); put32(p, 0); put32(p, 0x3ff00000); return;
    case 0x10: constant(p, (int8_t)v); return;
    case 0x11: constant(p, (int16_t)w); return;
    case 0x12: case 0x13: {
        uint32_t cp = op == 0x12 ? v : w;
        switch (cp_tag(s->c, cp)) {
        case CP_INT: case CP_FLOAT: constant(p, (int32_t)cp_value(s->c, cp)); return;
        case CP_STRING: linked(p, OP_LDC_STRING, 0, cp); return;
        case CP_CLASS: linked(p, OP_LDC_CLASS, 0, cp); return;
        default: linked(p, OP_LDC_OTHER, 0, cp); return;
        }
    }
    case 0x14: put(p, OP_LCONST64, 0); put32(p, cp_value(s->c, w)); put32(p, cp_value(s->c, w + 1)); return;
    case 0x15: case 0x16: case 0x17: case 0x18: case 0x19: local(p, load_ops[op - 0x15], v); return;
    case 0x36: case 0x37: case 0x38: case 0x39: case 0x3a: local(p, store_ops[op - 0x36], v); return;
    case 0x84: put(p, OP_IINC, v); put16(p, (uint16_t)(int8_t)b1(s, pc + 2)); return;
    case 0xa7: jump(p, OP_GOTO, x, target); return;
    case 0xc8: jump(p, OP_GOTO, x, pc + b4(s, pc + 1)); return;
    case 0xa8: case 0xc9: {
        if (op == 0xc9) target = pc + b4(s, pc + 1);
        put(p, OP_ICONST8, 0);              // where the return address would be
        jump(p, OP_GOTO, context_for(s, x, target, pc + original_length(s, pc), &caller), target);
        return;
    }
    case 0xa9: jump(p, OP_GOTO, contexts[x].caller, contexts[x].back); return;
    case 0xaa: case 0xab: put(p, op == 0xaa ? OP_TABLESWITCH : OP_LOOKUPSWITCH, 0); put32(p, measuring ? 0 : make_switch(s, x, pc)); return;
    case 0xac: case 0xae: put(p, OP_IRETURN, 0); return;
    case 0xad: case 0xaf: put(p, OP_LRETURN, 0); return;
    case 0xb0: put(p, OP_ARETURN, 0); return;
    case 0xb1: put(p, s->c == known[K_OBJECT] && METHOD_GET(s->m, FLAGS) & MF_INIT ? OP_RETURN_OBJECT : OP_RETURN, 0); return;
    case 0xb2: linked(p, OP_GETSTATIC, field_letter(s, w), w); return;
    case 0xb3: linked(p, OP_PUTSTATIC, field_letter(s, w), w); return;
    case 0xb4: case 0xb5: put(p, op == 0xb4 ? OP_GETFIELD : OP_PUTFIELD, field_letter(s, w)); put16(p, w); put16(p, 0); return;
    case 0xb6: case 0xb8: {
        uint32_t how = handle_call(s->c, w), words = argument_words(member_type(s, w)) + (op == 0xb6);
        if (how == HC_NONE || (how >= HC_DIRECT) != (op == 0xb8)) linked(p, op == 0xb6 ? OP_INVOKEVIRTUAL : OP_INVOKESTATIC, words, w);
        else if (how == HC_INVOKE) { linked(p, OP_LINK_INVOKE, words, w); s->grows = true; }
        else bound(p, how == HC_BASIC ? OP_CALL_BASIC : OP_LINK_TO, words, w, how);
        return;
    }
    case 0xb7: case 0xb9: linked(p, op == 0xb7 ? OP_INVOKESPECIAL : OP_INVOKEINTERFACE, argument_words(member_type(s, w)) + 1, w); return;
    case 0xba:
        if (lambda_known(s->c, w)) { linked(p, OP_INVOKEDYNAMIC, argument_words(member_type(s, w)), w); return; }
        linked(p, OP_LINK_DYNAMIC, argument_words(member_type(s, w)), w);
        s->grows = true;
        return;
    case 0xbb: linked(p, OP_NEW, 0, w); return;
    case 0xbc: put(p, OP_NEWARRAY, v); return;
    case 0xbd: linked(p, OP_ANEWARRAY, 0, w); return;
    case 0xbe: put(p, OP_ARRAYLENGTH, 0); return;
    case 0xbf: put(p, OP_ATHROW, 0); return;
    case 0xc0: linked(p, OP_CHECKCAST, 0, w); return;
    case 0xc1: linked(p, OP_INSTANCEOF, 0, w); return;
    case 0xc2: put(p, OP_MONITORENTER, 0); return;
    case 0xc3: put(p, OP_MONITOREXIT, 0); return;
    case 0xc5: linked(p, OP_MULTIANEWARRAY, b1(s, pc + 3), w); return;
    case 0xc6: jump(p, OP_IFNULL, x, target); return;
    case 0xc7: jump(p, OP_IFNONNULL, x, target); return;
    case 0xc4:
        w = b2(s, pc + 2);
        if (v >= 0x15 && v <= 0x19) local(p, load_ops[v - 0x15], w);
        else if (v >= 0x36 && v <= 0x3a) local(p, store_ops[v - 0x36], w);
        else if (v == 0x84) {
            if (w < 256) { put(p, OP_IINC, w); put16(p, b2(s, pc + 4)); }
            else { put(p, OP_IINC_W, 0); put16(p, w); put16(p, b2(s, pc + 4)); }
        } else if (v == 0xa9) jump(p, OP_GOTO, contexts[x].caller, contexts[x].back);
        return;
    default: put(p, OP_NOP, 0); return;
    }
}

enum { PAGE_UNITS = PAGE / 2 };
static uint32_t next_place(uint32_t at, uint32_t units) {       // the last unit of every page is kept for PAGE_END
    uint32_t room = PAGE_UNITS - at % PAGE_UNITS;
    return units + 1 > room ? at + room : at;
}

void rewrite_method(Ref m) {
    if (METHOD_GET(m, FLAGS) & MF_REWRITTEN) return;
    Source s = {m, METHOD_GET(m, CLASS), METHOD_GET(m, CODE), METHOD_GET(m, CODE_LEN)};
    context_count = 0;
    new_context(&s, 0, 0, 0);
    bool subroutines = false;
    for (uint32_t pc = 0; pc < s.length; pc += original_length(&s, pc)) { uint32_t op = b1(&s, pc); subroutines |= op == 0xa8 || op == 0xc9; }
    if (subroutines) mark_reached(&s);
    else for (uint32_t pc = 0; pc < s.length; pc += original_length(&s, pc)) set(&s, 0, pc);

    // Places
    Piece p;
    uint32_t at = 0;
    for (uint32_t x = 0; x < context_count; ++x) for (uint32_t pc = 0; pc < s.length; ++pc) {
        if (!get(x, pc)) continue;
        translate(&s, x, pc, &p, true);
        at = next_place(at, p.n);
        mem_w32(contexts[x].map + 4 * pc, at + 1);
        at += p.n;
    }
    uint32_t length = at + 1;
    Ref code = class_alloc_page(2 * length);

    // Instructions
    at = 0;
    for (uint32_t x = 0; x < context_count; ++x) for (uint32_t pc = 0; pc < s.length; ++pc) {
        if (!get(x, pc)) continue;
        translate(&s, x, pc, &p, false);
        uint32_t to = next_place(at, p.n);
        if (to != at) mem_w16(code + 2 * at, OP_PAGE_END);
        mem_write(code + 2 * to, p.u, 2 * p.n);
        at = to + p.n;
    }
    mem_w16(code + 2 * at, OP_NOP);

    // Exception ranges, in the order of the table within each copy
    uint32_t count = METHOD_GET(m, EXC_COUNT), total = 0;
    Source old = {0, 0, METHOD_GET(m, EXC), 8 * count};
    Ref table = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) table = class_alloc(16 * total);
        total = 0;
        for (uint32_t x = 0; x < context_count; ++x) for (uint32_t i = 0; i < count; ++i) {
            uint32_t from = b2(&old, 8 * i), to = b2(&old, 8 * i + 2), first = 0, last = 0;
            for (uint32_t pc = from; pc < to && pc < s.length; ++pc) { uint32_t g = get(x, pc); if (g) { if (!first) first = g; last = g; } }
            if (!first) continue;
            if (pass) { Ref e = table + 16 * total; mem_w32(e, first - 1); mem_w32(e + 4, config.count ? last + 2 : last);     // COUNT comes before the instruction
                mem_w32(e + 8, get(x, b2(&old, 8 * i + 4)) - 1); mem_w32(e + 12, b2(&old, 8 * i + 6)); }
            ++total;
        }
    }
    native_free(METHOD_GET(m, EXC));
    METHOD_SET(m, EXC, table);
    METHOD_SET(m, EXC_COUNT, total);

    // Lines
    count = METHOD_GET(m, LINE_COUNT);
    if (count) {
        old = (Source){0, 0, METHOD_GET(m, LINES), 4 * count};
        Ref line_at = native_alloc(2 * s.length);
        mem_clear(line_at, 2 * s.length);
        for (uint32_t i = 0; i < count; ++i) if (b2(&old, 4 * i) < s.length) mem_w16(line_at + 2 * b2(&old, 4 * i), (uint16_t)b2(&old, 4 * i + 2));
        table = 0;
        for (int pass = 0; pass < 2; ++pass) {
            if (pass) table = class_alloc(4 * total);
            total = 0;
            for (uint32_t x = 0; x < context_count; ++x) {
                uint32_t line = 0, said = 0;
                for (uint32_t pc = 0; pc < s.length; ++pc) {
                    uint32_t l = mem_r16(line_at + 2 * pc), g;
                    if (l) line = l;
                    if (line == said || !(g = get(x, pc))) continue;
                    said = line;
                    if (pass) mem_w32(table + 4 * total, (g - 1 < 0xffff ? g - 1 : 0xffff) | line << 16);
                    ++total;
                }
            }
        }
        native_free(line_at);
        native_free(METHOD_GET(m, LINES));
        METHOD_SET(m, LINES, table);
        METHOD_SET(m, LINE_COUNT, total);
    }
    for (uint32_t x = 0; x < context_count; ++x) native_free(contexts[x].map);
    native_free(s.code);
    METHOD_SET(m, CODE, code);
    METHOD_SET(m, CODE_LEN, length);
    if (s.grows) METHOD_SET(m, STACK, METHOD_GET(m, STACK) + 1);
    METHOD_SET(m, FLAGS, METHOD_GET(m, FLAGS) | MF_REWRITTEN);
}
