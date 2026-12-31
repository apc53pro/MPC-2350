#include "start.h"
#include "jit.h"
#include "handles.h"
#include "files.h"
#include "gpu.h"
#include "jar.h"
#include "interp.h"
#include "plat.h"
#include "sound.h"
#include <stdio.h>

void test_start(void);
static const char *main_name;
static const char *const *main_args;
static uint32_t main_count;
uint64_t vm_started;
static uint64_t main_started;
static uint64_t skipped;                    // what the program's clocks were moved ahead
uint64_t vm_nanos(void) { uint64_t now = plat_nanos(); return (config.clock > 1 ? vm_started + (now - vm_started) / config.clock : now) + skipped; }
int64_t vm_millis(void) {                   // the same distance from vm_nanos at all times, or a program sees the two go apart
    static int64_t date;
    if (config.clock <= 1 && !config.picture) return plat_millis();
    if (!date) date = plat_millis() - (int64_t)((vm_nanos() - vm_started) / 1000000);
    return date + (int64_t)((vm_nanos() - vm_started) / 1000000);
}
uint64_t vm_deadline(uint64_t nanos) {
    uint64_t now = vm_nanos();
    return nanos > UINT64_MAX - now ? UINT64_MAX : now + nanos;
}
static void move_clock(uint64_t to) { uint64_t now = vm_nanos(); if (now < to) skipped += to - now; }
void vm_wait(uint64_t moment) {
    uint64_t now = vm_nanos();
    while (sound_busy() && now < moment) {
        uint64_t part = moment - now;
        plat_sleep(part < 5000000 ? part : 5000000);
        sound_feed();
        now = vm_nanos();
    }
    if (now < moment) plat_sleep(moment - now);
    if (config.clock > 1) move_clock(moment);
}
void vm_picture(void) {
    static uint64_t last;
    if (last && config.picture) move_clock(last + config.picture * 1000000ull);
    last = vm_nanos();
}

#define SAY(...) do { char line_[200]; plat_out(2, line_, (uint32_t)snprintf(line_, sizeof line_, __VA_ARGS__)); } while (0)
static void say_stats(void) {
    jit_stats();
    MemStats m = mem_stats();
    GcStats g = gc_stats();
    uint64_t now = plat_nanos();
    SAY("[stats] start-up %llu ms, all %llu ms\n", (unsigned long long)((main_started ? main_started : now) - vm_started) / 1000000, (unsigned long long)(now - vm_started) / 1000000);
    SAY("[stats] swap: %llu reads %llu ms, %llu write calls %llu pages %llu ms\n", (unsigned long long)m.reads, (unsigned long long)m.read_nanos / 1000000,
        (unsigned long long)m.write_calls, (unsigned long long)m.writes, (unsigned long long)m.write_nanos / 1000000);
    char swap[80];
    mem_swap_text(swap, sizeof swap);
    SAY("[stats] swap file: %s\n", swap);
    SAY("[stats] page tables: %u KB, %u KB of memory left\n", m.table_bytes / 1024, plat_ram_left() / 1024);
    if (config.store_kb) SAY("[stats] store: %u pages squeezed %llu ms, %u brought back %llu ms\n", m.stored, (unsigned long long)m.store_nanos / 1000000, m.unstored, (unsigned long long)m.unstore_nanos / 1000000);
    SAY("[stats] jars: %u reads\n", jar_reads);
    SAY("[stats] files: %u reads, %u write calls\n", file_reads, file_writes);
    SAY("[stats] collections: %u of new objects, %u full, which read %u pages\n", g.minor, g.full, g.pages_read_marking);
    if (gpu_stats.passes) SAY("[stats] drawing: %u polygons, %u left out, %u passes, %u tile entries, %u texture uploads, %u thrown out\n", gpu_stats.polygons, gpu_stats.dropped, gpu_stats.passes, gpu_stats.references, gpu_stats.uploads, gpu_stats.evictions);
    plat_gpu_statistics();
}
void vm_exit(int status) {
    sound_stop();
    files_end();
    if (config.stats) say_stats();
    if (config.count) {
        uint64_t all = 0;
        for (int i = 0; i < 256; ++i) all += op_counts[i];
        MemStats m = mem_stats();
        GcStats g = gc_stats();
        SAY("[count] bytecodes %llu\n", (unsigned long long)all);
        for (int i = 0; i < 256; ++i) if (op_counts[i]) SAY("[count] op %d %llu\n", i, (unsigned long long)op_counts[i]);
        SAY("[count] page reads %llu writes %llu write calls %llu misses %llu\n", (unsigned long long)m.reads, (unsigned long long)m.writes, (unsigned long long)m.write_calls, (unsigned long long)m.misses);
        SAY("[count] collections minor %u full %u live %u heap pages %u class data %u\n", g.minor, g.full, g.live_bytes, heap_pages_used, class_top() - CLASS_AT);
    }
    plat_exit(status);
}

static bool fill_arguments(NativeCall *c) {         // the String[] for main in keep[1]
    if (!(c->keep[1] = heap_array(class_array_of(known[K_STRING]), main_count))) return false;
    for (uint32_t i = 0; i < main_count; ++i) { Ref s = string_new(main_args[i]); if (!s) return false; heap_store(c->keep[1], 12 + 4 * i, s); }
    return true;
}
static NativeResult early_main(NativeCall *c) {     // -Xtest: the program alone, without the library's startup
    Ref cls;
    if (c->step == 0) {
        if (class_load(sym(main_name), 0, &cls)) vm_fatal("%s: %s", main_name, load_detail);
        c->keep[0] = 0;
        c->raw[0] = cls;
    }
    if (c->threw) {
        char name[300], text[600], line[1000];
        Ref message = mem_r32(c->result[0] + field_offset(known[K_THROWABLE], "detailMessage", "Ljava/lang/String;"));
        sym_copy(CLASS_GET(object_class(c->result[0]), NAME), name, sizeof name);
        string_utf8(message, text, sizeof text);
        plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "%s: %s\n", dotted(name), text));
        vm_exit(1);
    }
    if (c->raw[1]) return NAT_DONE;
    if (!class_ready(c->thread, c->raw[0])) return NAT_CALL;
    c->raw[1] = 1;
    if (!fill_arguments(c)) vm_fatal("no memory for the arguments");
    uint32_t args[1] = {c->keep[1]};
    frame_push(c->thread, method_named(c->raw[0], "main", "([Ljava/lang/String;)V"), args);
    return NAT_CALL;
}


// ---- the library's startup, then the program ----

enum { UP_CLASSES, UP_SYSTEM_GROUP, UP_MAIN_GROUP, UP_THREAD, UP_THREAD_MADE, UP_HANDLERS, UP_SYSTEM, UP_LOADER, UP_FIND, UP_ARGS, UP_MAIN, UP_MAIN_ENDED, UP_REPORTED, UP_LEFT, UP_LAST_THREAD, UP_WAIT, UP_SHUTDOWN, UP_END };
static void complain(const char *format, const char *name) {
    char line[900];
    plat_out(2, line, (uint32_t)snprintf(line, sizeof line, format, name));
}
static NativeResult construct(NativeCall *c, Ref o, const char *desc, uint32_t a, uint32_t b) {
    uint32_t args[3] = {o, a, b};
    frame_push(c->thread, method_named(object_class(o), "<init>", desc), args);
    return NAT_CALL;
}
static NativeResult early_failure(NativeCall *c) {          // before System.err exists
    char name[300], text[600] = "";
    Ref e = c->result[0], message = mem_r32(e + field_offset(known[K_THROWABLE], "detailMessage", "Ljava/lang/String;"));
    sym_copy(CLASS_GET(object_class(e), NAME), name, sizeof name);
    if (message) string_utf8(message, text, sizeof text);
    vm_fatal("the class library did not start: %s: %s", dotted(name), text);
}
// raw[0]: the state above; raw[1]: the exit status; raw[2]: the main class. keep[0]: the main thread group; keep[1]: work.
// Its own failures return NAT_CALL: they are thrown by a frame above it, so that it can catch them.
static NativeResult first_thread(NativeCall *c) {
    static const char *const classes[] = {"java/lang/String", "java/lang/System", "java/lang/Class", "java/lang/ThreadGroup", "java/lang/Thread"};
    static const char *const handlers[] = {"java/lang/ref/Reference", "java/lang/ref/Finalizer"};
    Thread *t = c->thread;
    Ref cls, m;
    char name[600];
    if (c->threw) {
        if (c->raw[0] < UP_FIND) return early_failure(c);
        if (c->raw[0] <= UP_MAIN_ENDED) {                   // the program failed
            c->raw[0] = UP_REPORTED;
            c->raw[1] = 1;
            uint32_t args[2] = {t->java, c->result[0]};
            frame_push(t, method_named(known[K_THREAD], "dispatchUncaughtException", "(Ljava/lang/Throwable;)V"), args);
            return NAT_CALL;
        }
        if (c->raw[0] == UP_REPORTED) uncaught_failure(t, c->result[0]);
    }
    for (;;) switch (c->raw[0]) {
    case UP_CLASSES:
        for (uint32_t i = 0; i < sizeof classes / sizeof *classes; ++i) if (!class_ready(t, class_find(sym(classes[i]), 0))) return NAT_CALL;
        c->raw[0] = UP_SYSTEM_GROUP;
        break;
    case UP_SYSTEM_GROUP:
        if (!(c->keep[1] = heap_object(class_find(sym("java/lang/ThreadGroup"), 0)))) return (throw_memory(t), NAT_CALL);
        c->raw[0] = UP_MAIN_GROUP;
        return construct(c, c->keep[1], "()V", 0, 0);
    case UP_MAIN_GROUP:
        if (!(c->keep[0] = heap_object(object_class(c->keep[1]))) || !(c->keep[2] = string_new("main"))) return (throw_memory(t), NAT_CALL);
        c->raw[0] = UP_THREAD;
        return construct(c, c->keep[0], "(Ljava/lang/ThreadGroup;Ljava/lang/String;)V", c->keep[1], c->keep[2]);
    case UP_THREAD: case UP_LAST_THREAD:                    // main, and at the end the thread that waits for the others
        if (!(c->keep[2] = string_new(c->raw[0] == UP_THREAD ? "main" : "DestroyJavaVM")) || !(c->keep[1] = heap_object(known[K_THREAD]))) return (throw_memory(t), NAT_CALL);
        thread_attach(t, c->keep[1]);
        c->raw[0] = c->raw[0] == UP_THREAD ? UP_THREAD_MADE : UP_WAIT;
        return construct(c, c->keep[1], "(Ljava/lang/ThreadGroup;Ljava/lang/String;)V", c->keep[0], c->keep[2]);
    case UP_THREAD_MADE:
        thread_count();
        c->raw[0] = UP_HANDLERS;
        break;
    case UP_HANDLERS:
        for (uint32_t i = 0; i < 2; ++i) if (!class_ready(t, class_find(sym(handlers[i]), 0))) return NAT_CALL;
        c->raw[0] = UP_SYSTEM;
        break;
    case UP_SYSTEM:
        c->raw[0] = UP_LOADER;
        frame_push(t, method_named(class_find(sym("java/lang/System"), 0), "initializeSystemClass", "()V"), NULL);
        return NAT_CALL;
    case UP_LOADER:                                         // it registers itself: loader_number() is PROGRAM
        c->raw[0] = UP_FIND;
        frame_push(t, method_named(class_find(sym("java/lang/ClassLoader"), 0), "getSystemClassLoader", "()Ljava/lang/ClassLoader;"), NULL);
        return NAT_CALL;
    case UP_FIND: {
        snprintf(name, sizeof name, "%s", main_name);
        for (char *p = name; *p; ++p) if (*p == '.') *p = '/';
        LoadResult r = class_load(sym(name), PROGRAM, &cls);
        if ((r == LOAD_ASK && cls == sym(name)) || r == LOAD_NAME) {
            complain("Error: Could not find or load main class %s\n", main_name);
            c->raw[1] = 1; c->raw[0] = UP_LEFT;
            break;
        }
        if (r == LOAD_ASK) { class_resolve(t, cls, PROGRAM, &cls); return NAT_CALL; }       // its superclass is missing
        if (r) return (throw_load(t, r), NAT_CALL);
        c->raw[2] = cls;
        m = method_find(cls, sym("main"), sym("([Ljava/lang/String;)V"));
        if (!m || (METHOD_GET(m, ACCESS) & (ACC_PUBLIC | ACC_STATIC)) != (ACC_PUBLIC | ACC_STATIC)) {
            if (m && METHOD_GET(m, ACCESS) & ACC_PUBLIC) complain("Error: Main method is not static in class %s, please define the main method as:\n   public static void main(String[] args)\n", main_name);
            else complain("Error: Main method not found in class %s, please define the main method as:\n   public static void main(String[] args)\n", main_name);
            c->raw[1] = 1; c->raw[0] = UP_LEFT;
            break;
        }
        c->raw[0] = UP_ARGS;
        break;
    }
    case UP_ARGS:
        if (!fill_arguments(c)) return (throw_memory(t), NAT_CALL);
        c->raw[0] = UP_MAIN;
        break;
    case UP_MAIN: {
        if (!class_ready(t, c->raw[2])) return NAT_CALL;
        c->raw[0] = UP_MAIN_ENDED;
        main_started = plat_nanos();
        uint32_t args[1] = {c->keep[1]};
        frame_push(t, method_find(c->raw[2], sym("main"), sym("([Ljava/lang/String;)V")), args);
        return NAT_CALL;
    }
    case UP_MAIN_ENDED: case UP_REPORTED: {
        c->keep[1] = 0;
        c->raw[0] = UP_LEFT;
        uint32_t args[1] = {t->java};
        frame_push(t, method_named(known[K_THREAD], "exit", "()V"), args);
        return NAT_CALL;
    }
    case UP_LEFT:
        thread_detach(t);
        c->raw[0] = UP_LAST_THREAD;
        break;
    case UP_WAIT:
        if (threads_wait_for_others(t)) return NAT_WAIT;
        c->raw[0] = UP_SHUTDOWN;
        break;
    case UP_SHUTDOWN:
        c->raw[0] = UP_END;
        if (!class_ready(t, class_find(sym("java/lang/Shutdown"), 0))) { c->raw[0] = UP_SHUTDOWN; return NAT_CALL; }
        frame_push(t, method_named(class_find(sym("java/lang/Shutdown"), 0), "shutdown", "()V"), NULL);
        return NAT_CALL;
    default:
        vm_exit((int)c->raw[1]);
    }
}

void vm_start(const char *main_class, uint32_t count, const char *const *args) {
    main_name = main_class; main_args = args; main_count = count;
    resolve_start();
    exceptions_start();
    native_base_start();
    native_lang_start();
    native_reflect_start();
    native_unsafe_start();
    native_io_start();
    native_nio_start();
    native_net_start();
    native_zip_start();
    native_thread_start();
    native_awt_start();
    native_gl_start();
    native_al_start();
    handles_start();
    if (config.test) test_start();
    link_start();
    throw_start();
    threads_start();
    Thread *t = thread_new(0);
    current = t;
    frame_push(t, helper_method("main", "()V", config.test ? early_main : first_thread, MF_HIDDEN | MF_CATCHES), NULL);
}
