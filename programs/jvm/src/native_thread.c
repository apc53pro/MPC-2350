// java.lang.Thread, and waiting on objects.
#include "native.h"
#include "start.h"
#include "plat.h"
#include <stdio.h>

static Ref runner;
static uint32_t field_eetop, field_status, field_daemon, field_priority;
static uint32_t others;                             // running threads that are no daemons, the first one aside
static Thread *waiting_for_others;

enum { ALIVE = 1, TERMINATED = 2, RUNNABLE = 4, WAITS = 0x80, INDEFINITELY = 0x10, TIMED = 0x20, BLOCKED = 0x400 };
void thread_show_state(Thread *t) {
    if (!t->java || !field_status) return;
    uint32_t v = ALIVE;
    switch (t->state) {
    case T_BLOCKED: v |= BLOCKED; break;
    case T_WAITING: case T_PARKED: v |= WAITS | (t->until ? TIMED : INDEFINITELY); break;
    case T_SLEEPING: v |= WAITS | TIMED; break;
    default: v |= RUNNABLE;
    }
    mem_w32(t->java + field_status, v);
}
void threads_start(void) {
    field_eetop = field_offset(known[K_THREAD], "eetop", "J");
    field_status = field_offset(known[K_THREAD], "threadStatus", "I");
    field_daemon = field_offset(known[K_THREAD], "daemon", "Z");
    field_priority = field_offset(known[K_THREAD], "priority", "I");
}
void thread_attach(Thread *t, Ref java) {           // also before the thread's constructor has run
    t->java = java;
    mem_w32(java + field_eetop, t->id); mem_w32(java + field_eetop + 4, 0);
    if (!mem_r32(java + field_priority)) mem_w32(java + field_priority, 5);
    thread_show_state(t);
}
void thread_detach(Thread *t) {
    mem_w32(t->java + field_eetop, 0);
    mem_w32(t->java + field_status, TERMINATED);
    lock_notify(t->java, true);                     // Thread.join waits for this
    if (!t->daemon && --others == 0 && waiting_for_others) { waiting_for_others->state = T_READY; waiting_for_others = NULL; }
}
void thread_count(void) { ++others; }
bool threads_wait_for_others(Thread *t) {
    if (!others) return false;
    waiting_for_others = t;
    thread_wait_until(t, T_PARKED, 0);
    return true;
}

void uncaught_failure(Thread *t, Ref e) {
    char cls[300], name[300] = "?", line[700];
    Ref s = mem_r32(t->java + field_offset(known[K_THREAD], "name", "Ljava/lang/String;"));
    sym_copy(CLASS_GET(object_class(e), NAME), cls, sizeof cls);
    if (s) string_utf8(s, name, sizeof name);
    plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "\nException: %s thrown from the UncaughtExceptionHandler in thread \"%s\"\n", dotted(cls), name));
}
static NativeResult run_steps(NativeCall *c) {      // run(thread): the first frame of every thread but the main one
    Ref java = c->args[0];
    uint32_t args[2] = {java, c->threw ? c->result[0] : 0};
    if (c->threw && c->raw[0] == 1) {
        c->raw[0] = 2;
        frame_push(c->thread, method_named(known[K_THREAD], "dispatchUncaughtException", "(Ljava/lang/Throwable;)V"), args);
        return NAT_CALL;
    }
    if (c->threw && c->raw[0] == 2) uncaught_failure(c->thread, c->result[0]);
    if (c->raw[0] == 0) {
        c->raw[0] = 1;
        frame_push(c->thread, method_select(object_class(java), method_named(known[K_THREAD], "run", "()V")), args);
        return NAT_CALL;
    }
    if (c->raw[0] < 3) {
        c->raw[0] = 3;
        frame_push(c->thread, method_named(known[K_THREAD], "exit", "()V"), args);
        return NAT_CALL;
    }
    thread_detach(c->thread);
    return NAT_DONE;
}
static NativeResult start0(NativeCall *c) {
    Ref java = c->args[0];
    if (thread_of(java) || mem_r32(java + field_status)) return vm_throw(c->thread, "java/lang/IllegalThreadStateException", NULL);
    Thread *t = thread_new(java);
    if (!t) return vm_throw(c->thread, "java/lang/OutOfMemoryError", "unable to create new native thread");
    t->daemon = mem_r8(java + field_daemon);
    if (!t->daemon) thread_count();
    thread_attach(t, java);
    uint32_t args[1] = {java};
    frame_push(t, runner, args);
    return NAT_DONE;
}
static NativeResult current_thread(NativeCall *c) { return return_int(c, c->thread->java); }
static NativeResult yield(NativeCall *c) {
    if (c->step) return NAT_DONE;
    thread_wait_until(c->thread, T_SLEEPING, 1);    // a moment long past
    return NAT_WAIT;
}
static NativeResult interrupted(NativeCall *c) { c->thread->interrupted = false; return vm_throw(c->thread, "java/lang/InterruptedException", NULL); }
static uint64_t millis(uint64_t ms) { return ms > UINT64_MAX / 1000000 ? UINT64_MAX : ms * 1000000; }
static NativeResult sleep(NativeCall *c) {
    int64_t ms = (int64_t)arg64(c->args);
    if (ms < 0) return vm_throw(c->thread, "java/lang/IllegalArgumentException", "timeout value is negative");
    if (c->thread->interrupted) return throw_with(c->thread, sym("java/lang/InterruptedException"), (c->thread->interrupted = false, string_new("sleep interrupted")), 0);
    if (c->step) return NAT_DONE;
    thread_wait_until(c->thread, T_SLEEPING, vm_deadline(millis((uint64_t)ms)));
    return NAT_WAIT;
}
static NativeResult is_interrupted(NativeCall *c) {
    Thread *t = thread_of(c->args[0]);
    c->result[0] = t && t->interrupted;
    if (t && c->args[1]) t->interrupted = false;
    return NAT_DONE;
}
static NativeResult interrupt0(NativeCall *c) { Thread *t = thread_of(c->args[0]); if (t) thread_interrupt(t); return NAT_DONE; }
static NativeResult is_alive(NativeCall *c) { return return_int(c, thread_of(c->args[0]) != NULL); }
static NativeResult holds_lock(NativeCall *c) { return c->args[0] ? return_int(c, lock_held(c->thread, c->args[0])) : vm_throw(c->thread, "java/lang/NullPointerException", NULL); }
static NativeResult all_threads(NativeCall *c) {
    uint32_t n = 0;
    for (uint32_t i = 1; i < THREADS; ++i) if (threads[i] && threads[i]->java) ++n;
    if (!(c->keep[0] = heap_array(class_array_of(known[K_THREAD]), n))) return throw_memory(c->thread);
    n = 0;
    for (uint32_t i = 1; i < THREADS; ++i) if (threads[i] && threads[i]->java) heap_store(c->keep[0], 12 + 4 * n++, threads[i]->java);
    return return_int(c, c->keep[0]);
}

static NativeResult object_wait(NativeCall *c) {    // raw[0]: how often the lock was held; raw[1]: how the waiting ended
    Thread *t = c->thread;
    Ref o = c->args[0];
    if (c->step == 0) {
        int64_t ms = (int64_t)arg64(c->args + 1);
        if (ms < 0) return vm_throw(t, "java/lang/IllegalArgumentException", "timeout value is negative");
        if (!lock_held(t, o)) return vm_throw(t, "java/lang/IllegalMonitorStateException", NULL);
        if (t->interrupted) return interrupted(c);
        t->notified = false;
        t->lock = o;
        thread_wait_until(t, T_WAITING, ms ? vm_deadline(millis((uint64_t)ms)) : 0);
        c->raw[0] = lock_release_all(t, o);
        return NAT_WAIT;
    }
    if (c->step == 1) c->raw[1] = t->interrupted && !t->notified;
    if (!lock_enter(t, o)) return NAT_WAIT;
    lock_restore(t, o, c->raw[0]);
    return c->raw[1] ? interrupted(c) : NAT_DONE;
}
static NativeResult notify(NativeCall *c) {
    if (!lock_held(c->thread, c->args[0])) return vm_throw(c->thread, "java/lang/IllegalMonitorStateException", NULL);
    lock_notify(c->args[0], sym_is(METHOD_GET(c->method, NAME), "notifyAll"));
    return NAT_DONE;
}
static NativeResult park(NativeCall *c) {           // Unsafe.park(absolute, time)
    Thread *t = c->thread;
    int64_t time = (int64_t)arg64(c->args + 2);
    if (c->step || t->permit || t->interrupted) { t->permit = false; return NAT_DONE; }
    uint64_t until = 0;
    if (c->args[1]) { int64_t left = time - vm_millis(); if (left <= 0) return NAT_DONE; until = vm_deadline(millis((uint64_t)left)); }
    else if (time) until = vm_deadline((uint64_t)time);
    thread_wait_until(t, T_PARKED, until);
    return NAT_WAIT;
}
static NativeResult unpark(NativeCall *c) {
    Thread *t = c->args[1] ? thread_of(c->args[1]) : NULL;
    if (!t) return NAT_DONE;
    if (t->state == T_PARKED && t != waiting_for_others) t->state = T_READY;
    t->permit = true;
    return NAT_DONE;
}
static const NativeEntry table[] = {
    {"java/lang/Thread", "currentThread", NULL, current_thread}, {"java/lang/Thread", "start0", NULL, start0}, {"java/lang/Thread", "yield", NULL, yield},
    {"java/lang/Thread", "sleep", "(J)V", sleep}, {"java/lang/Thread", "isInterrupted", "(Z)Z", is_interrupted}, {"java/lang/Thread", "interrupt0", NULL, interrupt0},
    {"java/lang/Thread", "isAlive", NULL, is_alive}, {"java/lang/Thread", "holdsLock", NULL, holds_lock}, {"java/lang/Thread", "getThreads", NULL, all_threads},
    {"java/lang/Thread", "setPriority0", NULL, native_nothing}, {"java/lang/Thread", "setNativeName", NULL, native_nothing},
    {"java/lang/Object", "wait", "(J)V", object_wait}, {"java/lang/Object", "notify", NULL, notify}, {"java/lang/Object", "notifyAll", NULL, notify},
    {"sun/misc/Unsafe", "park", NULL, park}, {"sun/misc/Unsafe", "unpark", NULL, unpark},
};
void native_thread_start(void) {
    native_table(table, sizeof table / sizeof *table);
    runner = helper_method("run", "(Ljava/lang/Object;)V", run_steps, MF_HIDDEN | MF_CATCHES);
}
