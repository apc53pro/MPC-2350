// Baseline Thumb-2 compiler for the VM's rewritten instructions. No native
// stack frames survive a return to interp_run. In particular, a collection,
// exception, native call or thread switch sees exactly the interpreter's
// frame chain, and code can be recycled without walking suspended threads.
#include "jit.h"
#ifdef __arm__
#include "interp.h"
#include "ops.h"
#include "plat.h"
#include <stdio.h>
#include <string.h>

enum { UNITS = 3000, SLOTS = 1024, PROBES = 8, CHUNK = NARM_CODE_CHUNK / 2 };
enum { DEPTH = 1023, JOIN = 1024, ENTRY = 2048, START = 4096, LIVE = 8192, DONE = 16384 };
enum { NEVER = 65535, HEADER = 4 }; // entry count, locals, frame words, pending links
typedef struct { uint16_t state, offset; } Point;
// A 16-bit handle keeps the hot lookup table in SRAM. Zero is absent.
// SRAM uses word offsets + 1. PSRAM uses tagged 32-byte offsets over 1 MiB.
enum { FAST, EXTERNAL, TIERS, PSRAM_TAG = 0x8000, PSRAM_STEP = 16, PROMOTE = 8 };
_Static_assert(JIT_SRAM_BYTES / 4 < PSRAM_TAG, "SRAM handle must fit below tag");
_Static_assert(JIT_PSRAM_BYTES <= 2u * PSRAM_STEP * PSRAM_TAG, "PSRAM handle range");
typedef struct { Ref method; uint16_t heat, entry; } Hot;
VM_FAST Point jit_points[UNITS];
VM_FAST Hot jit_hot[SLOTS];
VM_FAST uint8_t jit_visits[SLOTS];
VM_FAST struct {
    uint32_t cached, allocated, runs[TIERS];
    const uint16_t *sram, *psram;
    Hot *pending;
} jit_paths;
// Calls inside generated code can nominate a promotion, but only the
// interpreter may change placements once every native return has unwound.
static inline void touch(Hot *p) {
    uint8_t *count = &jit_visits[p - jit_hot];
    if (*count < 255) ++*count;
    bool external = (p->entry & PSRAM_TAG) != 0;
    ++jit_paths.runs[external];
    if (external && *count >= PROMOTE && jit_paths.sram && !jit_paths.pending) jit_paths.pending = p;
}
// Resolved dispatch is a function of the opcode, operand and receiver
// class. Never cache a moving receiver or an unpinned host page.
enum { DISPATCH_SLOTS = 64 };
typedef struct {
    Ref cls, operand;
    uint32_t site;
    Hot *hot;
    uint16_t entry, locals, words, offset;
} Dispatch;
VM_FAST Dispatch jit_dispatch[DISPATCH_SLOTS];
VM_FAST uint32_t jit_buffer[CHUNK / 2];
// A compiled call can only push within one locked 4 KiB page. Every
// new frame uses at least FR_WORDS. The bottom word stays zero. A fresh
// enter always starts there, even after a throw, a yield or an eviction.
VM_FAST uintptr_t jit_returns[1 + PAGE / 4 / FR_WORDS];
static Hot *find(Ref method, bool heat);
static const uint16_t *block(const Hot *p) {
    if (p->entry & PSRAM_TAG) return jit_paths.psram + (p->entry - PSRAM_TAG) * PSRAM_STEP;
    return jit_paths.sram + (p->entry - 1u) * 2;
}
bool jit_enabled;
static uint32_t capacity[TIERS]; // halfwords
static struct {
    uint32_t methods, bytes, entries, refused, misses, links, yields, failures;
    uint32_t calls, returns, other, relinks, inlined;
    uint32_t evicted, promotions, promoted_bytes, demotions;
} stats;

static struct {
    Ref method, code, cls;
    uint32_t locals, stack, length, pc, count;
    bool changed, bad, writing, pending;
    uint32_t inlined;
    uint32_t pos, limit, start, sent;
    int16_t slot[16];
    uint32_t dirty, busy, victim;
} c;

static uint32_t unit(uint32_t pc) { return mem_r16(c.code + 2 * pc); }
static uint32_t u(uint32_t k) { return unit(c.pc + k); }
static uint32_t pair(uint32_t k) { return u(k) | u(k + 1) << 16; }
static uint32_t after(uint32_t pc, uint32_t op) {
    if (op == OP_PAGE_END) return (((c.code + 2 * pc) | (PAGE - 1)) + 1 - c.code) / 2;
    return pc + op_units[op];
}

// Track stack words, not Java types. refmap_at remains the sole authority
// for roots. Even unresolved invokes have their original descriptor.
#define OP(name, units, take, put) {sizeof(take)-1, sizeof(put)-1},
static const uint8_t effects[][2] = {
#include "ops.inc"
};
#undef OP
static bool invoke(uint32_t op) { return op >= OP_INVOKEVIRTUAL && op <= OP_CALL_INTERFACE; }
static bool returns(uint32_t op) { return op >= OP_IRETURN && op <= OP_RETURN_OBJECT; }
static bool unresolved(uint32_t op) {
    return op == OP_GETFIELD || op == OP_PUTFIELD || op == OP_GETSTATIC || op == OP_PUTSTATIC ||
           (op >= OP_INVOKEVIRTUAL && op <= OP_INVOKEDYNAMIC) || op == OP_LINK_DYNAMIC ||
           op == OP_LINK_INVOKE || op == OP_NEW || op == OP_ANEWARRAY || op == OP_CHECKCAST ||
           op == OP_INSTANCEOF || op == OP_LDC_CLASS || op == OP_LDC_STRING;
}
static bool effect(uint32_t op, uint32_t x, uint32_t depth, uint32_t *result) {
    uint32_t take = effects[op][0], put = effects[op][1];
    switch (op) {
    case OP_PAGE_END: take = put = 0; break;
    case OP_ISTORE: case OP_ISTORE_W: case OP_ASTORE: case OP_ASTORE_W: case OP_POP: take = 1; put = 0; break;
    case OP_LSTORE: case OP_LSTORE_W: case OP_POP2: take = 2; put = 0; break;
    case OP_DUP ... OP_DUP_X2: take = 1 + op - OP_DUP; put = take + 1; break;
    case OP_DUP2 ... OP_DUP2_X2: take = 2 + op - OP_DUP2; put = take + 2; break;
    case OP_SWAP: take = put = 2; break;
    case OP_GETSTATIC ... OP_GETSTATIC_S: put = type_words((uint8_t)x); break;
    case OP_PUTSTATIC ... OP_PUTSTATIC_A: take = type_words((uint8_t)x); break;
    case OP_GETFIELD ... OP_GETFIELD_S: put = type_words((uint8_t)x); break;
    case OP_PUTFIELD ... OP_PUTFIELD_A: take = 1 + type_words((uint8_t)x); break;
    case OP_INVOKEVIRTUAL ... OP_CALL_INTERFACE: {
        Ref nt = cp_value(c.cls, u(1)) & 0xffff;
        Ref desc = cp_value(c.cls, cp_value(c.cls, nt) & 0xffff);
        take = x; put = type_words(method_return(desc)); break;
    }
    case OP_MULTIANEWARRAY: take = x; break;
    default: break;
    }
    if (take > depth || depth - take + put > c.stack) return false;
    *result = depth - take + put;
    return true;
}
static void reach(uint32_t to, uint32_t depth, uint32_t flags) {
    if (to >= c.length || !(jit_points[to].state & START)) { c.bad = true; return; }
    Point *p = &jit_points[to];
    if (!(p->state & LIVE)) c.changed = true;
    else if ((p->state & DEPTH) != depth) { c.bad = true; return; }
    p->state |= (uint16_t)(LIVE | flags | depth);
}
static bool plan(Ref m) {
    c.length = METHOD_GET(m, CODE_LEN);
    if (!c.length || c.length > UNITS || !(METHOD_GET(m, FLAGS) & MF_REWRITTEN) ||
        (METHOD_GET(m, ACCESS) & (ACC_NATIVE | ACC_SYNCHRONIZED | ACC_ABSTRACT)) || METHOD_GET(m, NATIVE))
        return false;
    c.method = m; c.cls = METHOD_GET(m, CLASS); c.code = METHOD_GET(m, CODE);
    c.locals = METHOD_GET(m, LOCALS); c.stack = METHOD_GET(m, STACK);
    if (c.locals + c.stack + FR_WORDS > FRAME_WORDS) return false;
    memset(jit_points, 0, c.length * sizeof(Point));
    c.bad = c.pending = c.changed = false;
    for (uint32_t pc = 0; pc < c.length;) {
        uint32_t op = unit(pc) & 255;
        if (op >= OP_COUNT_ALL || pc + op_units[op] > c.length) return false;
        jit_points[pc].state = START;
        pc = after(pc, op);
    }
    // Only normal control flow is compiled. Handlers resume in interp_run.
    reach(0, 0, ENTRY | JOIN);
    while (c.changed && !c.bad) {
        c.changed = false;
        for (c.pc = 0; c.pc < c.length; ++c.pc) {
            Point *p = &jit_points[c.pc];
            if (!(p->state & LIVE) || p->state & DONE) continue;
            p->state |= DONE;
            uint32_t w = u(0), op = w & 255, d;
            if (unresolved(op)) c.pending = true;
            if (!effect(op, w >> 8, p->state & DEPTH, &d)) return false;
            if (op >= OP_IFEQ && op <= OP_GOTO) {
                uint32_t to = pair(1);
                reach(to, d, JOIN | (to <= c.pc ? ENTRY : 0));
                if (op == OP_GOTO) continue;
            }
            if (op == OP_TABLESWITCH || op == OP_LOOKUPSWITCH) {
                Ref t = pair(1);
                uint32_t n = op == OP_TABLESWITCH ? mem_r32(t + 8) - mem_r32(t + 4) + 1 : mem_r32(t + 4);
                if (n > UNITS) return false;
                reach(mem_r32(t), d, JOIN | ENTRY);
                for (uint32_t i = 0; i < n; ++i)
                    reach(mem_r32(t + 12 + i * (op == OP_TABLESWITCH ? 4 : 8)), d, JOIN | ENTRY);
                continue;
            }
            if (!returns(op) && op != OP_ATHROW)
                reach(after(c.pc, op), d, invoke(op) ? JOIN | ENTRY : 0);
        }
    }
    c.count = 0;
    for (uint32_t pc = 0; pc < c.length; ++pc) if (jit_points[pc].state & ENTRY) ++c.count;
    return !c.bad;
}

// Code positions are halfwords. The first pass measures and resolves all
// forward branches. Only the second pass publishes, in bounded chunks.
// No entry is visible until the entire second pass has succeeded.
static bool publish(const uint16_t *to, uint32_t bytes) {
    if (board_code_write(to, jit_buffer, bytes)) return true;
    jit_enabled = false;
    ++stats.failures;
    return false;
}
static void send_chunk(void) {
    if (c.bad || !c.writing || c.sent == c.pos) return;
    const uint16_t *base = jit_paths.psram ? jit_paths.psram : jit_paths.sram;
    if (!publish(base + c.start + c.sent, 2 * (c.pos - c.sent))) c.bad = true;
    c.sent = c.pos;
}
static void h(uint32_t v) {
    if (c.pos >= c.limit) { c.bad = true; return; }
    if (c.writing && !c.bad) {
        uint32_t i = c.pos - c.sent;
        if (i & 1) jit_buffer[i / 2] |= v << 16;
        else jit_buffer[i / 2] = v & 65535;
    }
    ++c.pos;
    if (c.writing && c.pos - c.sent == CHUNK) send_chunk();
}
static void w(uint32_t a, uint32_t b) { h(a); h(b); }

// r4 is the first local, r5 the remaining time slice, r6/r7 the TLBs.
// r8 tracks the frame's VM address, r11 the private return stack.
// r9 is the GOT and r10 the firmware context. The wrapper keeps the
// incoming link register on an 8-byte aligned C stack.
enum { LP = 4, TURN = 5, READ = 6, WRITE = 7, FRAME = 8, IP = 12, LR = 14 };
enum { EQ, NE, HS, LO, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };
_Static_assert(FR_WORDS - FR_PC == 6 && FR_SP == FR_PC + 1 && sizeof(TlbEntry) == 8 &&
               TLB_SIZE == 256 && PAGE_BITS == 12, "Thumb frame and TLB layout");

__attribute__((naked, noipa)) static uint64_t enter(uint32_t *lp, int32_t turn, const TlbEntry *rd,
                                      const TlbEntry *wr, uintptr_t code, Ref frame, uintptr_t *links) {
    (void)lp; (void)turn; (void)rd; (void)wr; (void)code; (void)frame; (void)links;
    __asm__("push {r4-r11,lr}\n sub sp, #4\n mov r4,r0\n mov r5,r1\n mov r6,r2\n mov r7,r3\n"
            "ldr r12,[sp,#40]\n ldr r8,[sp,#44]\n ldr r11,[sp,#48]\n bx r12");
}
static void mov(uint32_t d, uint32_t r) {
    if (d != r) h(0x4600 | (d & 8) << 4 | r << 3 | (d & 7));
}
static void half(uint32_t d, uint32_t a, bool upper) {
    w((upper ? 0xf2c0 : 0xf240) | (a >> 11 & 1) << 10 | (a >> 12 & 15),
      (a >> 8 & 7) << 12 | d << 8 | (a & 255));
}
static void imm(uint32_t d, uint32_t v) {
    if (d < 8 && v < 256) { h(0x2000 | d << 8 | v); return; }
    half(d, v, false);
    if (v >> 16) half(d, v >> 16, true);
}
static void helper(uintptr_t fn) {
    half(IP, fn, false); half(IP, fn >> 16, true); h(0x47e0); // blx ip
}
static void addi(uint32_t d, uint32_t r, int32_t v) {
    uint32_t a = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    if (a > 4095) { c.bad = true; return; }
    w((v < 0 ? 0xf2a0 : 0xf200) | (a >> 11 & 1) << 10 | r, (a >> 8 & 7) << 12 | d << 8 | (a & 255));
}
static void dp(uint32_t op, bool flags, uint32_t d, uint32_t a, uint32_t b, uint32_t shift) {
    w(0xea00 | op << 5 | (uint32_t)flags << 4 | a, d << 8 | shift << 6 | b);
}
static void frame_word(bool write, uint32_t r, uint32_t slot) {
    if (slot >= c.locals + c.stack) { c.bad = true; return; }
    if (slot < 32 && r < 8) h((write ? 0x6000 : 0x6800) | slot << 6 | LP << 3 | r);
    else w((write ? 0xf8c0 : 0xf8d0) | LP, r << 12 | slot * 4);
}
static void jump(uint32_t to, uint32_t cond) {
    int32_t d = (int32_t)to - (int32_t)c.pos - 2;
    // All branches stay inside one method with 16-bit halfword offsets.
    if (cond == AL) {
        uint32_t s = d >> 23 & 1, i = d >> 22 & 1, j = d >> 21 & 1;
        w(0xf000 | s << 10 | (d >> 11 & 1023), 0x9000 | (!(i ^ s)) << 13 | (!(j ^ s)) << 11 | (d & 2047));
    } else {
        w(0xf000 | (d >> 19 & 1) << 10 | cond << 6 | (d >> 11 & 63),
          0x8000 | (d >> 17 & 1) << 13 | (d >> 18 & 1) << 11 | (d & 2047));
    }
}
static void skip(uint32_t cond, uint32_t halfwords) { h(0xd000 | cond << 8 | (halfwords - 1)); }
static void save(uint32_t pc, uint32_t depth) {
    half(0, pc, false); half(1, depth, false);
    w(0xe944, 0x0106); // strd r0,r1,[r4,#-24]
}
enum { LEAVE = 11 };
static void leave(uint32_t pc, uint32_t depth) {
    save(pc, depth);
    mov(0, TURN); mov(1, FRAME); h(0xb001); w(0xe8bd, 0x8ff0);
}
static void fail_if(uint32_t cond, uint32_t depth) {
    skip(cond ^ 1, LEAVE);
    leave(c.pc, depth);
}

// A register names one frame word. Only values inside a straight-line
// block can be dirty. Temporaries IP and LR are never cached.
static const uint8_t regs[] = {0, 1, 2, 3};
static void forget(void) {
    memset(c.slot, -1, sizeof c.slot);
    c.dirty = c.busy = c.victim = 0;
}
static void spill(uint32_t r) {
    if (c.dirty & (1u << r)) frame_word(true, r, (uint32_t)c.slot[r]);
    c.dirty &= ~(1u << r);
    c.slot[r] = -1;
}
static void flush(void) {
    for (unsigned i = 0; i < sizeof regs; ++i) spill(regs[i]);
    forget();
}
static void trim(uint32_t top) {
    for (unsigned i = 0; i < sizeof regs; ++i) {
        uint32_t r = regs[i];
        if (c.slot[r] >= (int32_t)top) { c.slot[r] = -1; c.dirty &= ~(1u << r); }
    }
}
static uint32_t reg(uint32_t slot, bool write) {
    uint32_t r = 0;
    for (unsigned i = 0; i < sizeof regs; ++i) {
        r = regs[i];
        if (c.slot[r] == (int32_t)slot) goto found;
    }
    for (unsigned i = 0; i < sizeof regs; ++i) if (c.slot[regs[i]] < 0) { r = regs[i]; goto assign; }
    for (unsigned i = 0; i < sizeof regs; ++i) {
        r = regs[c.victim++ % sizeof regs];
        if (!(c.busy & (1u << r))) { spill(r); goto assign; }
    }
    c.bad = true;
    return 0;
assign:
    c.slot[r] = (int16_t)slot;
    if (!write) frame_word(false, r, slot);
found:
    c.busy |= 1u << r;
    if (write) c.dirty |= 1u << r;
    return r;
}
static uint32_t read_slot(uint32_t slot) { return reg(slot, false); }
static uint32_t out(uint32_t slot) { return reg(slot, true); }

// Resolve the VM address in r0. Nothing but the frame and callee-saved
// *VM* addresses persists across mem_miss. Null is checked before lookup.
static void translate(bool write) {
    w(0xf3c0, 0x3107);                     // ubfx r1,r0,#12,#8
    dp(8, false, 1, write ? WRITE : READ, 1, 3);
    w(0xe9d1, 0x2300);                     // ldrd r2,r3,[r1]
    w(0xebb2, 0x3f10);                     // cmp r2,r0,lsr #12
    skip(NE, 4);
    w(0xf3c0, 0x000b);                     // ubfx r0,r0,#0,#12
    h(0x4418);                             // add r0,r3
    h(0xe005);                             // skip movs + movw/movt/blx
    imm(1, write);
    helper((uintptr_t)mem_miss);
}
static bool store_element(Ref array, uint32_t index, Ref value) {
    if (value) {
        Ref want = CLASS_GET(object_class(array), ELEM);
        if (want != known[K_OBJECT] && !is_instance(value, want)) return false;
    }
    heap_store(array, 12 + 4 * index, value);
    return true;
}

enum { WORD, BYTE, CHAR, SHORT, WIDE, REF };
static void access_value(uint32_t kind, bool write, uint32_t slot) {
    static const uint16_t get[] = {0x6801, 0, 0x8801, 0};
    static const uint16_t put[] = {0x6001, 0x7001, 0x8001};
    translate(write);
    if (write) {
        frame_word(false, 1, slot);
        if (kind == WIDE) { frame_word(false, 2, slot + 1); w(0xe9c0, 0x1200); }
        else h(put[kind]);
    } else {
        if (kind == WIDE) { w(0xe9d0, 0x1200); frame_word(true, 2, slot + 1); }
        else if (kind == BYTE || kind == SHORT) w(kind == BYTE ? 0xf990 : 0xf9b0, 0x1000);
        else h(get[kind]);
        frame_word(true, 1, slot);
    }
}
static void field(uint32_t op, uint32_t depth, uint32_t top) {
    bool instance = op >= OP_GETFIELD;
    bool write = instance ? op >= OP_PUTFIELD : op >= OP_PUTSTATIC;
    uint32_t k = op - (instance ? write ? OP_PUTFIELD_4 : OP_GETFIELD_4 : write ? OP_PUTSTATIC_4 : OP_GETSTATIC_4);
    static const uint8_t kinds[] = {WORD, WIDE, BYTE, CHAR, SHORT};
    uint32_t kind = k == 4 && write ? REF : kinds[k];
    uint32_t slot = top - (write ? 1 + (kind == WIDE) : 0);
    flush();
    if (instance) {
        frame_word(false, 0, slot - 1);
        h(0x2800); fail_if(EQ, depth);
        imm(1, u(2));
    } else {
        imm(0, pair(2));
        if (kind == REF) imm(1, 0);
    }
    if (kind == REF) {
        frame_word(false, 2, slot);
        helper((uintptr_t)heap_store);
    } else {
        if (instance) h(0x4408);             // add r0,r1
        access_value(kind, write, slot - (instance && !write));
    }
}
static void element(uint32_t op, uint32_t depth, uint32_t top) {
    static const uint8_t kinds[] = {WORD, WIDE, WORD, BYTE, CHAR, SHORT, WORD, WIDE, REF, BYTE, CHAR};
    uint32_t kind = kinds[op - OP_IALOAD];
    bool write = op >= OP_IASTORE;
    uint32_t base = top - 2 - (write ? 1 + (kind == WIDE) : 0);
    flush();
    frame_word(false, 0, base);
    h(0x2800); fail_if(EQ, depth);
    h(0x9000);                              // str r0,[sp] (wrapper padding)
    h(0x3008); translate(false);            // length
    h(0x6802); frame_word(false, 1, base + 1);
    h(0x4291); fail_if(HS, depth);           // unsigned index >= length
    h(0x9800);
    if (kind == REF) {
        frame_word(false, 2, base + 2);
        helper((uintptr_t)store_element);
        h(0x2800); fail_if(EQ, depth);
    } else {
        uint32_t scale = kind == WIDE ? 3 : kind == WORD ? 2 : kind == BYTE ? 0 : 1;
        dp(8, false, 0, 0, 1, scale);
        h(kind == WIDE ? 0x3010 : 0x300c);
        access_value(kind, write, write ? base + 2 : base);
    }
}

// Less common math runs in a leaf helper, keeping the compiled loop.
// These operations never allocate, throw or switch threads.
static void numeric(uint32_t op, uint32_t top, uint32_t depth) {
    flush();
    imm(0, op); addi(1, LP, (int32_t)(4 * top));
    helper((uintptr_t)jit_number);
    if (op == OP_IDIV || op == OP_IREM || op == OP_LDIV || op == OP_LREM) {
        h(0x2800); fail_if(EQ, depth);
    }
}
static void shuffle(uint32_t op, uint32_t top) {
    // Read all operands before overwriting any, including category-2 values.
    uint32_t n = op == OP_SWAP ? 1 : op >= OP_DUP2 ? 2 : 1;
    uint32_t under = op == OP_SWAP ? 1 : op - (n == 2 ? OP_DUP2 : OP_DUP);
    uint32_t first = top - n - under;
    flush();
    for (uint32_t i = 0; i < n + under; ++i) frame_word(false, i, first + i);
    for (uint32_t i = 0; i < n; ++i) frame_word(true, under + i, first + i);
    for (uint32_t i = 0; i < (op == OP_SWAP ? 1 : n + under); ++i) frame_word(true, i, first + n + i);
}
// Building an array class can allocate its mirror. A cold primitive array
// site reads the cached class until the interpreter has created it once.
static Ref try_new(Ref cls, uint32_t n, uint32_t type) {
    if (!cls) cls = CLASS_GET(primitive_class[type], ARRAY);
    Ref ref = heap_try_new(cls, n, (uint8_t)type);
    if (ref) ++jit_paths.allocated;
    return ref;
}
static void allocation(uint32_t op, uint32_t x, uint32_t depth, uint32_t top) {
    Ref cls;
    uint32_t type = 0;
    if (op == OP_NEWARRAY) {
        if (x < 4 || x > 11) { c.bad = true; return; }
        type = (uint8_t)"ZCFDBSIJ"[x - 4];
        cls = CLASS_GET(primitive_class[type], ARRAY);
    } else {
        cls = pair(2);
        if (op == OP_NEW_REFS) type = CLASS_GET(cls, TYPE);
    }
    // The helper cannot collect. Until it succeeds the saved operands
    // describe the original instruction, including the signed length.
    flush();
    imm(0, cls);
    if (type) frame_word(false, 1, top - 1);
    else imm(1, CLASS_GET(cls, SIZE));
    imm(2, type);
    helper((uintptr_t)try_new);
    h(0x2800); fail_if(EQ, depth);
    frame_word(true, 0, top - (type != 0));
}

// No Java call here may resolve a symbol, collect, throw, or enter the
// compiler. A miss leaves the operands intact for the ordinary call path.
// The loaded class and method records are stable for the life of the VM.
static VM_HOT uintptr_t dynamic_call(uint32_t *lp, Ref frame, Ref operand, uint32_t site) {
    uint32_t *fp = lp - FR_WORDS;
    uint32_t depth = fp[FR_SP], args = site & 255, op = site >> 8;
    uint32_t *child = lp + fp[FR_LOCALS] + depth;
    const uint32_t *values = child - args;
    Ref cls = 0;
    if (op != OP_CALL_STATIC) {
        if (!values[0]) return 0;
        if (op != OP_CALL_DIRECT) cls = object_class(values[0]);
    }
    uint32_t k = (cls >> 4 ^ operand ^ operand >> 6 ^ op) & (DISPATCH_SLOTS - 1);
    Dispatch *d = &jit_dispatch[k];
    Hot *p = d->hot;
    // A move changes the handle. Removing a method also invalidates its
    // dispatch entries before either its address or its slot can be reused.
    if (p && d->cls == cls && d->operand == operand && d->site == site &&
        p->entry == d->entry && !p->heat) {
        ++jit_paths.cached;
    } else {
        Ref m = operand;
        if (op == OP_CALL_VIRTUAL) m = mem_r32(CLASS_GET(cls, VTABLE) + 4 * operand);
        if (op == OP_CALL_INTERFACE) m = interface_cached(cls, operand);
        p = m ? find(m, false) : NULL;
        if (!p || !p->entry || p->heat) return 0;
        const uint16_t *base = block(p);
        if (args > base[1]) return 0;
        *d = (Dispatch){cls, operand, site, p, p->entry, base[1], base[2], base[HEADER + 2]};
    }
    if ((frame & (PAGE - 1)) + 4 * ((uint32_t)(child - fp) + d->words) > PAGE) return 0;
    touch(p);
    for (uint32_t i = 0; i < args; ++i) child[FR_WORDS + i] = values[i];
    fp[FR_SP] = depth - args;
    child[FR_PREV] = frame; child[FR_METHOD] = p->method; child[FR_PC] = child[FR_SP] = 0;
    child[FR_SYNC] = child[FR_STEP] = 0; child[FR_FLAGS] = FF_INVOKED; child[FR_LOCALS] = d->locals;
    return (uintptr_t)(block(p) + d->offset) | 1;
}
// A call may outlive the callee's first placement and even its hot slot.
// Only bake in the stable method identity and a checked lookup hint.
static VM_HOT uintptr_t direct_target(Hot *hint, Ref method) {
    Hot *p = hint->method == method ? hint : find(method, false);
    if (!p || !p->entry || p->heat) return 0;
    touch(p);
    const uint16_t *base = block(p);
    return (uintptr_t)(base + base[HEADER + 2]) | 1;
}
static void check_room(uint32_t required, uint32_t depth) {
    w(0xf3c8, 0x000b); imm(1, PAGE - required); h(0x4288); fail_if(HI, depth);
}

// Only an ordinary empty return or an exact argument projection. The
// rewriter appends a NOP. Exclude Object's special finalizer return, and
// preserve the interpreter's null, frame-space and scheduling checks.
static bool inline_leaf(Ref m, uint32_t op, uint32_t args, uint32_t results,
                        uint32_t depth, uint32_t top, uint32_t delta) {
    if (config.count || config.jit_exit || !(METHOD_GET(m, FLAGS) & MF_REWRITTEN) ||
        (METHOD_GET(m, ACCESS) & (ACC_NATIVE | ACC_ABSTRACT | ACC_SYNCHRONIZED)) ||
        METHOD_GET(m, NATIVE) || METHOD_GET(m, CODE_LEN) != (results ? 3u : 2u)) return false;
    Ref code = METHOD_GET(m, CODE);
    uint32_t first = mem_r16(code), offset = first >> 8;
    if (results) {
        uint32_t load = first & 255, ret = mem_r16(code + 2) & 255;
        if (offset + results > args ||
            !((load == OP_ILOAD && ret == OP_IRETURN && results == 1) ||
              (load == OP_ALOAD && ret == OP_ARETURN && results == 1) ||
              (load == OP_LLOAD && ret == OP_LRETURN && results == 2))) return false;
    } else if ((first & 255) != OP_RETURN) return false;
    uint32_t locals = METHOD_GET(m, LOCALS), stack = METHOD_GET(m, STACK);
    if (locals < args || stack < results || locals + stack + FR_WORDS > FRAME_WORDS) return false;
    uint32_t required = delta + 4 * (FR_WORDS + locals + stack);
    if (required > PAGE) return false;
    check_room(required, depth);
    if (op == OP_CALL_DIRECT) { frame_word(false, 0, top - args); h(0x2800); fail_if(EQ, depth); }
    if (offset) for (uint32_t i = 0; i < results; ++i) {
        frame_word(false, 0, top - args + offset + i);
        frame_word(true, 0, top - args + i);
    }
    h(0x3d01); // subs r5, #1
    ++c.inlined;
    return true;
}
static void call(uint32_t op, uint32_t args, uint32_t depth, uint32_t top) {
    uint32_t delta = 4 * (FR_WORDS + top), results;
    Ref m = pair(2);
    if (!effect(op, args, depth, &results) || (op != OP_CALL_STATIC && !args)) { c.bad = true; return; }
    results -= depth - args;
    flush();
    h(0x2d00); fail_if(LE, depth); // turn exhausted: interpreter will schedule
    bool direct = op == OP_CALL_STATIC || op == OP_CALL_DIRECT;
    if (direct && inline_leaf(m, op, args, results, depth, top, delta)) return;
    Hot *callee = direct ? find(m, false) : NULL;
    // Planning and emission can straddle an eviction. Frame shape is
    // immutable after rewriting and independent of the callee's location.
    if (callee && args <= 4 && (METHOD_GET(m, FLAGS) & MF_REWRITTEN)) {
        uint32_t locals = METHOD_GET(m, LOCALS);
        uint32_t required = delta + 4u * (FR_WORDS + locals + METHOD_GET(m, STACK));
        if (required > PAGE || args > locals) { leave(c.pc, depth); return; }
        check_room(required, depth);
        imm(0, (uintptr_t)callee); imm(1, m);
        helper((uintptr_t)direct_target);
        h(0x2800); fail_if(EQ, depth);
        mov(IP, 0); // no helper or scratch use of r12 until BX below
        for (uint32_t i = 0; i < args; ++i) frame_word(false, i, top - args + i);
        if (op == OP_CALL_DIRECT) { h(0x2800); fail_if(EQ, depth); }
        for (uint32_t i = 0; i < args; ++i) w(0xf8c4, i << 12 | (delta + 4 * i));
        save(c.pc, depth - args);
        imm(0, locals); imm(1, m); imm(2, 0); imm(3, FF_INVOKED);
        addi(LP, LP, (int32_t)delta);
        w(0xe944, 0x8108); w(0xe944, 0x2206); // prev/method, pc/sp
        w(0xe944, 0x2304); w(0xe944, 0x2002); // sync/flags, step/locals
    } else {
        save(c.pc, depth);
        mov(0, LP); mov(1, FRAME); imm(2, m); imm(3, op << 8 | args);
        helper((uintptr_t)dynamic_call);
        h(0x2800); fail_if(EQ, depth);
        mov(IP, 0); addi(LP, LP, (int32_t)delta);
    }
    addi(FRAME, FRAME, (int32_t)delta);
    // ADR.W rounds PC down to a word. The Thumb continuation starts six
    // halfwords after ADR, past the private push, SUBS and BX.
    addi(LR, 15, 9 + 2 * (int32_t)(c.pos & 1));
    w(0xf84b, 0xef04); h(0x3d01); h(0x4760);
    addi(LP, LP, -(int32_t)delta); addi(FRAME, FRAME, -(int32_t)delta);
    for (uint32_t i = 0; i < results; ++i) frame_word(true, i, top - args + i);
}
static void give_back(uint32_t op, uint32_t depth, uint32_t top) {
    uint32_t n = op == OP_RETURN ? 0 : op == OP_LRETURN ? 2 : 1;
    flush();
    w(0xf8db, 0xc000); w(0xf1bc, 0x0f00); fail_if(EQ, depth);
    for (uint32_t i = 0; i < n; ++i) frame_word(false, i, top - n + i);
    addi(11, 11, -4); h(0x4760);
}

static void count_op(uint32_t x) { ++op_counts[x]; }
static void simple(uint32_t op, uint32_t x, uint32_t depth, uint32_t top) {
    uint32_t a, b, d, e, l;
    c.busy = 0;
    switch (op) {
    case OP_NOP: case OP_PAGE_END: case OP_POP: case OP_POP2: case OP_L2I: break;
    case OP_COUNT: flush(); imm(0, x); helper((uintptr_t)count_op); break;
    case OP_ACONST_NULL: imm(out(top), 0); break;
    case OP_ICONST8: imm(out(top), (uint32_t)(int8_t)x); break;
    case OP_ICONST16: imm(out(top), (uint32_t)(int16_t)u(1)); break;
    case OP_ICONST32: imm(out(top), pair(1)); break;
    case OP_LDC_REF: imm(out(top), pair(2)); break;
    case OP_LCONST8: imm(out(top), (uint32_t)(int8_t)x); imm(out(top + 1), x & 128 ? UINT32_MAX : 0); break;
    case OP_LCONST64: imm(out(top), pair(1)); imm(out(top + 1), pair(3)); break;
    case OP_ILOAD ... OP_ASTORE_W: {
        if (op >= OP_ILOAD_W) { op -= OP_ILOAD_W - OP_ILOAD; x = u(1); }
        uint32_t words = 1 + (op == OP_LLOAD || op == OP_LSTORE);
        if (x + words > c.locals) { c.bad = true; return; }
        for (uint32_t i = 0; i < words; ++i) {
            a = read_slot((op >= OP_ISTORE ? top - words : x) + i);
            mov(out((op >= OP_ISTORE ? x : top) + i), a);
        }
        break;
    }
    case OP_IINC: case OP_IINC_W: {
        l = op == OP_IINC ? x : u(1);
        if (l >= c.locals) { c.bad = true; return; }
        int32_t v = (int16_t)u(op == OP_IINC ? 1 : 2);
        a = read_slot(l); d = out(l);
        if (v >= -4095 && v <= 4095) addi(d, a, v);
        else { imm(IP, (uint32_t)v); dp(8, false, d, a, IP, 0); }
        break;
    }
    case OP_DUP ... OP_SWAP: shuffle(op, top); break;
    case OP_IADD: case OP_ISUB: case OP_IMUL: case OP_IAND: case OP_IOR: case OP_IXOR:
        a = read_slot(top - 2); b = read_slot(top - 1); d = out(top - 2);
        if (op == OP_IMUL) w(0xfb00 | a, 0xf000 | d << 8 | b);
        else dp(op == OP_IADD ? 8 : op == OP_ISUB ? 13 : op == OP_IAND ? 0 : op == OP_IOR ? 2 : 4, false, d, a, b, 0);
        break;
    case OP_INEG: a = read_slot(top - 1); d = out(top - 1); w(0xf1c0 | a, d << 8); break;
    case OP_ISHL: case OP_ISHR: case OP_IUSHR:
        a = read_slot(top - 2); b = read_slot(top - 1); d = out(top - 2);
        w(0xf000 | b, 0x0c1f);
        w((op == OP_ISHL ? 0xfa00 : op == OP_ISHR ? 0xfa40 : 0xfa20) | a, 0xf00c | d << 8);
        break;
    case OP_I2B: case OP_I2C: case OP_I2S:
        a = read_slot(top - 1); d = out(top - 1);
        w(op == OP_I2B ? 0xfa4f : op == OP_I2C ? 0xfa1f : 0xfa0f, 0xf080 | d << 8 | a);
        break;
    case OP_I2L:
        a = read_slot(top - 1); d = out(top);
        w(0xea4f, 0x70e0 | d << 8 | a);    // asr #31
        break;
    case OP_LADD: case OP_LSUB: case OP_LAND: case OP_LOR: case OP_LXOR: case OP_LMUL: {
        a = read_slot(top - 4); b = read_slot(top - 3);
        uint32_t lo = read_slot(top - 2), hi = read_slot(top - 1);
        d = out(top - 4); e = out(top - 3);
        if (op == OP_LMUL) {
            w(0xfb00 | b, 0xfc00 | lo);                // mul ip,b,lo
            w(0xfb00 | a, 0xcc00 | hi);                // mla ip,a,hi,ip
            w(0xfba0 | a, d << 12 | e << 8 | lo);      // umull d,e,a,lo
            dp(8, false, e, e, IP, 0);
        } else {
            uint32_t k = op == OP_LADD ? 8 : op == OP_LSUB ? 13 : op == OP_LAND ? 0 : op == OP_LOR ? 2 : 4;
            dp(k, k >= 8, d, a, lo, 0);
            dp(k == 8 ? 10 : k == 13 ? 11 : k, false, e, b, hi, 0);
        }
        break;
    }
    case OP_FADD: case OP_FSUB: case OP_FMUL: case OP_FDIV:
        a = read_slot(top - 2); b = read_slot(top - 1); d = out(top - 2);
        w(0xee00, a << 12 | 0xa10); w(0xee00, b << 12 | 0xa90);
        w(op == OP_FMUL ? 0xee20 : op == OP_FDIV ? 0xee80 : 0xee30, op == OP_FSUB ? 0x0a60 : 0x0a20);
        w(0xee10, d << 12 | 0xa10);
        break;
    case OP_ARRAYLENGTH:
        flush(); frame_word(false, 0, top - 1); h(0x2800); fail_if(EQ, depth);
        h(0x3008); access_value(WORD, false, top - 1); break;
    case OP_IALOAD ... OP_CASTORE: element(op, depth, top); break;
    case OP_NEW_OBJECT: case OP_NEWARRAY: case OP_NEW_REFS:
        allocation(op, x, depth, top); break;
    case OP_CALL_STATIC: case OP_CALL_DIRECT: case OP_CALL_INTERFACE: case OP_CALL_VIRTUAL:
        call(op, x, depth, top); break;
    case OP_IRETURN ... OP_RETURN: give_back(op, depth, top); break;
    case OP_CAST_TO: case OP_IS_A:
        flush(); frame_word(false, 0, top - 1);
        if (op == OP_CAST_TO) { h(0x2800); skip(EQ, 4 + 5 + 2 + LEAVE); }
        half(1, pair(2), false); half(1, pair(2) >> 16, true); helper((uintptr_t)is_instance);
        if (op == OP_CAST_TO) { h(0x2800); fail_if(EQ, depth); }
        else frame_word(true, 0, top - 1);
        break;
    case OP_GETSTATIC_4 ... OP_GETSTATIC_S: case OP_PUTSTATIC_4 ... OP_PUTSTATIC_A:
    case OP_GETFIELD_4 ... OP_GETFIELD_S: case OP_PUTFIELD_4 ... OP_PUTFIELD_A:
        field(op, depth, top); break;
    default:
        if (op >= OP_IADD && op <= OP_DCMPG) numeric(op, top, depth);
        else { flush(); leave(c.pc, depth); }
    }
}

// Branch and switch edges share the scheduler check. An untaken test
// must leave r0 (the switch key) and the time slice untouched.
static void edge(uint32_t target, uint32_t cond, uint32_t depth_after) {
    if (target <= c.pc) {
        if (cond != AL) skip(cond ^ 1, 4 + LEAVE);
        h(0x3d01); skip(PL, LEAVE);
        leave(target, depth_after);
        cond = AL;
    }
    jump(jit_points[target].offset, cond);
}
static void switch_branch(uint32_t op, uint32_t top, uint32_t depth) {
    Ref t = pair(1);
    bool table = op == OP_TABLESWITCH;
    uint32_t low = mem_r32(t + 4), n = table ? mem_r32(t + 8) - low + 1 : low;
    flush();
    // Keep large tables out of the instruction cache.
    if (n > 16) { leave(c.pc, depth); return; }
    frame_word(false, 0, top - 1);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t key = table ? low + i : mem_r32(t + 8 + 8 * i);
        uint32_t target = mem_r32(t + 12 + i * (table ? 4 : 8));
        if (key < 256) h(0x2800 | key); // cmp r0, #key
        else { imm(1, key); h(0x4288); }
        edge(target, EQ, depth - 1);
    }
    edge(mem_r32(t), AL, depth - 1);
}
static void branch(uint32_t op, uint32_t top, uint32_t depth_after) {
    static const uint8_t conditions[] = {EQ, NE, LT, GE, GT, LE, EQ, NE, LT, GE, GT, LE, EQ, NE, EQ, NE, AL};
    uint32_t cond = conditions[op - OP_IFEQ], target = pair(1);
    c.busy = 0;
    if (op >= OP_IF_ICMPEQ && op <= OP_IF_ACMPNE) {
        uint32_t a = read_slot(top - 2), b = read_slot(top - 1);
        dp(13, true, 15, a, b, 0);
    } else if (op != OP_GOTO) {
        uint32_t r = read_slot(top - 1);
        w(0xf1b0 | r, 0x0f00);
    }
    // Stores don't set flags. An untaken conditional consumes no turn.
    trim(c.locals + depth_after);
    flush();
    edge(target, cond, depth_after);
}

static bool emit(bool writing, uint32_t limit) {
    c.writing = writing; c.pos = c.sent = c.inlined = 0; c.limit = limit;
    forget();
    // A sorted list of {rewritten pc, stack depth, native offset}, all
    // in halfwords. A frame resuming at any other PC stays interpreted.
    h(c.count); h(c.locals); h(FR_WORDS + c.locals + c.stack); h(c.pending);
    for (uint32_t pc = 0; pc < c.length; ++pc) {
        Point *p = &jit_points[pc];
        if (p->state & ENTRY) { h(pc); h(p->state & DEPTH); h(p->offset); }
    }
    for (c.pc = 0; c.pc < c.length && !c.bad; ++c.pc) {
        Point *p = &jit_points[c.pc];
        if (!(p->state & LIVE)) continue;
        if (p->state & JOIN) flush();
        if (writing && p->offset != c.pos) return false;
        p->offset = (uint16_t)c.pos;
        uint32_t word = u(0), op = word & 255, d = p->state & DEPTH, next;
        if (!effect(op, word >> 8, d, &next)) return false;
        if (c.pc + 1 == config.jit_exit) { flush(); leave(c.pc, d); }
        if (op >= OP_IFEQ && op <= OP_GOTO) branch(op, c.locals + d, next);
        else if (op == OP_TABLESWITCH || op == OP_LOOKUPSWITCH) switch_branch(op, c.locals + d, d);
        else simple(op, word >> 8, d, c.locals + d);
        trim(c.locals + next);
    }
    if (c.pos & 1) h(0xbf00);
    send_chunk();
    return !c.bad;
}

// Each tier has an address-ordered list. A promoted method keeps its
// executable PSRAM copy. Demotion only switches its handle. All internal
// branches and ADRs are method-local, and calls look up the current handle.
typedef struct {
    uint16_t psram, size; // tagged original handle (or zero), actual halfwords
    uint16_t next[TIERS];
} Resident;
static Resident *resident;
static uint16_t first_resident[TIERS] = {SLOTS, SLOTS};
static uint16_t tail_hint[TIERS] = {SLOTS, SLOTS};

static uint32_t position(unsigned tier, uint32_t i) {
    if (tier == EXTERNAL) return (resident[i].psram - PSRAM_TAG) * PSRAM_STEP;
    return (jit_hot[i].entry - 1u) * 2;
}
static uint32_t span(unsigned tier, uint32_t size) {
    return tier == EXTERNAL ? (size + PSRAM_STEP - 1u) & ~(PSRAM_STEP - 1u) : size;
}
static uint16_t *link_to(unsigned tier, uint32_t i) {
    uint16_t *link = &first_resident[tier];
    while (*link != i) {
        if (*link == SLOTS) vm_fatal("missing resident JIT method");
        link = &resident[*link].next[tier];
    }
    return link;
}
static void unlink_resident(unsigned tier, uint16_t *link) {
    uint32_t i = *link;
    if (tail_hint[tier] == i) tail_hint[tier] = SLOTS;
    *link = resident[i].next[tier];
}
// The primary list is EXTERNAL when present, otherwise FAST. Retiring a
// primary entry must also remove any promoted copy, including on relink.
static void retire(uint16_t *link, bool evict) {
    uint32_t i = *link;
    Hot *p = &jit_hot[i];
    Resident *r = &resident[i];
    if (r->psram && !(p->entry & PSRAM_TAG)) unlink_resident(FAST, link_to(FAST, i));
    unlink_resident(r->psram ? EXTERNAL : FAST, link);
    if (jit_paths.pending == p) jit_paths.pending = NULL;
    for (uint32_t k = 0; k < DISPATCH_SLOTS; ++k)
        if (jit_dispatch[k].hot == p) jit_dispatch[k].hot = NULL;
    if (evict) {
        ++stats.evicted;
        if (!p->heat) p->heat = (uint16_t)(config.jit < 64 ? 64 : config.jit);
    }
    p->entry = 0;
    jit_visits[i] = 0;
}
static void displace(unsigned tier, uint16_t *link) {
    uint32_t i = *link;
    if (tier == FAST && resident[i].psram) {
        unlink_resident(FAST, link);
        jit_hot[i].entry = resident[i].psram;
        jit_visits[i] = 0;
        ++stats.demotions;
    } else {
        retire(link, true);
    }
}
static uint32_t cost_of(unsigned tier, uint32_t i) {
    // Prefer keeping both copies of a hot method over losing the SRAM one.
    uint32_t bonus = tier == EXTERNAL && !(jit_hot[i].entry & PSRAM_TAG) ? 256u : 0;
    return 1u + jit_visits[i] + bonus;
}

// Sliding window over all possible starts (zero or a resident's end).
// Prefer a free hole, otherwise displace the lowest combined visit score.
// The caller has already checked that the aligned span fits an empty tier.
static uint16_t *reserve(unsigned tier, uint32_t size, uint32_t *start) {
    uint16_t *link = &first_resident[tier], *best = link;
    uint32_t right = *link, at = 0, cost = 0, lowest = UINT32_MAX;
    size = span(tier, size);
    // Avoid walking the PSRAM directory on every new method during warmup.
    // Removing the tail drops the hint until the next successful append.
    uint32_t last = tail_hint[tier];
    if (last != SLOTS) {
        uint32_t end = position(tier, last) + span(tier, resident[last].size);
        if (end + size <= capacity[tier]) {
            *start = end;
            return &resident[last].next[tier];
        }
    }
    *start = 0;
    while (at + size <= capacity[tier]) {
        while (right != SLOTS && position(tier, right) < at + size) {
            cost += cost_of(tier, right);
            right = resident[right].next[tier];
        }
        if (cost < lowest) {
            best = link;
            *start = at;
            lowest = cost;
            if (!cost) return best;
        }
        uint32_t left = *link;
        at = position(tier, left) + span(tier, resident[left].size);
        cost -= cost_of(tier, left);
        link = &resident[left].next[tier];
    }
    for (uint32_t i = first_resident[tier]; i != SLOTS; i = resident[i].next[tier])
        jit_visits[i] >>= 1;
    while (*best != SLOTS && position(tier, *best) < *start + size) displace(tier, best);
    return best;
}
static void install(Hot *p, unsigned tier, uint16_t *link, uint32_t start) {
    uint16_t i = (uint16_t)(p - jit_hot);
    if (*link == SLOTS) tail_hint[tier] = i;
    resident[i].next[tier] = *link;
    *link = i;
    if (tier == EXTERNAL) {
        resident[i].psram = (uint16_t)(PSRAM_TAG | (start / PSRAM_STEP));
        p->entry = resident[i].psram;
    } else {
        p->entry = (uint16_t)(start / 2 + 1);
    }
    p->heat = 0;
}
static void promote(Hot *p) {
    jit_paths.pending = NULL;
    if (!(p->entry & PSRAM_TAG) || p->heat) return;
    uint32_t i = (uint32_t)(p - jit_hot), size = resident[i].size, start;
    if (size > capacity[FAST]) { jit_visits[i] = 0; return; }
    const uint16_t *src = block(p);
    uint16_t *link = reserve(FAST, size, &start);
    // CODE_WRITE accepts writable source buffers. This is the only copy
    // of an existing body. Ordinary calls and demotions never copy code.
    for (uint32_t at = 0; at < size; at += CHUNK) {
        uint32_t bytes = 2 * (size - at < CHUNK ? size - at : CHUNK);
        memcpy(jit_buffer, src + at, bytes);
        if (!publish(jit_paths.sram + start + at, bytes)) return;
    }
    install(p, FAST, link, start);
    ++stats.promotions;
    stats.promoted_bytes += 2 * size;
}

static void compile(Hot *p) {
    unsigned tier = jit_paths.psram ? EXTERNAL : FAST;
    uint32_t i = (uint32_t)(p - jit_hot);
    bool relink = p->entry != 0;
    if (relink) retire(link_to(tier, i), false);
    // PC table entries are 16-bit halfword offsets within a single method.
    uint32_t limit = capacity[tier] < UINT16_MAX ? capacity[tier] : UINT16_MAX;
    if (!plan(p->method) || !emit(false, limit)) goto refuse;
    uint32_t size = c.pos;
    uint16_t *link = reserve(tier, size, &c.start);
    if (!emit(true, size) || c.pos != size) goto refuse;
    resident[i].size = (uint16_t)size;
    install(p, tier, link, c.start);
    ++stats.methods;
    if (relink) ++stats.relinks;
    stats.inlined += c.inlined;
    stats.bytes += size * 2;
    return;
refuse:
    p->heat = NEVER;
    ++stats.refused;
}
static Hot *find(Ref method, bool heat) {
    uint32_t first = method * 2654435761u >> 22;
    Hot *cold = NULL;
    for (uint32_t k = 0; k < PROBES; ++k) {
        Hot *p = &jit_hot[(first + k) & (SLOTS - 1)];
        if (p->method == method) return p;
        if (!p->method) { cold = p; break; }
        if (!p->entry && (!cold || p->heat > cold->heat)) cold = p;
    }
    // Compiled callers only look up. Only a new interpreter heat probe
    // may reclaim a full set, preferring a PSRAM-only method.
    if (!heat) return NULL;
    if (!cold) {
        unsigned tier = jit_paths.psram ? EXTERNAL : FAST;
        uint32_t victim = first;
        for (uint32_t k = 1; k < PROBES; ++k) {
            uint32_t i = (first + k) & (SLOTS - 1);
            if (cost_of(tier, i) < cost_of(tier, victim)) victim = i;
        }
        retire(link_to(tier, victim), true);
        cold = &jit_hot[victim];
    }
    *cold = (Hot){.method = method, .heat = (uint16_t)config.jit};
    return cold;
}

void jit_resolved(Ref method) {
    if (!jit_enabled) return;
    Hot *p = find(method, false);
    // Both placements become unavailable immediately. Rebuild only
    // after all native continuations have been discarded.
    if (p && p->entry && block(p)[3]) p->heat = 1;
}

int32_t jit_run(Ref method, uint32_t *fp, int32_t turn, bool heat) {
    if (current->overflow) return turn;
    if (jit_paths.pending) {
        promote(jit_paths.pending);
        if (!jit_enabled) return turn;
    }
    Hot *p = find(method, heat);
    if (!p || p->heat == NEVER) return turn;
    if (!p->entry || p->heat) {
        if (!heat || --p->heat) return turn;
        compile(p);
    }
    if (!p->entry) return turn;
    const uint16_t *base = block(p);
    uint32_t pc = fp[FR_PC], lo = 0, hi = base[0];
    if (pc) {
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            if (base[HEADER + 3 * mid] < pc) lo = mid + 1;
            else hi = mid;
        }
    }
    const uint16_t *e = base + HEADER + 3 * lo;
    if (lo >= base[0] || e[0] != pc || e[1] != fp[FR_SP]) { ++stats.misses; return turn; }
    touch(p);
    ++stats.entries;
    Ref frame = current->frame;
    uint64_t state = enter(fp + FR_WORDS, turn, tlb_read, tlb_write, (uintptr_t)(base + e[2]) | 1,
                           frame, jit_returns);
    turn = (int32_t)state;
    current->frame = (Ref)(state >> 32);
    if (turn < 0) {
        // A tight loop can spend an entire turn in one entry. Count this
        // as hot even if the loop never calls another compiled method.
        if (jit_paths.psram && jit_paths.sram && !jit_paths.pending) {
            uint32_t *last = fp + (int32_t)(current->frame - frame) / 4;
            Hot *loop = find(last[FR_METHOD], false);
            if (loop && (loop->entry & PSRAM_TAG)) jit_paths.pending = loop;
        }
        ++stats.yields;
        return turn;
    }
    if (!config.stats) return turn;
    if (current->frame != frame) {
        fp += (int32_t)(current->frame - frame) / 4;
        method = fp[FR_METHOD];
    }
    uint32_t op = mem_r16(METHOD_GET(method, CODE) + 2 * fp[FR_PC]) & 255;
    if (unresolved(op)) ++stats.links;
    else if (invoke(op)) ++stats.calls;
    else if (returns(op)) ++stats.returns;
    else ++stats.other;
    return turn;
}
void jit_start(void) {
    jit_paths.sram = jit_sram_start;
    jit_paths.psram = config.jit_psram ? jit_psram_start : NULL;
    jit_enabled = config.jit && (jit_paths.sram || jit_paths.psram);
    if (!jit_enabled) return;
    if (jit_paths.sram) capacity[FAST] = (config.jit_cache ? config.jit_cache : JIT_SRAM_BYTES) / 4 * 2;
    if (jit_paths.psram) capacity[EXTERNAL] = config.jit_psram / (2 * PSRAM_STEP) * PSRAM_STEP;
    resident = plat_ram(SLOTS * sizeof *resident);
}
void jit_stats(void) {
    char line[224];
    int n = snprintf(line, sizeof line, "[stats] jit: %s %u methods %u bytes %u entries %u evictions %u refused %u failures\n",
                     jit_enabled ? "on" : "off", stats.methods, stats.bytes, stats.entries, stats.evicted, stats.refused, stats.failures);
    plat_out(2, line, (uint32_t)n);
    n = snprintf(line, sizeof line, "[stats] jit exits: %u calls %u returns %u links %u yields %u other, %u missed entries\n",
                 stats.calls, stats.returns, stats.links, stats.yields, stats.other, stats.misses);
    plat_out(2, line, (uint32_t)n);
    n = snprintf(line, sizeof line, "[stats] jit paths: %u relinks %u inlined sites %u cache hits %u allocations\n",
                 stats.relinks, stats.inlined, jit_paths.cached, jit_paths.allocated);
    plat_out(2, line, (uint32_t)n);
    uint32_t ext = 2 * capacity[EXTERNAL], fast = 2 * capacity[FAST];
    n = snprintf(line, sizeof line, "[stats] jit cache: %u %s PSRAM, %u %s SRAM, %u PSRAM runs, %u SRAM runs, %u promotions %u bytes, %u demotions\n",
                 ext % 1024 ? ext : ext / 1024, ext % 1024 ? "B" : "KB",
                 fast % 1024 ? fast : fast / 1024, fast % 1024 ? "B" : "KB",
                 jit_paths.runs[EXTERNAL], jit_paths.runs[FAST],
                 stats.promotions, stats.promoted_bytes, stats.demotions);
    plat_out(2, line, (uint32_t)n);
}
#endif
