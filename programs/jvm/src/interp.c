#include "interp.h"
#include "jit.h"
#include "lambda.h"
#include "handles.h"
#include "ops.h"
#include "plat.h"
#include "sound.h"
#include <stdio.h>

uint64_t op_counts[256];

// ---- numbers ----

static inline int32_t to_int(double v) { return v != v ? 0 : v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (int32_t)v; }
static inline int32_t to_intf(float v) { return v != v ? 0 : v >= 2147483648.0f ? INT32_MAX : v <= -2147483648.0f ? INT32_MIN : (int32_t)v; }
static inline int64_t to_long(double v) { return v != v ? 0 : v >= 9223372036854775808.0 ? INT64_MAX : v <= -9223372036854775808.0 ? INT64_MIN : (int64_t)v; }
static inline int64_t to_longf(float v) { return v != v ? 0 : v >= 9223372036854775808.0f ? INT64_MAX : v <= -9223372036854775808.0f ? INT64_MIN : (int64_t)v; }

// The remainder with the sign of a, by long division of the mantissas: always exact.
#define EXACT_FMOD(name, real, word, sword, mantissa, width) \
real name(real a, real b) { \
    word x, y; \
    memcpy(&x, &a, sizeof x); memcpy(&y, &b, sizeof y); \
    const word sign_bit = (word)1 << (width - 1), one = (word)1 << mantissa, inf = (sign_bit - 1) & ~(one - 1); \
    word sign = x & sign_bit; \
    x &= ~sign_bit; y &= ~sign_bit; \
    if (!y || x >= inf || y > inf) return (a * b) / (a * b); \
    if (x < y) return a; \
    if (x == y) { memcpy(&a, &sign, sizeof a); return a; } \
    int ex = (int)(x >> mantissa), ey = (int)(y >> mantissa); \
    word mx = x & (one - 1), my = y & (one - 1); \
    if (ex) mx |= one; else for (ex = 1; !(mx & one); --ex) mx <<= 1; \
    if (ey) my |= one; else for (ey = 1; !(my & one); --ey) my <<= 1; \
    for (;; --ex, mx <<= 1) { if (mx >= my) mx -= my; if (ex == ey || !mx) break; } \
    if (mx) { \
        while (!(mx & one)) { mx <<= 1; --ey; } \
        if (ey > 0) mx = (mx & (one - 1)) | (word)ey << mantissa; else mx >>= 1 - ey; \
    } \
    mx |= sign; \
    memcpy(&a, &mx, sizeof a); \
    return a; \
}
EXACT_FMOD(exact_fmod, double, uint64_t, int64_t, 52, 64)
EXACT_FMOD(exact_fmodf, float, uint32_t, int32_t, 23, 32)

static inline uint64_t get64(const uint32_t *p) { return p[0] | (uint64_t)p[1] << 32; }
static inline void set64(uint32_t *p, uint64_t v) { p[0] = (uint32_t)v; p[1] = (uint32_t)(v >> 32); }
static inline float getf(const uint32_t *p) { float v; memcpy(&v, p, 4); return v; }
static inline void setf(uint32_t *p, float v) { memcpy(p, &v, 4); }
static inline double getd(const uint32_t *p) { uint64_t w = get64(p); double v; memcpy(&v, &w, 8); return v; }
static inline void setd(uint32_t *p, double v) { uint64_t w; memcpy(&w, &v, 8); set64(p, w); }

#ifdef __arm__
bool jit_number(uint32_t op, uint32_t *sp) {
#define NUMBER(name) case OP_##name:
#define FINISH() return true
    switch (op) {
#include "numbers.inc"
    }
#undef FINISH
#undef NUMBER
by_zero:
    return false;
}
#endif

// ---- resolving what instructions name ----

bool cp_class(Thread *t, Ref cls, uint32_t cp, Ref *out) {
    Ref slot = cp_slot(cls, cp);
    if ((*out = mem_r32(slot))) return true;
    if (!class_resolve(t, cp_value(cls, cp), CLASS_GET(cls, LOADER), out)) return false;
    mem_w32(slot, *out);
    return true;
}
static void member(Ref cls, uint32_t cp, uint32_t *class_cp, Ref *name, Ref *desc) {
    uint32_t v = cp_value(cls, cp), nt = cp_value(cls, v & 0xffff);
    *class_cp = v >> 16; *name = cp_value(cls, nt >> 16); *desc = cp_value(cls, nt & 0xffff);
}
static bool changed(Thread *t, const char *format, Ref c, Ref name, Ref desc) {
    char cls[512], text[1100];
    sym_copy(CLASS_GET(c, NAME), cls, sizeof cls);
    snprintf(text, sizeof text, format, dotted(cls), sym_text(name), desc ? sym_text(desc) : "");
    vm_throw(t, "java/lang/IncompatibleClassChangeError", text);
    return false;
}
static bool resolve_field(Thread *t, Ref cls, uint32_t cp, bool is_static, Ref *out) {
    uint32_t class_cp;
    Ref name, desc, owner, slot = cp_slot(cls, cp);
    member(cls, cp, &class_cp, &name, &desc);
    if (!(*out = mem_r32(slot))) {
        if (!cp_class(t, cls, class_cp, &owner)) return false;
        if (!(*out = field_find(owner, name, desc))) { vm_throw(t, "java/lang/NoSuchFieldError", sym_text(name)); return false; }
        mem_w32(slot, *out);
    }
    if (!(FIELD_GET(*out, ACCESS) & ACC_STATIC) == is_static) return changed(t, is_static ? "Expected static field %s.%s%.0s" : "Expected non-static field %s.%s%.0s", FIELD_GET(*out, CLASS), name, 0);
    return true;
}
static bool resolve_method(Thread *t, Ref cls, uint32_t cp, bool is_static, Ref *out) {
    uint32_t class_cp;
    Ref name, desc, owner, slot = cp_slot(cls, cp);
    member(cls, cp, &class_cp, &name, &desc);
    if (!(*out = mem_r32(slot))) {
        if (!cp_class(t, cls, class_cp, &owner)) return false;
        if (!(*out = method_find(owner, name, desc))) {
            char text[512];
            sym_copy(CLASS_GET(owner, NAME), text, sizeof text);
            vm_throwf(t, "java/lang/NoSuchMethodError", "%s.%s%s", dotted(text), sym_text(name), sym_text(desc));
            return false;
        }
        mem_w32(slot, *out);
    }
    if (!(METHOD_GET(*out, ACCESS) & ACC_STATIC) == is_static) return changed(t, is_static ? "Expected static method %s.%s%s" : "Expecting non-static method %s.%s%s", METHOD_GET(*out, CLASS), name, desc);
    return true;
}

enum { CALLS = 512 };
VM_FAST struct { Ref cls, method, target; } call_cache[CALLS];
Ref interface_cached(Ref cls, Ref m) {
    uint32_t k = (cls >> 4 ^ m >> 3) % CALLS;
    if (call_cache[k].cls == cls && call_cache[k].method == m) return call_cache[k].target;
    return 0;
}
Ref interface_target(Thread *t, Ref cls, Ref m) {
    Ref cached = interface_cached(cls, m);
    if (cached) return cached;
    uint32_t k = (cls >> 4 ^ m >> 3) % CALLS;
    Ref owner = METHOD_GET(m, CLASS), target = method_select(cls, m);
    if (CLASS_GET(owner, ACCESS) & ACC_INTERFACE && !class_is_sub(cls, owner)) {
        char a[512], b[512];
        sym_copy(CLASS_GET(cls, NAME), a, sizeof a); sym_copy(CLASS_GET(owner, NAME), b, sizeof b);
        vm_throwf(t, "java/lang/IncompatibleClassChangeError", "Class %s does not implement the requested interface %s", dotted(a), dotted(b));
        return 0;
    }
    if (target == 1) {
        vm_throwf(t, "java/lang/IncompatibleClassChangeError", "Conflicting default methods: %s", sym_text(METHOD_GET(m, NAME)));
        return 0;
    }
    if (!target) target = m;                        // abstract: the call will say so
    call_cache[k].cls = cls; call_cache[k].method = m; call_cache[k].target = target;
    return target;
}

static void class_cast(Thread *t, Ref from, Ref to) {
    char a[512], b[512];
    sym_copy(CLASS_GET(from, NAME), a, sizeof a); sym_copy(CLASS_GET(to, NAME), b, sizeof b);
    vm_throwf(t, "java/lang/ClassCastException", "%s cannot be cast to %s", dotted(a), dotted(b));
}

// new int[a][b]...: args[0] is the class, then the sizes. The arrays are made level by level: result, then its elements.
bool multi_array(Thread *t, Ref cls, const uint32_t *sizes, uint32_t dims, Ref *result) {
    static Ref level, outer;                        // roots: the array being filled at each depth
    static bool ready;
    if (!ready) { gc_root(&level); gc_root(&outer); ready = true; }
    for (uint32_t i = 0; i < dims; ++i) if ((int32_t)sizes[i] < 0) { vm_throw(t, "java/lang/NegativeArraySizeException", NULL); return false; }
    // All arrays of one depth hang in a list through an Object[]: {next list, arrays...} would need more memory, so walk by index instead.
    if (!(outer = heap_array(cls, sizes[0]))) goto full;
    uint64_t count = 1;
    for (uint32_t d = 1; d < dims; ++d) {
        count *= sizes[d - 1];
        cls = CLASS_GET(cls, ELEM);
        for (uint64_t n = 0; n < count; ++n) {
            if (!(level = heap_array(cls, sizes[d]))) goto full;
            Ref at = outer;
            uint64_t left = n, span = count;
            for (uint32_t k = 0;; ++k) {
                span /= sizes[k];
                uint32_t i = (uint32_t)(left / span);
                left %= span;
                if (k + 1 == d) { heap_store(at, 12 + 4 * i, level); break; }
                at = mem_r32(at + 12 + 4 * i);
            }
        }
    }
    *result = outer;
    outer = level = 0;
    return true;
full:
    outer = level = 0;
    throw_memory(t);
    return false;
}

// ---- finishing a method ----

// The method's frame is gone. Hands its result to the caller: the end of a call instruction, or a native method's next step.
VM_HOT static void deliver(Thread *t, uint32_t flags, uint8_t letter, const uint32_t *value) {
    Ref f = t->frame;
    if (!f) return;
    uint32_t n = type_words(letter), *h = mem_host(f, true), m = h[FR_METHOD];
    if (flags & FF_INVOKED) {
        h[FR_PC] += op_units[OP_INVOKESTATIC];
        uint32_t *to = h + FR_WORDS + h[FR_LOCALS] + h[FR_SP];
        h[FR_SP] += n;
        memcpy(to, value, 4 * n);
    } else if (h[FR_FLAGS] & FF_NATIVE) {
        uint32_t args = METHOD_GET(m, ARGS);
        h = mem_host(f, true);
        memcpy(h + FR_WORDS + args + NATIVE_KEEP, value, 4 * n);
        h[FR_FLAGS] = (h[FR_FLAGS] & ~(uint32_t)(FF_RESULT_REF | FF_THREW)) | (type_is_ref(letter) ? FF_RESULT_REF : 0);
    }
}

static void run_native(Thread *t) {
    Ref f = t->frame;
    uint32_t *h = mem_lock(f, true);
    Ref m = h[FR_METHOD];
    uint32_t n = METHOD_GET(m, ARGS), index = METHOD_GET(m, NATIVE), flags = h[FR_FLAGS];
    if (!index) {
        index = native_find(METHOD_GET(m, CLASS), METHOD_GET(m, NAME), METHOD_GET(m, DESC));
        if (!index) {
            mem_unlock(f);
            char cls[512];
            sym_copy(CLASS_GET(METHOD_GET(m, CLASS), NAME), cls, sizeof cls);
            vm_throwf(t, "java/lang/UnsatisfiedLinkError", "%s.%s%s", dotted(cls), sym_text(METHOD_GET(m, NAME)), sym_text(METHOD_GET(m, DESC)));
            return;
        }
        METHOD_SET(m, NATIVE, index);
        if (native_catches(index)) METHOD_SET(m, FLAGS, METHOD_GET(m, FLAGS) | MF_CATCHES);
    }
    uint32_t *extra = h + FR_WORDS + n;
    NativeCall c = {.thread = t, .method = m, .args = h + FR_WORDS, .keep = extra, .result = extra + NATIVE_KEEP, .raw = extra + NATIVE_KEEP + NATIVE_RESULT, .step = h[FR_STEP], .threw = flags & FF_THREW};
    h[FR_STEP]++;
    NativeResult r = native_function(index)(&c);
    if (r == NAT_DONE) {
        uint32_t value[2] = {c.result[0], c.result[1]};
        uint8_t letter = (uint8_t)METHOD_GET(m, RETURN);
        mem_unlock(f);
        frame_pop(t);
        deliver(t, flags, letter, value);
    } else {
        h[FR_FLAGS] = (h[FR_FLAGS] & ~(uint32_t)FF_THREW) | (r == NAT_THROW ? FF_LEFT : 0);
        mem_unlock(f);
    }
    if (config.shake) mem_shake();
}

// ---- the interpreter ----

VM_FAST const void *jump_table[256];           // read for each instruction

// Fetching code takes a read lock. Only resolving a site invalidates its
// backing copy. Keep this uncommon path out of the SRAM dispatch loop.
static __attribute__((noinline)) void patch_code(Ref method, Ref page, const uint16_t *pc,
                                                 uint32_t op, uint32_t value, bool wide) {
    (void)mem_host(page, true);             // pc is stable while the page is locked
    uint16_t *dst = (uint16_t *)pc;
    dst[2] = (uint16_t)value;
    if (wide) dst[3] = (uint16_t)(value >> 16);
    dst[0] = (uint16_t)((dst[0] & 0xff00) | op);
    jit_resolved(method);                   // only after the complete patch is visible
}

// For computed gotos GCC's manual advises against gcse: it would join all of them into one.
#ifndef __clang__
__attribute__((optimize("no-gcse")))
#endif
VM_HOT void interp_run(void) {
    static const void *const labels[] = {
#define OP(name, units, take, put) &&op_##name,
#include "ops.inc"
#undef OP
    };
    static bool copied;
    if (!copied) { memcpy(jump_table, labels, sizeof labels); copied = true; }
    const void *const *jumps = jump_table;
    __asm__("" : "+r"(jumps));                              // else GCC looks up the table's address at each jump
    enum { TURN = 1000 };
    Thread *t = current;
    Ref frame = 0, frame_page = 0, code = 0, code_page = 0, cls = 0, method = 0, r;
    uint32_t *fp = NULL, *lp = NULL, *sp = NULL, x, n;      // sp: the first free word
    uint8_t *code_host = NULL;
    const uint16_t *pc = NULL;
    int32_t turn = TURN;

#define U(k) (pc[k])
#define U32(k) ((uint32_t)pc[k] | (uint32_t)pc[(k) + 1] << 16)
#define X (*pc >> 8)
#define DISPATCH() goto *jumps[*pc & 255]
#define NEXT(units) do { pc += (units); DISPATCH(); } while (0)
#define PC() ((code_page + (uint32_t)((const uint8_t *)pc - code_host) - code) / 2)
#define SAVE() (fp[FR_PC] = PC(), fp[FR_SP] = (uint32_t)(sp - lp) - fp[FR_LOCALS])
#define SLOW() do { SAVE(); goto resume; } while (0)
#define THROW(c, text) do { SAVE(); vm_throw(t, c, text); goto resume; } while (0)
#ifdef __arm__
    // No native return addresses on the Java stack. Re-lookup after a
    // call is safe even if another thread has recycled the whole cache.
#define PROBE(at, hot) do { \
        if (jit_enabled) { fp[FR_PC] = (at); fp[FR_SP] = (uint32_t)(sp - lp) - fp[FR_LOCALS]; \
            turn = jit_run(method, fp, turn, hot); \
            if (turn < 0) goto switch_thread; \
            if (frame != t->frame) { fp += (t->frame - frame) / 4; frame_page = frame = t->frame; \
                lp = fp + FR_WORDS; method = fp[FR_METHOD]; cls = METHOD_GET(method, CLASS); code = METHOD_GET(method, CODE); } \
            sp = lp + fp[FR_LOCALS] + fp[FR_SP]; \
            r = code + 2 * fp[FR_PC]; goto fetch_code; } } while (0)
#else
#define PROBE(at, hot) ((void)0)
#endif
#define JUMP_TO(target) do { \
        uint32_t to_ = (target); Ref at_ = code + 2 * to_; \
        if (at_ <= code_page + (uint32_t)((const uint8_t *)pc - code_host)) { \
            if (--turn < 0) { fp[FR_PC] = to_; fp[FR_SP] = (uint32_t)(sp - lp) - fp[FR_LOCALS]; goto switch_thread; } \
            PROBE(to_, true); } \
        if (at_ - code_page < PAGE) pc = (const uint16_t *)(code_host + (at_ - code_page)); \
        else { mem_unlock(code_page); code_page = at_ & ~(PAGE - 1u); code_host = mem_lock(code_page, false); pc = (const uint16_t *)(code_host + (at_ - code_page)); } \
        DISPATCH(); } while (0)
#define BRANCH(condition) do { if (condition) JUMP_TO(U32(1)); NEXT(3); } while (0)
#define PATCH32(op, v) patch_code(method, code_page, pc, (op), (v), true)

switch_thread:
    if (code_page) mem_unlock(code_page);
    if (frame_page) mem_unlock(frame_page);
    code_page = frame_page = 0;
    goto pick;

resume:                                             // the thread's state is all in memory; go on with its newest frame
    if (code_page) mem_unlock(code_page);
    if (frame_page) mem_unlock(frame_page);
    code_page = frame_page = 0;
    if (!t || t->state != T_READY || turn < 0 || gc_references_waiting) {
pick:
        plat_poll();
        sound_feed();
        if (!threads_pick()) return;
        t = current;
        turn = TURN;
    }
    if (t->exception && !unwind(t)) vm_fatal("an exception left the first frame");
    if (!t->frame) { thread_end(t); goto resume; }
    frame = t->frame;
    n = mem_r32(frame + 4 * FR_FLAGS);
    if (n & FF_LOCK) {
        if (!lock_enter(t, mem_r32(frame + 4 * FR_SYNC))) goto resume;
        mem_w32(frame + 4 * FR_FLAGS, n & ~(uint32_t)FF_LOCK);
    }
    if (n & FF_NATIVE) { run_native(t); goto resume; }

    frame_page = frame;
    fp = mem_lock(frame, true);
    method = fp[FR_METHOD];
    cls = METHOD_GET(method, CLASS);
    code = METHOD_GET(method, CODE);
    lp = fp + FR_WORDS;
    fp[FR_LOCALS] = METHOD_GET(method, LOCALS);     // here: where the operand stack starts
    sp = lp + fp[FR_LOCALS] + fp[FR_SP];
    r = code + 2 * fp[FR_PC];
    PROBE(fp[FR_PC], fp[FR_PC] == 0);
#ifdef __arm__
fetch_code:
#endif
    if (r - code_page >= PAGE) {
        if (code_page) mem_unlock(code_page);
        code_page = r & ~(PAGE - 1u);
        code_host = mem_lock(code_page, false);
    }
    pc = (const uint16_t *)(code_host + (r - code_page));
    DISPATCH();

op_NOP: NEXT(1);
op_COUNT: ++op_counts[X]; NEXT(1);
op_PAGE_END:
    mem_unlock(code_page);
    code_page += PAGE;
    code_host = mem_lock(code_page, false);
    pc = (const uint16_t *)code_host;
    DISPATCH();

op_ICONST8: *sp++ = (uint32_t)(int8_t)X; NEXT(1);
op_ICONST16: *sp++ = (uint32_t)(int16_t)U(1); NEXT(2);
op_ICONST32: *sp++ = U32(1); NEXT(3);
op_ACONST_NULL: *sp++ = 0; NEXT(1);
op_LCONST8: set64(sp, (uint64_t)(int8_t)X); sp += 2; NEXT(1);
op_LCONST64: sp[0] = U32(1); sp[1] = U32(3); sp += 2; NEXT(5);
op_LDC_REF: *sp++ = U32(2); NEXT(4);
op_LDC_STRING:
    SAVE();
    r = string_constant(cp_value(cls, U(1)));
    if (!r) { throw_memory(t); goto resume; }
    PATCH32(OP_LDC_REF, r);
    DISPATCH();
op_LDC_CLASS:
    SAVE();
    if (!cp_class(t, cls, U(1), &r)) goto resume;
    PATCH32(OP_LDC_REF, class_mirror(r));
    DISPATCH();
op_LDC_OTHER:
    SAVE();
    if (!handle_site(t, cls, U(1), SITE_CONSTANT, &r)) goto resume;
    *sp++ = site_object(r);
    NEXT(4);

op_ILOAD: op_ALOAD: *sp++ = lp[X]; NEXT(1);
op_LLOAD: sp[0] = lp[X]; sp[1] = lp[X + 1]; sp += 2; NEXT(1);
op_ISTORE: op_ASTORE: lp[X] = *--sp; NEXT(1);
op_LSTORE: sp -= 2; lp[X] = sp[0]; lp[X + 1] = sp[1]; NEXT(1);
op_ILOAD_W: op_ALOAD_W: *sp++ = lp[U(1)]; NEXT(2);
op_LLOAD_W: sp[0] = lp[U(1)]; sp[1] = lp[U(1) + 1]; sp += 2; NEXT(2);
op_ISTORE_W: op_ASTORE_W: lp[U(1)] = *--sp; NEXT(2);
op_LSTORE_W: sp -= 2; lp[U(1)] = sp[0]; lp[U(1) + 1] = sp[1]; NEXT(2);
op_IINC: lp[X] += (uint32_t)(int16_t)U(1); NEXT(2);
op_IINC_W: lp[U(1)] += (uint32_t)(int16_t)U(2); NEXT(3);

#define ELEMENT(array, index) \
    r = (array); x = (index); \
    if (UNLIKELY(!r)) goto null_pointer; \
    if (UNLIKELY(x >= mem_r32(r + OBJ_LENGTH))) goto out_of_bounds
op_IALOAD: op_AALOAD: ELEMENT(sp[-2], sp[-1]); sp[-2] = mem_r32(r + 12 + 4 * x); --sp; NEXT(1);
op_LALOAD: ELEMENT(sp[-2], sp[-1]); set64(sp - 2, mem_r64(r + 16 + 8 * x)); NEXT(1);
op_BALOAD: ELEMENT(sp[-2], sp[-1]); sp[-2] = (uint32_t)(int8_t)mem_r8(r + 12 + x); --sp; NEXT(1);
op_CALOAD: ELEMENT(sp[-2], sp[-1]); sp[-2] = mem_r16(r + 12 + 2 * x); --sp; NEXT(1);
op_SALOAD: ELEMENT(sp[-2], sp[-1]); sp[-2] = (uint32_t)(int16_t)mem_r16(r + 12 + 2 * x); --sp; NEXT(1);
op_IASTORE: ELEMENT(sp[-3], sp[-2]); mem_w32(r + 12 + 4 * x, sp[-1]); sp -= 3; NEXT(1);
op_LASTORE: ELEMENT(sp[-4], sp[-3]); mem_w64(r + 16 + 8 * x, get64(sp - 2)); sp -= 4; NEXT(1);
op_BASTORE: ELEMENT(sp[-3], sp[-2]); mem_w8(r + 12 + x, (uint8_t)sp[-1]); sp -= 3; NEXT(1);
op_CASTORE: ELEMENT(sp[-3], sp[-2]); mem_w16(r + 12 + 2 * x, (uint16_t)sp[-1]); sp -= 3; NEXT(1);
op_AASTORE:
    ELEMENT(sp[-3], sp[-2]);
    if (sp[-1]) {
        Ref wanted = CLASS_GET(object_class(r), ELEM), have = object_class(sp[-1]);
        if (wanted != have && wanted != known[K_OBJECT] && !class_is_sub(have, wanted)) {
            char name[512];
            sym_copy(CLASS_GET(have, NAME), name, sizeof name);
            THROW("java/lang/ArrayStoreException", dotted(name));
        }
    }
    heap_store(r, 12 + 4 * x, sp[-1]);
    sp -= 3;
    NEXT(1);

op_POP: --sp; NEXT(1);
op_POP2: sp -= 2; NEXT(1);
op_DUP: sp[0] = sp[-1]; ++sp; NEXT(1);
op_DUP_X1: sp[0] = sp[-1]; sp[-1] = sp[-2]; sp[-2] = sp[0]; ++sp; NEXT(1);
op_DUP_X2: sp[0] = sp[-1]; sp[-1] = sp[-2]; sp[-2] = sp[-3]; sp[-3] = sp[0]; ++sp; NEXT(1);
op_DUP2: sp[0] = sp[-2]; sp[1] = sp[-1]; sp += 2; NEXT(1);
op_DUP2_X1: sp[1] = sp[-1]; sp[0] = sp[-2]; sp[-1] = sp[-3]; sp[-2] = sp[1]; sp[-3] = sp[0]; sp += 2; NEXT(1);
op_DUP2_X2: sp[1] = sp[-1]; sp[0] = sp[-2]; sp[-1] = sp[-3]; sp[-2] = sp[-4]; sp[-3] = sp[1]; sp[-4] = sp[0]; sp += 2; NEXT(1);
op_SWAP: x = sp[-1]; sp[-1] = sp[-2]; sp[-2] = x; NEXT(1);

#define INT2(name, expression) op_##name: { uint32_t a = sp[-2], b = sp[-1]; (void)a; (void)b; sp[-2] = (uint32_t)(expression); --sp; NEXT(1); }
    INT2(IADD, a + b) INT2(ISUB, a - b) INT2(IMUL, a * b) INT2(IAND, a & b) INT2(IOR, a | b) INT2(IXOR, a ^ b)
    INT2(ISHL, a << (b & 31)) INT2(ISHR, (int32_t)a >> (b & 31)) INT2(IUSHR, a >> (b & 31))
op_INEG: sp[-1] = 0u - sp[-1]; NEXT(1);
#define LONG2(name, expression) op_##name: { uint64_t a = get64(sp - 4), b = get64(sp - 2); set64(sp - 4, (uint64_t)(expression)); sp -= 2; NEXT(1); }
    LONG2(LADD, a + b) LONG2(LSUB, a - b) LONG2(LMUL, a * b) LONG2(LAND, a & b) LONG2(LOR, a | b) LONG2(LXOR, a ^ b)
#define FLOAT2(name, expression) op_##name: { float a = getf(sp - 2), b = getf(sp - 1); setf(sp - 2, expression); --sp; NEXT(1); }
    FLOAT2(FADD, a + b) FLOAT2(FSUB, a - b) FLOAT2(FMUL, a * b) FLOAT2(FDIV, a / b)

op_I2L: set64(sp - 1, (uint64_t)(int32_t)sp[-1]); ++sp; NEXT(1);
op_L2I: --sp; NEXT(1);
op_I2B: sp[-1] = (uint32_t)(int8_t)sp[-1]; NEXT(1);
op_I2C: sp[-1] = (uint16_t)sp[-1]; NEXT(1);
op_I2S: sp[-1] = (uint32_t)(int16_t)sp[-1]; NEXT(1);
#define NUMBER(name) op_##name:
#define FINISH() NEXT(1)
#include "numbers.inc"
#undef FINISH
#undef NUMBER

op_IFEQ: op_IFNULL: --sp; BRANCH(!*sp);
op_IFNE: op_IFNONNULL: --sp; BRANCH(*sp);
op_IFLT: --sp; BRANCH((int32_t)*sp < 0);
op_IFGE: --sp; BRANCH((int32_t)*sp >= 0);
op_IFGT: --sp; BRANCH((int32_t)*sp > 0);
op_IFLE: --sp; BRANCH((int32_t)*sp <= 0);
op_IF_ICMPEQ: op_IF_ACMPEQ: sp -= 2; BRANCH(sp[0] == sp[1]);
op_IF_ICMPNE: op_IF_ACMPNE: sp -= 2; BRANCH(sp[0] != sp[1]);
op_IF_ICMPLT: sp -= 2; BRANCH((int32_t)sp[0] < (int32_t)sp[1]);
op_IF_ICMPGE: sp -= 2; BRANCH((int32_t)sp[0] >= (int32_t)sp[1]);
op_IF_ICMPGT: sp -= 2; BRANCH((int32_t)sp[0] > (int32_t)sp[1]);
op_IF_ICMPLE: sp -= 2; BRANCH((int32_t)sp[0] <= (int32_t)sp[1]);
op_GOTO: JUMP_TO(U32(1));
op_TABLESWITCH:
    x = *--sp;
    r = U32(1);
    n = mem_r32(r + 4);
    if ((int32_t)x >= (int32_t)n && (int32_t)x <= (int32_t)mem_r32(r + 8)) r += 12 + 4 * (x - n);
    JUMP_TO(mem_r32(r));
op_LOOKUPSWITCH: {
    x = *--sp;
    r = U32(1);
    uint32_t low = 0, high = mem_r32(r + 4);
    while (low < high) {                            // the keys are sorted
        uint32_t middle = (low + high) / 2, key = mem_r32(r + 8 + 8 * middle);
        if (key == x) { r += 12 + 8 * middle; break; }
        if ((int32_t)key < (int32_t)x) low = middle + 1; else high = middle;
    }
    JUMP_TO(mem_r32(r));
}

op_RETURN_OBJECT:
    if (UNLIKELY(CLASS_GET(object_class(lp[0]), FLAGS) & CF_FINALIZER) && !(fp[FR_FLAGS] & FF_THREW)) {
        // Finalizer.register(this), then this instruction again. FF_THREW is free in this frame: it notes that this was done.
        static Ref finalizer, enlist;
        if (!finalizer) { finalizer = class_find(sym("java/lang/ref/Finalizer"), 0); if (!finalizer) vm_fatal("the class library has no Finalizer"); }
        SAVE();
        if (!class_ready(t, finalizer)) goto resume;
        if (!enlist) enlist = method_named(finalizer, "register", "(Ljava/lang/Object;)V");
        fp[FR_FLAGS] |= FF_THREW;
        frame_push(t, enlist, lp);
        goto resume;
    }
op_RETURN: x = 'V'; goto leave;
op_IRETURN: x = 'I'; --sp; goto leave;
op_LRETURN: x = 'J'; sp -= 2; goto leave;
op_ARETURN: x = 'L'; --sp;
leave: {
    uint32_t value[2] = {sp[0], x == 'J' ? sp[1] : 0}, flags = fp[FR_FLAGS], page = frame & ~(PAGE - 1u);
    if (UNLIKELY(fp[FR_SYNC])) {
        if (!lock_exit(t, fp[FR_SYNC])) { fp[FR_SYNC] = 0; sp += type_words((uint8_t)x); THROW("java/lang/IllegalMonitorStateException", NULL); }
        fp[FR_SYNC] = 0;
    }
    if (LIKELY(flags & FF_INVOKED && !t->overflow && (fp[FR_PREV] & ~(PAGE - 1u)) == page)) {      // the caller's frame is in the same page
        Ref back = fp[FR_PREV];
        fp -= (frame - back) / 4;
        frame_page = frame = t->frame = back;
        method = fp[FR_METHOD];
        cls = METHOD_GET(method, CLASS);
        code = METHOD_GET(method, CODE);
        lp = fp + FR_WORDS;
        sp = lp + fp[FR_LOCALS] + fp[FR_SP];
        if (x != 'V') *sp++ = value[0];
        if (x == 'J') *sp++ = value[1];
        PROBE(fp[FR_PC] + 4, false);
        r = code + 2 * (fp[FR_PC] + 4);
        if (r - code_page >= PAGE) { mem_unlock(code_page); code_page = r & ~(PAGE - 1u); code_host = mem_lock(code_page, false); }
        pc = (const uint16_t *)(code_host + (r - code_page));
        DISPATCH();
    }
    frame_pop(t);
    deliver(t, flags, (uint8_t)x, value);
    goto resume;
}

    // ---- fields ----
op_GETSTATIC: op_PUTSTATIC: {
    Ref f;
    SAVE();
    if (!resolve_field(t, cls, U(1), true, &f)) goto resume;
    Ref owner = FIELD_GET(f, CLASS), at = class_mirror(owner) + FIELD_GET(f, OFFSET);
    if (!class_ready(t, owner)) goto resume;
    bool get = (*pc & 255) == OP_GETSTATIC;
    uint32_t op;
    switch (X) {
    case 'J': case 'D': op = get ? OP_GETSTATIC_8 : OP_PUTSTATIC_8; break;
    case 'B': case 'Z': op = get ? OP_GETSTATIC_B : OP_PUTSTATIC_B; break;
    case 'C': op = get ? OP_GETSTATIC_C : OP_PUTSTATIC_C; break;
    case 'S': op = get ? OP_GETSTATIC_S : OP_PUTSTATIC_C; break;
    case 'I': case 'F': op = get ? OP_GETSTATIC_4 : OP_PUTSTATIC_4; break;
    default: op = get ? OP_GETSTATIC_4 : OP_PUTSTATIC_A; break;
    }
    if (CLASS_GET(owner, STATE) == S_READY) { PATCH32(op, at); DISPATCH(); }
    // The class is still being initialized by this thread: other threads must wait, so the instruction stays as it is.
    switch (op) {
    case OP_GETSTATIC_8: set64(sp, mem_r64(at)); sp += 2; break;
    case OP_GETSTATIC_B: *sp++ = (uint32_t)(int8_t)mem_r8(at); break;
    case OP_GETSTATIC_C: *sp++ = mem_r16(at); break;
    case OP_GETSTATIC_S: *sp++ = (uint32_t)(int16_t)mem_r16(at); break;
    case OP_GETSTATIC_4: *sp++ = mem_r32(at); break;
    case OP_PUTSTATIC_8: sp -= 2; mem_w64(at, get64(sp)); break;
    case OP_PUTSTATIC_B: mem_w8(at, (uint8_t)*--sp); break;
    case OP_PUTSTATIC_C: mem_w16(at, (uint16_t)*--sp); break;
    case OP_PUTSTATIC_4: mem_w32(at, *--sp); break;
    default: heap_store(at, 0, *--sp);
    }
    NEXT(4);
}
op_GETSTATIC_4: *sp++ = mem_r32(U32(2)); NEXT(4);
op_GETSTATIC_8: set64(sp, mem_r64(U32(2))); sp += 2; NEXT(4);
op_GETSTATIC_B: *sp++ = (uint32_t)(int8_t)mem_r8(U32(2)); NEXT(4);
op_GETSTATIC_C: *sp++ = mem_r16(U32(2)); NEXT(4);
op_GETSTATIC_S: *sp++ = (uint32_t)(int16_t)mem_r16(U32(2)); NEXT(4);
op_PUTSTATIC_4: mem_w32(U32(2), *--sp); NEXT(4);
op_PUTSTATIC_8: sp -= 2; mem_w64(U32(2), get64(sp)); NEXT(4);
op_PUTSTATIC_B: mem_w8(U32(2), (uint8_t)*--sp); NEXT(4);
op_PUTSTATIC_C: mem_w16(U32(2), (uint16_t)*--sp); NEXT(4);
op_PUTSTATIC_A: heap_store(U32(2), 0, *--sp); NEXT(4);

op_GETFIELD: op_PUTFIELD: {
    Ref f;
    SAVE();
    bool get = (*pc & 255) == OP_GETFIELD;
    if (!sp[get ? -1 : X == 'J' || X == 'D' ? -3 : -2]) goto null_pointer;
    if (!resolve_field(t, cls, U(1), false, &f)) goto resume;
    uint32_t op;
    switch (X) {
    case 'J': case 'D': op = get ? OP_GETFIELD_8 : OP_PUTFIELD_8; break;
    case 'B': case 'Z': op = get ? OP_GETFIELD_B : OP_PUTFIELD_B; break;
    case 'C': op = get ? OP_GETFIELD_C : OP_PUTFIELD_C; break;
    case 'S': op = get ? OP_GETFIELD_S : OP_PUTFIELD_C; break;
    case 'I': case 'F': op = get ? OP_GETFIELD_4 : OP_PUTFIELD_4; break;
    default: op = get ? OP_GETFIELD_4 : OP_PUTFIELD_A; break;
    }
    patch_code(method, code_page, pc, op, FIELD_GET(f, OFFSET), false);
    DISPATCH();
}
#define OBJECT(at) r = (at); if (UNLIKELY(!r)) goto null_pointer; r += U(2)
op_GETFIELD_4: OBJECT(sp[-1]); sp[-1] = mem_r32(r); NEXT(3);
op_GETFIELD_8: OBJECT(sp[-1]); set64(sp - 1, mem_r64(r)); ++sp; NEXT(3);
op_GETFIELD_B: OBJECT(sp[-1]); sp[-1] = (uint32_t)(int8_t)mem_r8(r); NEXT(3);
op_GETFIELD_C: OBJECT(sp[-1]); sp[-1] = mem_r16(r); NEXT(3);
op_GETFIELD_S: OBJECT(sp[-1]); sp[-1] = (uint32_t)(int16_t)mem_r16(r); NEXT(3);
op_PUTFIELD_4: OBJECT(sp[-2]); mem_w32(r, sp[-1]); sp -= 2; NEXT(3);
op_PUTFIELD_8: OBJECT(sp[-3]); mem_w64(r, get64(sp - 2)); sp -= 3; NEXT(3);
op_PUTFIELD_B: OBJECT(sp[-2]); mem_w8(r, (uint8_t)sp[-1]); sp -= 2; NEXT(3);
op_PUTFIELD_C: OBJECT(sp[-2]); mem_w16(r, (uint16_t)sp[-1]); sp -= 2; NEXT(3);
op_PUTFIELD_A: OBJECT(sp[-2]); heap_store(sp[-2], U(2), sp[-1]); sp -= 2; NEXT(3);

    // ---- calls ----
op_INVOKESTATIC:
    SAVE();
    if (!resolve_method(t, cls, U(1), true, &r)) goto resume;
    if (!class_ready(t, METHOD_GET(r, CLASS))) goto resume;
    if (CLASS_GET(METHOD_GET(r, CLASS), STATE) == S_READY) { PATCH32(OP_CALL_STATIC, r); DISPATCH(); }
    goto call;
op_INVOKESPECIAL:
    SAVE();
    if (!resolve_method(t, cls, U(1), false, &r)) goto resume;
    if (!(METHOD_GET(r, FLAGS) & MF_INIT) && !(METHOD_GET(r, ACCESS) & ACC_PRIVATE) && !(CLASS_GET(METHOD_GET(r, CLASS), ACCESS) & ACC_INTERFACE) && METHOD_GET(r, CLASS) != cls && class_is_sub(cls, METHOD_GET(r, CLASS)))
        r = method_find(CLASS_GET(cls, SUPER), METHOD_GET(r, NAME), METHOD_GET(r, DESC));     // super.x()
    PATCH32(OP_CALL_DIRECT, r);
    DISPATCH();
op_INVOKEVIRTUAL: op_INVOKEINTERFACE:
    SAVE();
    if (!resolve_method(t, cls, U(1), false, &r)) goto resume;
    if (METHOD_GET(r, ACCESS) & ACC_PRIVATE) PATCH32(OP_CALL_DIRECT, r);
    else if (METHOD_GET(r, VINDEX) == 0xffffffff || CLASS_GET(METHOD_GET(r, CLASS), ACCESS) & ACC_INTERFACE) PATCH32(OP_CALL_INTERFACE, r);
    else PATCH32(OP_CALL_VIRTUAL, METHOD_GET(r, VINDEX));
    DISPATCH();
op_INVOKEDYNAMIC:
    SAVE();
    if (!lambda_site(t, cls, U(1), &r)) goto resume;
    if (!class_ready(t, METHOD_GET(r, CLASS))) goto resume;
    PATCH32(OP_CALL_STATIC, r);
    DISPATCH();
op_LINK_INVOKE: op_LINK_DYNAMIC:
    SAVE();
    if (!handle_site(t, cls, U(1), (*pc & 255) == OP_LINK_DYNAMIC ? SITE_DYNAMIC : SITE_INVOKE, &r)) goto resume;
    PATCH32(OP_CALL_SITE, r);
    DISPATCH();
op_CALL_SITE:
    x = U32(2);
    n = X;
    if ((r = site_object(x))) { *sp++ = r; ++n; }
    r = site_method(x);
    goto call_n;
op_CALL_BASIC:
    if (UNLIKELY(!sp[-(int32_t)X])) goto null_pointer;
    r = handle_entry(sp[-(int32_t)X]);
    goto call;
op_LINK_TO:
    n = X - 1;
    if (UNLIKELY(!sp[-1])) goto null_pointer;
    r = member_target(sp[-1]);
    if (!(METHOD_GET(r, ACCESS) & ACC_STATIC) && UNLIKELY(!sp[-1 - (int32_t)n])) goto null_pointer;
    if (U32(2) == HC_SELECT && !(METHOD_GET(r, ACCESS) & ACC_PRIVATE)) {
        x = object_class(sp[-1 - (int32_t)n]);
        if (METHOD_GET(r, VINDEX) != 0xffffffff && !(CLASS_GET(METHOD_GET(r, CLASS), ACCESS) & ACC_INTERFACE)) r = mem_r32(CLASS_GET(x, VTABLE) + 4 * METHOD_GET(r, VINDEX));
        else { SAVE(); r = interface_target(t, x, r); if (!r) goto resume; }
    }
    --sp;
    goto call_n;
op_CALL_VIRTUAL:
    r = sp[-(int32_t)X];
    if (UNLIKELY(!r)) goto null_pointer;
    r = mem_r32(CLASS_GET(object_class(r), VTABLE) + 4 * U32(2));
    goto call;
op_CALL_INTERFACE:
    r = sp[-(int32_t)X];
    if (UNLIKELY(!r)) goto null_pointer;
    SAVE();
    r = interface_target(t, object_class(r), U32(2));
    if (!r) goto resume;
    goto call;
op_CALL_DIRECT:
    if (UNLIKELY(!sp[-(int32_t)X])) goto null_pointer;
    // fall through
op_CALL_STATIC:
    r = U32(2);
call:
    n = X;
call_n:
    fp[FR_PC] = PC();
    if (LIKELY((r & (PAGE - 1)) <= PAGE - 4 * M_WORDS)) {   // the usual case at once: frame_push_at and the way to DISPATCH, for a frame in the same page
        const uint32_t *m = mem_host(r, false);
        uint32_t at = (uint32_t)((uint8_t *)sp - (uint8_t *)fp), locals = m[M_LOCALS];
        if (LIKELY(m[M_FLAGS] & MF_REWRITTEN && !(m[M_ACCESS] & (ACC_NATIVE | ACC_ABSTRACT | ACC_SYNCHRONIZED)) && !m[M_NATIVE] && turn > 0
                && (frame & (PAGE - 1)) + at + 4 * (FR_WORDS + locals + m[M_STACK]) <= PAGE)) {
            --turn;
            cls = m[M_CLASS]; code = m[M_CODE]; method = r;
            fp[FR_SP] = (uint32_t)(sp - lp) - fp[FR_LOCALS] - n;
            const uint32_t *args = sp - n;
            fp = sp;
            lp = fp + FR_WORDS;
            for (x = n; x--;) lp[x] = args[x];
            fp[FR_PREV] = frame; fp[FR_METHOD] = r; fp[FR_PC] = 0; fp[FR_SP] = 0; fp[FR_SYNC] = 0; fp[FR_FLAGS] = FF_INVOKED; fp[FR_STEP] = 0; fp[FR_LOCALS] = locals;
            frame_page = frame = t->frame = frame + at;
            sp = lp + locals;
            PROBE(0, true);
            if (code - code_page >= PAGE) { mem_unlock(code_page); code_page = code & ~(PAGE - 1u); code_host = mem_lock(code_page, false); }
            pc = (const uint16_t *)(code_host + (code - code_page));
            DISPATCH();
        }
    }
    // While the arguments are copied and a StackOverflowError may be made, they still count as part of the stack.
    fp[FR_SP] = (uint32_t)(sp - lp) - fp[FR_LOCALS];
    if (frame_push_at(t, frame + (uint32_t)((uint8_t *)sp - (uint8_t *)fp), r, sp - n, FF_INVOKED)) fp[FR_SP] -= n;
    --turn;
    goto resume;

    // ---- objects ----
op_NEW:
    SAVE();
    if (!cp_class(t, cls, U(1), &r)) goto resume;
    if (CLASS_GET(r, ACCESS) & (ACC_ABSTRACT | ACC_INTERFACE)) {
        char name[512];
        sym_copy(CLASS_GET(r, NAME), name, sizeof name);
        THROW("java/lang/InstantiationError", dotted(name));
    }
    if (!class_ready(t, r)) goto resume;
    if (CLASS_GET(r, STATE) == S_READY) PATCH32(OP_NEW_OBJECT, r);
    goto create;
op_NEW_OBJECT:
    SAVE();
    r = U32(2);
create:
    r = heap_object(r);
    if (UNLIKELY(!r)) { throw_memory(t); goto resume; }
    *sp++ = r;
    NEXT(4);
op_NEWARRAY: {
    static const char letters[] = "ZCFDBSIJ";
    SAVE();
    if ((int32_t)sp[-1] < 0) THROW("java/lang/NegativeArraySizeException", NULL);
    r = heap_array(class_array_of(primitive_class[(int)letters[X - 4]]), sp[-1]);
    if (UNLIKELY(!r)) { throw_memory(t); goto resume; }
    sp[-1] = r;
    NEXT(1);
}
op_ANEWARRAY:
    SAVE();
    if (!cp_class(t, cls, U(1), &r)) goto resume;
    PATCH32(OP_NEW_REFS, class_array_of(r));
    // fall through
op_NEW_REFS:
    SAVE();
    if ((int32_t)sp[-1] < 0) THROW("java/lang/NegativeArraySizeException", NULL);
    r = heap_array(U32(2), sp[-1]);
    if (UNLIKELY(!r)) { throw_memory(t); goto resume; }
    sp[-1] = r;
    NEXT(4);
op_MULTIANEWARRAY:
    SAVE();
    if (!cp_class(t, cls, U(1), &r)) goto resume;
    n = X;
    if (!multi_array(t, r, sp - n, n, &r)) goto resume;
    sp -= n;
    *sp++ = r;
    NEXT(4);
op_ARRAYLENGTH:
    if (UNLIKELY(!sp[-1])) goto null_pointer;
    sp[-1] = array_length(sp[-1]);
    NEXT(1);
op_ATHROW:
    if (!sp[-1]) goto null_pointer;
    SAVE();
    throw_object(t, sp[-1]);
    goto resume;
op_CHECKCAST: op_INSTANCEOF:
    if (!sp[-1]) { if ((*pc & 255) == OP_INSTANCEOF) sp[-1] = 0; NEXT(4); }      // null needs no class
    SAVE();
    if (!cp_class(t, cls, U(1), &r)) goto resume;
    PATCH32((*pc & 255) == OP_CHECKCAST ? OP_CAST_TO : OP_IS_A, r);
    DISPATCH();
op_CAST_TO:
    if (sp[-1]) {
        r = object_class(sp[-1]);
        x = U32(2);
        if (r != x && !class_is_sub(r, x)) { SAVE(); class_cast(t, r, x); goto resume; }
    }
    NEXT(4);
op_IS_A: sp[-1] = is_instance(sp[-1], U32(2)); NEXT(4);
op_MONITORENTER:
    if (!sp[-1]) goto null_pointer;
    SAVE();
    if (!lock_enter(t, sp[-1])) goto resume;
    --sp;
    NEXT(1);
op_MONITOREXIT:
    if (!sp[-1]) goto null_pointer;
    if (!lock_exit(t, sp[-1])) THROW("java/lang/IllegalMonitorStateException", NULL);
    --sp;
    NEXT(1);

null_pointer: THROW("java/lang/NullPointerException", NULL);
by_zero: THROW("java/lang/ArithmeticException", "/ by zero");
out_of_bounds: {
    char text[16];
    snprintf(text, sizeof text, "%d", (int)x);
    THROW("java/lang/ArrayIndexOutOfBoundsException", text);
}
}
