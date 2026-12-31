// Java threads. The interpreter runs them in turn; they need no stacks in C.
#ifndef THREAD_H
#define THREAD_H
#include "heap.h"

typedef enum { T_FREE, T_READY, T_BLOCKED, T_WAITING, T_SLEEPING, T_PARKED } ThreadState;
typedef struct Thread {
    uint32_t id;                                // 1 to 511
    ThreadState state;
    Ref frame, stack, limit;                    // the newest frame; the stack's lowest address and its end
    Ref exception;                              // being thrown
    Ref java;                                   // its java.lang.Thread
    Ref lock;                                   // blocked on it, or waiting for its notification
    uint64_t until;                             // 0: no time limit
    uint32_t depth, order;                      // times the lock was held before wait(); who waits longest
    bool interrupted, notified, permit, daemon;
    bool shown;                                 // Thread.getState says that it waits
    bool reserve;                               // may use a little more than the heap's limit, to report that it is full
    bool overflow;                              // the spare part of the stack is in use to report the overflow
} Thread;
enum { THREADS = 512, STACK_BYTES = 512 * 1024, STACK_SPARE = 32 * 1024 };
extern Thread *threads[THREADS], *current;

// A frame: these words, then the local variables and the operand stack. A native method's frame has the
// arguments, then keep[4] (references), result[2] and raw[6].
// LOCALS: how many, set when an interpreted frame first runs.
enum { FR_PREV, FR_METHOD, FR_PC, FR_SP, FR_SYNC, FR_FLAGS, FR_STEP, FR_LOCALS, FR_WORDS };
enum { FF_NATIVE = 1, FF_LOCK = 2, FF_INVOKED = 4, FF_RESULT_REF = 8, FF_THREW = 16, FF_LEFT = 32 };     // LEFT: a native method that has thrown; it catches nothing more.
// LOCK: still to be taken; INVOKED: returning finishes the caller's call instruction
enum { NATIVE_KEEP = 4, NATIVE_RESULT = 2, NATIVE_RAW = 6, NATIVE_EXTRA = NATIVE_KEEP + NATIVE_RESULT + NATIVE_RAW };

Thread *thread_new(Ref java_thread);            // NULL when there are too many
void thread_end(Thread *);
// Pushes a frame for the method. False: the stack is full, and a StackOverflowError is on its way instead.
bool frame_push(Thread *, Ref method, const uint32_t *args);
bool frame_push_at(Thread *, Ref at, Ref method, const uint32_t *args, uint32_t flags);
void frame_pop(Thread *);
Ref  frame_end(Ref frame);

void thread_wait_until(Thread *, ThreadState, uint64_t nanos);      // 0: no limit; used with NAT_WAIT
void thread_show_state(Thread *);               // for Thread.getState (native_thread.c)
void thread_interrupt(Thread *);
bool threads_pick(void);                        // sets current; sleeps while all wait; false when only daemons are left waiting forever
Thread *thread_of(Ref java_thread);
bool lock_enter(Thread *, Ref object);          // false: the thread now waits, and has to try again
bool lock_exit(Thread *, Ref object);           // false: it does not hold the lock
bool lock_held(Thread *, Ref object);
uint32_t lock_release_all(Thread *, Ref object);                    // for wait(): returns how often it was held
void lock_restore(Thread *, Ref object, uint32_t depth);
void lock_notify(Ref object, bool all);
void lock_each_root(Ref (*visit)(Ref));
#endif
