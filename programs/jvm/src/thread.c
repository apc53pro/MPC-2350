#include "native.h"
#include "ops.h"
#include "plat.h"
#include "start.h"

Thread *threads[THREADS], *current;
static uint32_t wait_order, thread_field;

// ---- locks ----
// In an object's flags word: bit 0 some thread waits for the lock or in wait(), bits 1-5 how often more than once
// it is held, bits 6-14 the holder, then the hash. Deeper nesting is counted in a small table.
enum { CONTENDED = 1, DEPTH_ONE = 2, DEPTH_ALL = 62, HOLDER_ONE = 64, HOLDER_ALL = 511 * 64, DEEP = 256 };
static struct { Ref object; uint32_t extra; } deep[DEEP];

static uint32_t *extra_depth(Ref o, bool make) {
    int empty = -1;
    for (int i = 0; i < DEEP; ++i) { if (deep[i].object == o) return &deep[i].extra; if (!deep[i].object && empty < 0) empty = i; }
    if (!make) return NULL;
    if (empty < 0) vm_fatal("too many locks are held more than 32 times");
    deep[empty].object = o;
    deep[empty].extra = 0;
    return &deep[empty].extra;
}
bool lock_enter(Thread *t, Ref o) {
    uint32_t *w = mem_host(o + OBJ_FLAGS, true), holder = *w & HOLDER_ALL;
    if (!holder) { *w |= t->id * HOLDER_ONE; return true; }
    if (holder == t->id * HOLDER_ONE) {
        if ((*w & DEPTH_ALL) == DEPTH_ALL) ++*extra_depth(o, true); else *w += DEPTH_ONE;
        return true;
    }
    *w |= CONTENDED;
    t->lock = o;
    thread_wait_until(t, T_BLOCKED, 0);
    return false;
}
static void lock_free(Ref o) {
    uint32_t w = mem_r32(o + OBJ_FLAGS);
    mem_w32(o + OBJ_FLAGS, w & ~(uint32_t)(HOLDER_ALL | DEPTH_ALL | CONTENDED));
    if (!(w & CONTENDED)) return;
    bool waits = false;
    for (uint32_t i = 1; i < THREADS; ++i) {
        Thread *t = threads[i];
        if (!t || t->lock != o) continue;
        if (t->state == T_BLOCKED) { t->state = T_READY; t->lock = 0; }
        else if (t->state == T_WAITING) waits = true;
    }
    if (waits) mem_w32(o + OBJ_FLAGS, mem_r32(o + OBJ_FLAGS) | CONTENDED);
}
bool lock_held(Thread *t, Ref o) { return (mem_r32(o + OBJ_FLAGS) & HOLDER_ALL) == t->id * HOLDER_ONE; }
bool lock_exit(Thread *t, Ref o) {
    uint32_t *w = mem_host(o + OBJ_FLAGS, true);
    if ((*w & HOLDER_ALL) != t->id * HOLDER_ONE) return false;
    if (!(*w & DEPTH_ALL)) { lock_free(o); return true; }
    uint32_t *e = (*w & DEPTH_ALL) == DEPTH_ALL ? extra_depth(o, false) : NULL;
    if (e && *e) { if (!--*e) for (int i = 0; i < DEEP; ++i) if (deep[i].object == o) deep[i].object = 0; }
    else *w -= DEPTH_ONE;
    return true;
}
uint32_t lock_release_all(Thread *t, Ref o) {
    uint32_t n = 1;
    while (mem_r32(o + OBJ_FLAGS) & DEPTH_ALL) { lock_exit(t, o); ++n; }
    mem_w32(o + OBJ_FLAGS, mem_r32(o + OBJ_FLAGS) | CONTENDED);
    lock_free(o);
    return n;
}
void lock_restore(Thread *t, Ref o, uint32_t depth) { while (--depth) lock_enter(t, o); }
void lock_notify(Ref o, bool all) {
    for (;;) {
        Thread *first = NULL;
        for (uint32_t i = 1; i < THREADS; ++i) { Thread *t = threads[i]; if (t && t->state == T_WAITING && t->lock == o && (!first || (int32_t)(t->order - first->order) < 0)) first = t; }
        if (!first) return;
        first->notified = true;
        first->state = T_READY;
        first->lock = 0;
        if (!all) return;
    }
}
void lock_each_root(Ref (*visit)(Ref)) { for (int i = 0; i < DEEP; ++i) if (deep[i].object) deep[i].object = visit(deep[i].object); }

// ---- threads ----

Thread *thread_new(Ref java) {
    for (uint32_t i = 1; i < THREADS; ++i) {
        if (threads[i] && threads[i]->state != T_FREE) continue;
        if (!threads[i]) threads[i] = plat_ram(sizeof(Thread));
        Ref stack = STACK_AT + i * STACK_BYTES;
        *threads[i] = (Thread){.id = i, .state = T_READY, .java = java, .stack = stack, .limit = stack + STACK_BYTES - STACK_SPARE};
        return threads[i];
    }
    return NULL;
}
void thread_end(Thread *t) { mem_drop(t->stack, STACK_BYTES / PAGE); *t = (Thread){.id = t->id}; }
Thread *thread_of(Ref java) {
    if (!thread_field) thread_field = field_offset(known[K_THREAD], "eetop", "J");
    uint32_t id = mem_r32(java + thread_field);
    return id && id < THREADS && threads[id] && threads[id]->state != T_FREE && threads[id]->java == java ? threads[id] : NULL;
}
void thread_wait_until(Thread *t, ThreadState state, uint64_t nanos) { t->state = state; t->until = nanos; t->order = ++wait_order; t->shown = true; thread_show_state(t); }
void thread_interrupt(Thread *t) {
    t->interrupted = true;
    if (t->state == T_SLEEPING || t->state == T_WAITING || t->state == T_PARKED) { t->state = T_READY; t->lock = 0; }
}

static void references_waiting(void) {
    gc_references_waiting = false;
    Ref lock = mem_r32(class_mirror(known[K_REFERENCE]) + field_offset(known[K_REFERENCE], "lock", "Ljava/lang/ref/Reference$Lock;"));
    if (lock) lock_notify(lock, true);
}
bool threads_pick(void) {
    static uint32_t last;
    if (gc_references_waiting) references_waiting();
    for (;;) {
        uint64_t now = 0, first = 0;
        Thread *found = NULL;
        bool any = false;
        for (uint32_t k = 1; k <= THREADS; ++k) {
            Thread *t = threads[(last + k) % THREADS];
            if (!t || t->state == T_FREE) continue;
            any = true;
            if (t->state != T_READY && t->until) {
                if (!now) now = vm_nanos();
                if (t->until <= now) { t->state = T_READY; t->lock = 0; }
                else if (!first || t->until < first) first = t->until;
            }
            if (t->state == T_READY && !found) found = t;
        }
        if (found) { last = found->id; current = found; if (found->shown) { found->shown = false; thread_show_state(found); } return true; }
        if (!any) return false;
        if (!first) vm_fatal("all threads wait for each other");
        vm_wait(first);
    }
}

// ---- frames ----

Ref frame_end(Ref f) {
    uint32_t head[FR_WORDS];
    mem_read(f, head, sizeof head);
    if (head[FR_FLAGS] & FF_NATIVE) return f + 4 * (FR_WORDS + METHOD_GET(head[FR_METHOD], ARGS) + NATIVE_EXTRA);
    return f + 4 * (FR_WORDS + METHOD_GET(head[FR_METHOD], LOCALS) + head[FR_SP]);
}
VM_HOT bool frame_push_at(Thread *t, Ref at, Ref m, const uint32_t *args, uint32_t flags) {
    uint32_t access = METHOD_GET(m, ACCESS), n = METHOD_GET(m, ARGS), words = FR_WORDS;
    if (access & ACC_NATIVE || METHOD_GET(m, NATIVE)) { flags |= FF_NATIVE; words += n + NATIVE_EXTRA; }
    else if (access & ACC_ABSTRACT) {
        vm_throwf(t, "java/lang/AbstractMethodError", "%s.%s%s", dotted((char *)sym_text(CLASS_GET(METHOD_GET(m, CLASS), NAME))), sym_text(METHOD_GET(m, NAME)), sym_text(METHOD_GET(m, DESC)));
        return false;
    } else { rewrite_method(m); words += METHOD_GET(m, LOCALS) + METHOD_GET(m, STACK); }
    if (words > FRAME_WORDS) { vm_throw(t, "java/lang/InternalError", "frame too large"); return false; }
    if ((at & (PAGE - 1)) + 4 * words > PAGE) at = (at + PAGE - 1) & ~(PAGE - 1u);
    if (at + 4 * words > t->limit) {
        if (t->overflow) { throw_overflow(t); return false; }
        t->overflow = true;
        t->limit += STACK_SPARE;
        vm_throw(t, "java/lang/StackOverflowError", NULL);
        return false;
    }
    uint32_t *f = mem_host(at, true);
    memcpy(f + FR_WORDS, args, 4 * n);
    if (flags & FF_NATIVE) memset(f + FR_WORDS + n, 0, 4 * NATIVE_EXTRA);
    f[FR_PREV] = t->frame; f[FR_METHOD] = m; f[FR_PC] = 0; f[FR_SP] = 0; f[FR_SYNC] = 0; f[FR_FLAGS] = flags; f[FR_STEP] = 0;
    t->frame = at;
    if (access & ACC_SYNCHRONIZED) {
        Ref o = access & ACC_STATIC ? class_mirror(METHOD_GET(m, CLASS)) : args[0];
        mem_w32(at + 4 * FR_SYNC, o);
        mem_w32(at + 4 * FR_FLAGS, flags | FF_LOCK);
    }
    return true;
}
VM_HOT bool frame_push(Thread *t, Ref m, const uint32_t *args) { return frame_push_at(t, t->frame ? frame_end(t->frame) : t->stack, m, args, 0); }
VM_HOT void frame_pop(Thread *t) {
    Ref f = t->frame, o = mem_r32(f + 4 * FR_SYNC);
    if (o && !(mem_r32(f + 4 * FR_FLAGS) & FF_LOCK)) lock_exit(t, o);
    t->frame = mem_r32(f + 4 * FR_PREV);
    if (t->overflow && t->frame < t->limit - STACK_SPARE - PAGE) { t->overflow = false; t->limit -= STACK_SPARE; }
}
