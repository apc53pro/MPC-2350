// Exceptions: making them, finding who catches them, and stack traces.
#include "native.h"
#include <stdarg.h>
#include <stdio.h>

static Ref thrower;
static uint32_t field_backtrace, field_cause;
static Ref spare_memory, spare_overflow;    // errors made at the start, for when nothing can be made any more

char *dotted(char *s) { for (char *p = s; *p; ++p) if (*p == '/') *p = '.'; return s; }

// throw(class name, message, cause): makes the exception, runs its constructor, throws it.
static NativeResult throw_steps(NativeCall *c) {
    Ref name = c->args[0], cls;
    if (c->raw[0] == 2) {
        if (c->args[1] && c->args[2]) heap_store(c->keep[0], field_cause, c->args[2]);     // after the constructor, which sets it too
        return throw_object(c->thread, c->keep[0]);
    }
    if (class_load(name, 0, &cls)) vm_fatal("the class library has no %s: %s", sym_text(name), load_detail);
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    Ref o = heap_object(cls);
    if (!o) return throw_memory(c->thread);
    c->keep[0] = o;
    c->raw[0] = 2;
    uint32_t args[2] = {o, c->args[1]};
    const char *desc = c->args[1] ? "(Ljava/lang/String;)V" : "()V";
    if (!c->args[1] && c->args[2]) {
        desc = "(Ljava/lang/Throwable;)V";
        if (!method_declared(cls, sym("<init>"), sym(desc))) desc = "(Ljava/lang/Exception;)V";
        args[1] = c->args[2];
    }
    Ref init = method_declared(cls, sym("<init>"), sym(desc));
    if (!init) vm_fatal("%s has no constructor %s", sym_text(name), desc);
    frame_push(c->thread, init, args);
    return NAT_CALL;
}
void throw_start(void) {
    thrower = helper_method("throw", "(ILjava/lang/Object;Ljava/lang/Object;)V", throw_steps, MF_HIDDEN);
    field_backtrace = field_offset(known[K_THROWABLE], "backtrace", "Ljava/lang/Object;");
    field_cause = field_offset(known[K_THROWABLE], "cause", "Ljava/lang/Throwable;");
    gc_root(&spare_memory);
    gc_root(&spare_overflow);
    spare_memory = heap_object_old(class_find(sym("java/lang/OutOfMemoryError"), 0), 0);
    spare_overflow = heap_object_old(class_find(sym("java/lang/StackOverflowError"), 0), 0);
    heap_store(spare_memory, field_offset(known[K_THROWABLE], "detailMessage", "Ljava/lang/String;"), string_constant(sym("Java heap space")));
}
NativeResult throw_object(Thread *t, Ref e) { t->exception = e; return NAT_THROW; }
NativeResult throw_with(Thread *t, Ref name, Ref message, Ref cause) {
    uint32_t args[3] = {name, message, cause};
    frame_push(t, thrower, args);
    return NAT_THROW;
}
NativeResult vm_throw(Thread *t, const char *cls, const char *message) { return throw_with(t, sym(cls), message ? string_new(message) : 0, 0); }
NativeResult vm_throwf(Thread *t, const char *cls, const char *format, ...) {
    char text[1200];
    va_list a;
    va_start(a, format);
    vsnprintf(text, sizeof text, format, a);
    va_end(a);
    return vm_throw(t, cls, text);
}
static NativeResult throw_bare(Thread *t, Ref e) {      // no constructor ran, and there is no trace
    heap_store(e, field_cause, e);
    Ref f = field_find(known[K_THROWABLE], sym("UNASSIGNED_STACK"), sym("[Ljava/lang/StackTraceElement;"));
    heap_store(e, field_offset(known[K_THROWABLE], "stackTrace", "[Ljava/lang/StackTraceElement;"), mem_r32(class_mirror(known[K_THROWABLE]) + FIELD_GET(f, OFFSET)));
    return throw_object(t, e);
}
NativeResult throw_memory(Thread *t) {
    if (t->reserve) return throw_bare(t, spare_memory);
    t->reserve = true;                      // until the frame that makes the error is gone (unwind)
    return vm_throw(t, "java/lang/OutOfMemoryError", "Java heap space");
}
NativeResult throw_load(Thread *t, LoadResult r) {
    static const char *const names[] = {[LOAD_MISSING] = "NoClassDefFoundError", [LOAD_FORMAT] = "ClassFormatError", [LOAD_VERSION] = "UnsupportedClassVersionError", [LOAD_NAME] = "NoClassDefFoundError",
        [LOAD_CIRCULAR] = "ClassCircularityError", [LOAD_CHANGED] = "IncompatibleClassChangeError", [LOAD_TWICE] = "LinkageError", [LOAD_ASK] = "InternalError", [LOAD_BIG] = "InternalError", [LOAD_DEEP] = "StackOverflowError"};
    char name[80] = "java/lang/", detail[sizeof load_detail];
    strcat(name, names[r]);
    strcpy(detail, load_detail);
    return vm_throw(t, name, detail);
}

// The stack is full even with its spare part. No constructor can run, so the error is made by hand, without a trace.
NativeResult throw_overflow(Thread *t) {
    Ref cls = class_find(sym("java/lang/StackOverflowError"), 0), e = heap_object(cls);
    return throw_bare(t, e ? e : spare_overflow);
}

// ---- who catches it ----

static bool catches(Ref in, uint32_t cp, Ref cls) {
    if (!cp) return true;
    Ref resolved = mem_r32(cp_slot(in, cp));
    if (resolved) return class_is_sub(cls, resolved);
    // A class that was never loaded cannot be a superclass, so the name decides.
    Ref name = cp_value(in, cp);
    for (; cls; cls = CLASS_GET(cls, SUPER)) if (CLASS_GET(cls, NAME) == name) return true;
    return false;
}
bool unwind(Thread *t) {
    while (t->frame) {
        Ref f = t->frame, m = mem_r32(f + 4 * FR_METHOD), cls = object_class(t->exception);
        uint32_t flags = mem_r32(f + 4 * FR_FLAGS);
        if (flags & FF_NATIVE) {
            if (METHOD_GET(m, FLAGS) & MF_CATCHES && !(flags & (FF_LOCK | FF_LEFT))) {
                mem_w32(f + 4 * (FR_WORDS + METHOD_GET(m, ARGS) + NATIVE_KEEP), t->exception);
                mem_w32(f + 4 * FR_FLAGS, flags | FF_RESULT_REF | FF_THREW);
                t->exception = 0;
                return true;
            }
        } else if (!(flags & FF_LOCK)) {
            uint32_t pc = mem_r32(f + 4 * FR_PC), in = METHOD_GET(m, CLASS);
            Ref e = METHOD_GET(m, EXC);
            for (uint32_t n = METHOD_GET(m, EXC_COUNT); n--; e += 16) {
                uint32_t row[4];
                mem_read(e, row, 16);
                if (pc < row[0] || pc >= row[1] || !catches(in, row[3], cls)) continue;
                mem_w32(f + 4 * FR_PC, row[2]);
                mem_w32(f + 4 * FR_SP, 1);
                mem_w32(f + 4 * (FR_WORDS + METHOD_GET(m, LOCALS)), t->exception);
                t->exception = 0;
                return true;
            }
        }
        if (m == thrower) t->reserve = false;
        frame_pop(t);
    }
    return false;
}

// ---- stack traces: Throwable.backtrace is an int[] of methods and places ----

// Of the frames from f on. error: the class of an error that is just being made, whose constructors do not count; or 0. 0: no memory
static Ref trace_from(Ref first, Ref error) {
    Ref ints = class_array_of(primitive_class['I']);
    enum { MOST = 1024 };
    uint32_t n = 0;
    Ref a = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) { a = heap_array(ints, 2 * n); if (!a) return 0; }
        n = 0;
        bool top = error != 0;
        for (Ref f = first; f && n < MOST; f = mem_r32(f + 4 * FR_PREV)) {
            Ref m = mem_r32(f + 4 * FR_METHOD);
            uint32_t flags = METHOD_GET(m, FLAGS);
            if (flags & MF_HIDDEN) continue;
            if (top) {
                if (sym_is(METHOD_GET(m, NAME), "fillInStackTrace") || (flags & MF_INIT && class_is_sub(error, METHOD_GET(m, CLASS)))) continue;
                top = false;
            }
            if (pass) { mem_w32(a + 12 + 8 * n, m); mem_w32(a + 16 + 8 * n, mem_r32(f + 4 * FR_PC)); }
            ++n;
        }
    }
    return a;
}
static NativeResult fill_in(NativeCall *c) {
    Ref a = trace_from(c->thread->frame, object_class(c->args[0]));
    if (!a) return throw_memory(c->thread);
    heap_store(c->args[0], field_backtrace, a);
    return return_int(c, c->args[0]);
}
static NativeResult trace_depth(NativeCall *c) { Ref a = mem_r32(c->args[0] + field_backtrace); return return_int(c, a ? array_length(a) / 2 : 0); }

int32_t method_line(Ref m, uint32_t pc) {
    if (METHOD_GET(m, ACCESS) & ACC_NATIVE) return -2;
    int32_t line = -1;
    uint32_t best = 0;
    Ref p = METHOD_GET(m, LINES);
    for (uint32_t n = METHOD_GET(m, LINE_COUNT); n--; p += 4) { uint32_t w = mem_r32(p), at = w & 0xffff; if (at <= pc && (line < 0 || at >= best)) { best = at; line = (int32_t)(w >> 16); } }
    return line;
}
static bool make_element(NativeCall *c, Ref a, uint32_t i) {        // in keep[0]
    Ref cls = class_find(sym("java/lang/StackTraceElement"), 0);
    Ref m = mem_r32(a + 12 + 8 * i), owner = METHOD_GET(m, CLASS), s;
    uint32_t pc = mem_r32(a + 16 + 8 * i);
    if (!(c->keep[0] = heap_object(cls))) return false;
    char name[512];
    sym_copy(CLASS_GET(owner, NAME), name, sizeof name);
    if (!(s = string_new(dotted(name)))) return false;
    s = string_intern(s);
    heap_store(c->keep[0], field_offset(cls, "declaringClass", "Ljava/lang/String;"), s);
    if (!(s = string_constant(METHOD_GET(m, NAME)))) return false;
    heap_store(c->keep[0], field_offset(cls, "methodName", "Ljava/lang/String;"), s);
    if (CLASS_GET(owner, SOURCE)) {
        if (!(s = string_constant(CLASS_GET(owner, SOURCE)))) return false;
        heap_store(c->keep[0], field_offset(cls, "fileName", "Ljava/lang/String;"), s);
    }
    mem_w32(c->keep[0] + field_offset(cls, "lineNumber", "I"), (uint32_t)method_line(m, pc));
    return true;
}
static NativeResult trace_element(NativeCall *c) {
    Ref a = mem_r32(c->args[0] + field_backtrace);
    uint32_t i = c->args[1];
    if (!a || i >= array_length(a) / 2) return vm_throw(c->thread, "java/lang/IndexOutOfBoundsException", NULL);
    return make_element(c, a, i) ? return_int(c, c->keep[0]) : throw_memory(c->thread);
}
static NativeResult dump_threads(NativeCall *c) {       // Thread[] to StackTraceElement[][]
    Ref row = class_array_of(class_find(sym("java/lang/StackTraceElement"), 0));
    uint32_t n = array_length(c->args[0]);
    if (!(c->keep[1] = heap_array(class_array_of(row), n))) return throw_memory(c->thread);
    for (uint32_t k = 0; k < n; ++k) {
        Ref o = mem_r32(c->args[0] + 12 + 4 * k);
        Thread *t = o ? thread_of(o) : NULL;
        if (!t) continue;                               // not started or ended: null
        if (!(c->keep[2] = trace_from(t->frame, 0)) || !(c->keep[3] = heap_array(row, array_length(c->keep[2]) / 2))) return throw_memory(c->thread);
        heap_store(c->keep[1], 12 + 4 * k, c->keep[3]);
        for (uint32_t i = 0; i < array_length(c->keep[2]) / 2; ++i) {
            if (!make_element(c, c->keep[2], i)) return throw_memory(c->thread);
            heap_store(c->keep[3], 12 + 4 * i, c->keep[0]);
        }
    }
    return return_int(c, c->keep[1]);
}
static const NativeEntry table[] = {
    {"java/lang/Throwable", "fillInStackTrace", "(I)Ljava/lang/Throwable;", fill_in},
    {"java/lang/Thread", "dumpThreads", NULL, dump_threads},
    {"java/lang/Throwable", "getStackTraceDepth", "()I", trace_depth},
    {"java/lang/Throwable", "getStackTraceElement", "(I)Ljava/lang/StackTraceElement;", trace_element},
};
void exceptions_start(void) { native_table(table, sizeof table / sizeof *table); }
