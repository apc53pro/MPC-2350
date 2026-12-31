// Finds the local variables and stack words that hold references at one place in a method, by following
// all paths through its code with one bit per word. A word that holds a reference on one path and a number
// on another cannot be used by the method any more, so it counts as a number.
#include "ops.h"

#define OP(name, units, take, put) {take, put},
static const struct { const char *take, *put; } effects[OP_COUNT_ALL] = {
#include "ops.inc"
};
#undef OP

typedef struct { uint32_t depth, bits[FRAME_BITS]; } State;         // depth: locals and stack words in use
static Ref method, code, exceptions, state_of, states;             // state_of: for each unit, 1 + the number of the state kept there
static uint32_t length, locals, state_bytes, state_count, exception_count;

static inline uint32_t unit(uint32_t pc) { return mem_r16(code + 2 * pc); }
static inline uint32_t unit2(uint32_t pc) { return unit(pc) | unit(pc + 1) << 16; }
static inline bool bit(const State *s, uint32_t i) { return s->bits[i / 32] >> i % 32 & 1; }
static inline void set_bit(State *s, uint32_t i, bool v) { if (v) s->bits[i / 32] |= 1u << i % 32; else s->bits[i / 32] &= ~(1u << i % 32); }
static inline void push(State *s, bool v) { set_bit(s, s->depth++, v); }
static inline bool pop(State *s) { return bit(s, --s->depth); }
static void push_type(State *s, uint8_t letter) {
    if (type_is_ref(letter)) push(s, true);
    else for (uint32_t n = type_words(letter); n--;) push(s, false);
}

static void leader(uint32_t pc) { if (!mem_r32(state_of + 4 * pc)) mem_w32(state_of + 4 * pc, ++state_count); }

// A kept state: changed flag, depth (0: not reached yet), bits.
static bool merge(uint32_t pc, const State *s) {
    Ref at = states + (mem_r32(state_of + 4 * pc) - 1) * state_bytes;
    uint32_t words = state_bytes / 4 - 2, old[FRAME_BITS + 2];
    mem_read(at, old, state_bytes);
    if (!old[1]) {
        old[0] = 1; old[1] = s->depth + 1;
        memcpy(old + 2, s->bits, 4 * words);
        for (uint32_t i = s->depth; i < 32 * words; ++i) old[2 + i / 32] &= ~(1u << i % 32);
    } else {
        bool changed = false;
        for (uint32_t i = 0; i < words; ++i) { uint32_t v = old[2 + i] & s->bits[i]; changed |= v != old[2 + i]; old[2 + i] = v; }
        if (!changed) return false;
        old[0] = 1;
    }
    mem_write(at, old, state_bytes);
    return true;
}

static Ref member_desc(Ref cls, uint32_t cp) { return cp_value(cls, cp_value(cls, cp_value(cls, cp) & 0xffff) & 0xffff); }

// Each kind of effect that depends on the operand or moves words around. Returns true if a local variable changed.
static bool special(State *s, uint32_t op, uint32_t x, uint32_t pc, Ref cls) {
    bool a, b, c, d;
    switch (op) {
    case OP_ALOAD: push(s, bit(s, x)); return false;
    case OP_ALOAD_W: push(s, bit(s, unit(pc + 1))); return false;
    case OP_ISTORE_W: case OP_ASTORE_W: x = unit(pc + 1); // fall through
    case OP_ISTORE: case OP_ASTORE: a = pop(s); set_bit(s, x, a); return true;
    case OP_LSTORE_W: x = unit(pc + 1); // fall through
    case OP_LSTORE: s->depth -= 2; set_bit(s, x, false); set_bit(s, x + 1, false); return true;
    case OP_POP: --s->depth; return false;
    case OP_POP2: s->depth -= 2; return false;
    case OP_DUP: a = pop(s); push(s, a); push(s, a); return false;
    case OP_DUP_X1: a = pop(s); b = pop(s); push(s, a); push(s, b); push(s, a); return false;
    case OP_DUP_X2: a = pop(s); b = pop(s); c = pop(s); push(s, a); push(s, c); push(s, b); push(s, a); return false;
    case OP_DUP2: a = pop(s); b = pop(s); push(s, b); push(s, a); push(s, b); push(s, a); return false;
    case OP_DUP2_X1: a = pop(s); b = pop(s); c = pop(s); push(s, b); push(s, a); push(s, c); push(s, b); push(s, a); return false;
    case OP_DUP2_X2: a = pop(s); b = pop(s); c = pop(s); d = pop(s); push(s, b); push(s, a); push(s, d); push(s, c); push(s, b); push(s, a); return false;
    case OP_SWAP: a = pop(s); b = pop(s); push(s, a); push(s, b); return false;
    case OP_GETSTATIC ... OP_GETSTATIC_S: push_type(s, (uint8_t)x); return false;
    case OP_PUTSTATIC ... OP_PUTSTATIC_A: s->depth -= type_words((uint8_t)x); return false;
    case OP_GETFIELD ... OP_GETFIELD_S: --s->depth; push_type(s, (uint8_t)x); return false;
    case OP_PUTFIELD ... OP_PUTFIELD_A: s->depth -= 1 + type_words((uint8_t)x); return false;
    case OP_INVOKEVIRTUAL ... OP_CALL_INTERFACE: s->depth -= x; push_type(s, method_return(member_desc(cls, unit(pc + 1)))); return false;
    case OP_MULTIANEWARRAY: s->depth -= x; push(s, true); return false;
    default: vm_fatal("refmap: instruction %u", op);
    }
}

static void each_target(uint32_t op, uint32_t pc, void (*f)(uint32_t, void *), void *arg) {
    if (op >= OP_IFEQ && op <= OP_GOTO) f(unit2(pc + 1), arg);
    else if (op == OP_TABLESWITCH || op == OP_LOOKUPSWITCH) {
        Ref t = unit2(pc + 1);
        f(mem_r32(t), arg);
        if (op == OP_TABLESWITCH) { uint32_t n = mem_r32(t + 8) - mem_r32(t + 4) + 1; for (uint32_t i = 0; i < n; ++i) f(mem_r32(t + 12 + 4 * i), arg); }
        else for (uint32_t i = 0, n = mem_r32(t + 4); i < n; ++i) f(mem_r32(t + 12 + 8 * i), arg);
    }
}
static void target_leader(uint32_t pc, void *arg) { (void)arg; leader(pc); }
typedef struct { State *s; uint32_t from; bool back; } Flow;
static void target_merge(uint32_t pc, void *arg) { Flow *f = arg; if (merge(pc, f->s) && pc <= f->from) f->back = true; }
static bool ends(uint32_t op) { return op == OP_GOTO || op == OP_TABLESWITCH || op == OP_LOOKUPSWITCH || (op >= OP_IRETURN && op <= OP_RETURN_OBJECT) || op == OP_ATHROW; }
static uint32_t follow(uint32_t pc, uint32_t op) { return op == OP_PAGE_END ? (pc / (PAGE / 2) + 1) * (PAGE / 2) : pc + op_units[op]; }

static void arguments(State *s) {
    memset(s, 0, sizeof *s);
    if (!(METHOD_GET(method, ACCESS) & ACC_STATIC)) push(s, true);
    for (Ref p = sym_bytes(METHOD_GET(method, DESC)) + 1; mem_r8(p) != ')'; ++p) {
        push_type(s, mem_r8(p));
        while (mem_r8(p) == '[') ++p;
        if (mem_r8(p) == 'L') while (mem_r8(p) != ';') ++p;
    }
}

static void to_handlers(const State *s, uint32_t pc, bool changed, uint32_t from, bool *back) {
    for (uint32_t i = 0; i < exception_count; ++i) {
        uint32_t e[3];
        mem_read(exceptions + 16 * i, e, 12);
        if (pc < e[0] || pc >= e[1] || !(changed || pc == e[0])) continue;
        State h = *s;
        h.depth = locals;
        push(&h, true);
        if (merge(e[2], &h) && e[2] <= from) *back = true;
    }
}

static void analyze(uint32_t want, State *found) {
    Ref cls = METHOD_GET(method, CLASS);
    code = METHOD_GET(method, CODE); length = METHOD_GET(method, CODE_LEN); locals = METHOD_GET(method, LOCALS);
    exceptions = METHOD_GET(method, EXC); exception_count = METHOD_GET(method, EXC_COUNT);
    uint32_t words = (locals + METHOD_GET(method, STACK)) / 32 + 1;
    state_bytes = 8 + 4 * words;
    state_count = 0;
    state_of = native_alloc(4 * length);
    mem_clear(state_of, 4 * length);
    leader(0);
    for (uint32_t pc = 0, op; pc < length; pc = follow(pc, op)) { op = unit(pc) & 255; each_target(op, pc, target_leader, NULL); }
    for (uint32_t i = 0; i < exception_count; ++i) leader(mem_r32(exceptions + 16 * i + 8));
    states = native_alloc(state_count * state_bytes);
    mem_clear(states, state_count * state_bytes);

    State s;
    arguments(&s);
    s.depth = locals;
    merge(0, &s);
    for (bool again = true; again;) {
        again = false;
        bool live = false, changed = true;
        for (uint32_t pc = 0, op; pc < length; pc = follow(pc, op)) {
            uint32_t w = unit(pc), k = mem_r32(state_of + 4 * pc);
            op = w & 255;
            if (k) {
                if (live) merge(pc, &s);
                Ref at = states + (k - 1) * state_bytes;
                live = mem_r32(at) != 0;
                if (live) {
                    mem_w32(at, 0);
                    s.depth = mem_r32(at + 4) - 1;
                    mem_read(at + 8, s.bits, 4 * words);
                    changed = true;
                }
            }
            if (!live) continue;
            if (exception_count) to_handlers(&s, pc, changed, pc, &again);
            changed = false;
            const char *take = effects[op].take, *put = effects[op].put;
            if (op != OP_PAGE_END && (*take == '?' || *put == '?')) {
                changed = special(&s, op, w >> 8, pc, cls);
            } else if (op != OP_PAGE_END) {
                s.depth -= (uint32_t)strlen(take);
                for (; *put; ++put) push(&s, *put == 'a');
            }
            Flow f = {&s, pc, false};
            each_target(op, pc, target_merge, &f);
            again |= f.back;
            if (ends(op)) live = false;
        }
    }
    // Follow the final states once more, up to the wanted place.
    bool live = false;
    for (uint32_t pc = 0, op; pc < length; pc = follow(pc, op)) {
        uint32_t w = unit(pc), k = mem_r32(state_of + 4 * pc);
        op = w & 255;
        if (k) {
            Ref at = states + (k - 1) * state_bytes;
            uint32_t depth = mem_r32(at + 4);
            live = depth != 0;
            if (live) { s.depth = depth - 1; mem_read(at + 8, s.bits, 4 * words); }
        }
        if (pc == want) { if (!live) vm_fatal("refmap: %s.%s cannot be at %u", sym_text(CLASS_GET(cls, NAME)), sym_text(METHOD_GET(method, NAME)), pc); break; }
        if (!live) continue;
        const char *take = effects[op].take, *put = effects[op].put;
        if (op != OP_PAGE_END && (*take == '?' || *put == '?')) special(&s, op, w >> 8, pc, cls);
        else if (op != OP_PAGE_END) { s.depth -= (uint32_t)strlen(take); for (; *put; ++put) push(&s, *put == 'a'); }
        if (ends(op)) live = false;
    }
    *found = s;
    native_free(states);
    native_free(state_of);
}

enum { KEPT = 128, KEPT_WORDS = 3 };
static struct { Ref method; uint32_t pc, bits[KEPT_WORDS]; } kept[KEPT];

void refmap_at(Ref m, uint32_t pc, uint32_t *bits) {
    uint32_t words = METHOD_GET(m, LOCALS) + METHOD_GET(m, STACK), slot = (m >> 2 ^ pc * 31) % KEPT;
    if (kept[slot].method == m && kept[slot].pc == pc) { memcpy(bits, kept[slot].bits, sizeof kept->bits); return; }
    State s;
    method = m;
    analyze(pc, &s);
    for (uint32_t i = s.depth; i < 32 * FRAME_BITS; ++i) set_bit(&s, i, false);
    memcpy(bits, s.bits, 4 * FRAME_BITS);
    if (words <= 32 * KEPT_WORDS) { kept[slot].method = m; kept[slot].pc = pc; memcpy(kept[slot].bits, s.bits, sizeof kept->bits); }
}
