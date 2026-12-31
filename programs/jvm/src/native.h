// Native methods. They run on the interpreter's C stack and must return to it; they never call Java themselves.
#ifndef NATIVE_H
#define NATIVE_H
#include "thread.h"

typedef enum {
    NAT_DONE,       // the result is in result[]
    NAT_THROW,      // after vm_throw or throw_object
    NAT_CALL,       // run the frame just pushed, then call this function again with step + 1 and its result in result[]
    NAT_WAIT        // the thread now waits; then call this function again with step + 1
} NativeResult;
typedef struct {
    Thread *thread;
    Ref method;
    uint32_t *args, *result;
    Ref *keep;                                  // four references that the collector sees and updates, as it does args
    uint32_t *raw;                              // six words that survive between steps
    uint32_t step;
    bool threw;                                 // methods with MF_CATCHES: the call threw result[0]
} NativeCall;
typedef NativeResult (*NativeFn)(NativeCall *);
typedef struct { const char *cls, *name, *desc; NativeFn run; bool catches; } NativeEntry;     // desc NULL: any. catches: also called after its call threw
void native_table(const NativeEntry *, uint32_t count);
uint32_t native_find(Ref cls, Ref name, Ref desc);          // 0: missing
NativeFn native_function(uint32_t index);
bool native_catches(uint32_t index);
NativeResult native_nothing(NativeCall *);                  // registerNatives and the like

static inline uint64_t arg64(const uint32_t *a) { return a[0] | (uint64_t)a[1] << 32; }
static inline NativeResult return_int(NativeCall *c, uint32_t v) { c->result[0] = v; return NAT_DONE; }
static inline NativeResult return_long(NativeCall *c, uint64_t v) { c->result[0] = (uint32_t)v; c->result[1] = (uint32_t)(v >> 32); return NAT_DONE; }

// throw.c. All of these return NAT_THROW or false for convenience.
NativeResult vm_throw(Thread *, const char *cls, const char *message);     // message may be NULL
NativeResult vm_throwf(Thread *, const char *cls, const char *format, ...) __attribute__((format(printf, 3, 4)));
NativeResult throw_with(Thread *, Ref cls_name, Ref message, Ref cause);
NativeResult throw_object(Thread *, Ref throwable);
NativeResult throw_memory(Thread *);
NativeResult throw_overflow(Thread *);                      // when not even the spare part of the stack is left
int32_t method_line(Ref method, uint32_t pc);               // -1: unknown, -2: native
NativeResult throw_load(Thread *, LoadResult);              // for a class that could not be loaded
void throw_start(void);
bool unwind(Thread *);                                      // to the frame that catches the exception

// Both return true when done. False: something was thrown, or a frame was pushed; run the thread, then repeat the instruction.
bool class_ready(Thread *, Ref cls);                        // initialized, or being initialized by this thread
bool class_resolve(Thread *, Ref name, uint32_t loader, Ref *out);
uint32_t loader_number(Ref java_loader);
Ref  loader_object(uint32_t number);
void loader_each_root(Ref (*visit)(Ref));

Ref helper_method(const char *name, const char *desc, NativeFn, uint32_t flags);   // a static native method of the VM itself
void interp_run(void);                                      // until no thread is left
void resolve_start(void);
void native_base_start(void);
void exceptions_start(void);
char *dotted(char *name);                                   // a/b to a.b, in place
#endif
