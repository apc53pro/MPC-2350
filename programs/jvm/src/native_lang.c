// java.lang without reflection: System, Runtime, ClassLoader, AccessController, some mathematics.
#include "native.h"
#include "interp.h"
#include "fdlibm.h"
#include "jar.h"
#include "plat.h"
#include "start.h"
#include <stdio.h>
#include <stdlib.h>

// ---- System ----

static const char *given[32];                       // -Dkey=value
static uint32_t given_count;
void start_property(const char *key_value) { if (given_count == 32) vm_fatal("more than 32 properties"); given[given_count++] = key_value; }
static const char *const properties[] = {
    "java.version=1.8.0", "java.vendor=MPC-2350", "java.vendor.url=", "java.vm.specification.version=1.8", "java.vm.specification.vendor=Oracle Corporation",
    "java.vm.specification.name=Java Virtual Machine Specification", "java.vm.version=0.1", "java.vm.vendor=MPC-2350", "java.vm.name=MPC-2350 VM", "java.vm.info=interpreted mode",
    "java.specification.version=1.8", "java.specification.vendor=Oracle Corporation", "java.specification.name=Java Platform API Specification", "java.runtime.name=OpenJDK Runtime Environment",
    "java.runtime.version=1.8.0", "java.class.version=52.0", "java.home=/java", "java.class.path=", "java.library.path=", "java.io.tmpdir=.", "java.ext.dirs=", "java.endorsed.dirs=",
    "sun.boot.class.path=", "sun.boot.library.path=/java", "os.name=Linux", "os.arch=arm", "os.version=1.0", "file.separator=/", "path.separator=:", "line.separator=\n",
    "user.name=user", "user.home=/", "user.language=en", "user.country=US", "user.timezone=", "file.encoding=UTF-8", "sun.jnu.encoding=UTF-8", "file.encoding.pkg=sun.io",
    "sun.io.unicode.encoding=UnicodeLittle", "sun.arch.data.model=32", "sun.cpu.endian=little", "sun.cpu.isalist=", "java.awt.headless=false", "awt.toolkit=vm.awt.ScreenToolkit", "java.awt.graphicsenv=vm.awt.ScreenEnvironment",
    "sun.reflect.inflationThreshold=2147483647",    // calls through reflection stay native: no classes are made for them
    "sun.nio.PageAlignDirectMemory=false",
    "sun.nio.MaxDirectMemorySize=268435456",        // it is only address space: what a program does not touch costs nothing
};
static NativeResult init_properties(NativeCall *c) {
    uint32_t n = sizeof properties / sizeof *properties, i = c->step;
    if (i >= n + given_count) return return_int(c, c->args[0]);
    const char *p = i < n ? properties[i] : given[i - n], *eq = strchr(p, '=');
    char key[200];
    snprintf(key, sizeof key, "%.*s", eq ? (int)(eq - p) : (int)strlen(p), p);
    if (!(c->keep[0] = string_new(key)) || !(c->keep[1] = string_new(eq ? eq + 1 : ""))) return throw_memory(c->thread);
    uint32_t args[3] = {c->args[0], c->keep[0], c->keep[1]};
    frame_push(c->thread, method_named(object_class(c->args[0]), "put", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;"), args);
    return NAT_CALL;
}
static NativeResult set_stream(NativeCall *c) {
    const char *name = sym_is(METHOD_GET(c->method, NAME), "setIn0") ? "in" : sym_is(METHOD_GET(c->method, NAME), "setOut0") ? "out" : "err";
    Ref cls = METHOD_GET(c->method, CLASS);
    heap_store(class_mirror(cls), field_offset(cls, name, name[0] == 'i' ? "Ljava/io/InputStream;" : "Ljava/io/PrintStream;"), c->args[0]);
    return NAT_DONE;
}
static NativeResult millis(NativeCall *c) { return return_long(c, (uint64_t)vm_millis()); }
static NativeResult nanos(NativeCall *c) { return return_long(c, vm_nanos()); }
static NativeResult library_name(NativeCall *c) {
    char name[200], text[220];
    if (!c->args[0]) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
    string_utf8(c->args[0], name, sizeof name);
    snprintf(text, sizeof text, "lib%s.so", name);
    Ref s = string_new(text);
    return s ? return_int(c, s) : throw_memory(c->thread);
}

// ---- Runtime ----

static NativeResult one(NativeCall *c) { return return_int(c, 1); }
static NativeResult null(NativeCall *c) { c->result[0] = 0; return NAT_DONE; }
static NativeResult memory_max(NativeCall *c) { return return_long(c, config.heap_max); }
static NativeResult memory_free(NativeCall *c) { return return_long(c, config.heap_max > (uint64_t)heap_pages_used * PAGE ? config.heap_max - (uint64_t)heap_pages_used * PAGE : 0); }
static NativeResult collect(NativeCall *c) { (void)c; gc_full(false); return NAT_DONE; }
static NativeResult run_finalizers(NativeCall *c) {
    Ref cls = class_find(sym("java/lang/ref/Finalizer"), 0);
    if (c->raw[0]) return NAT_DONE;
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    c->raw[0] = 1;
    frame_push(c->thread, method_named(cls, "runFinalization", "()V"), NULL);
    return NAT_CALL;
}
static NativeResult halt(NativeCall *c) { vm_exit((int)c->args[0]); }

// ---- AccessController: no security manager, so these only run the action ----

static NativeResult privileged(NativeCall *c) {
    if (c->step == 0) {
        Ref action = c->args[0];
        if (!action) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
        const char *face = mem_r8(sym_bytes(METHOD_GET(c->method, DESC)) + 26) == 'A' ? "java/security/PrivilegedAction" : "java/security/PrivilegedExceptionAction";
        Ref run = method_select(object_class(action), method_named(class_find(sym(face), 0), "run", "()Ljava/lang/Object;"));
        uint32_t args[1] = {action};
        if (run <= 1) return vm_throw(c->thread, "java/lang/InternalError", "No run method");
        frame_push(c->thread, run, args);
        return NAT_CALL;
    }
    if (!c->threw) return NAT_DONE;
    if (is_instance(c->result[0], class_find(sym("java/lang/Exception"), 0)) && !is_instance(c->result[0], class_find(sym("java/lang/RuntimeException"), 0)))
        return throw_with(c->thread, sym("java/security/PrivilegedActionException"), 0, c->result[0]);
    return throw_object(c->thread, c->result[0]);
}
static NativeResult inherited_context(NativeCall *c) {
    Ref t = c->thread->java;
    return return_int(c, t ? mem_r32(t + field_offset(known[K_THREAD], "inheritedAccessControlContext", "Ljava/security/AccessControlContext;")) : 0);
}

// ---- ClassLoader ----

// Defines a class from bytes in native memory: raw[1] the bytes, raw[2] their number, raw[3] the class once it is read.
static NativeResult define(NativeCall *c, Ref name, Ref loader, Ref domain) {
    Ref ask;
    uint32_t number = loader_number(loader);
    if (!c->raw[3]) {
        Ref sym_name = 0, made;
        if (name) { char text[700]; string_utf8(name, text, sizeof text); for (char *p = text; *p; ++p) if (*p == '.') *p = '/'; sym_name = sym(text); }
        LoadResult r = class_prepare(c->raw[1], c->raw[2], sym_name, number, &made);
        native_free(c->raw[1]);
        if (r) return throw_load(c->thread, r);
        c->raw[3] = made;
    }
    LoadResult r = class_link(c->raw[3], &ask);
    if (r == LOAD_ASK) return class_resolve(c->thread, ask, number, &ask) ? define(c, name, loader, domain) : NAT_CALL;
    if (r) return throw_load(c->thread, r);
    Ref mirror = class_mirror(c->raw[3]);
    if (domain) heap_store(mirror, MIRROR_DOMAIN, domain);
    return return_int(c, mirror);
}
static NativeResult define_bytes(NativeCall *c, uint32_t name, uint32_t bytes, Ref loader, Ref domain) {      // args[bytes]: array, offset, length
    if (c->step == 0) {
        Ref a = c->args[bytes];
        uint32_t from = c->args[bytes + 1], n = c->args[bytes + 2];
        if (!a) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
        if ((int32_t)from < 0 || (int32_t)n < 0 || from + n > array_length(a)) return vm_throw(c->thread, "java/lang/ArrayIndexOutOfBoundsException", NULL);
        c->raw[1] = native_alloc(n + 1);
        c->raw[2] = n;
        if (!c->raw[1]) return throw_memory(c->thread);
        mem_copy(c->raw[1], a + 12 + from, n);
    }
    return define(c, c->args[name], loader, domain);
}
static NativeResult define_class(NativeCall *c) { return define_bytes(c, 1, 2, c->args[0], c->args[5]); }    // ClassLoader.defineClass0 and 1
static NativeResult define_proxy(NativeCall *c) { return define_bytes(c, 1, 2, c->args[0], 0); }             // Proxy.defineClass0(loader, name, bytes, from, count)
static NativeResult define_unsafe(NativeCall *c) { return define_bytes(c, 1, 2, c->args[5], c->args[6]); }   // Unsafe.defineClass(name, bytes, from, count, loader, domain)

static Ref asked_name(Ref s) {                      // 0 for a name with '/', which no class has in Java
    char text[700];
    string_utf8(s, text, sizeof text);
    for (char *p = text; *p; ++p) { if (*p == '/') return 0; if (*p == '.') *p = '/'; }
    return sym(text);
}
static NativeResult find_bootstrap(NativeCall *c) {
    Ref name = asked_name(c->args[1]), cls;
    if (!name) return return_int(c, 0);
    LoadResult r = class_load(name, 0, &cls);
    if (r == LOAD_MISSING) return return_int(c, 0);
    return r ? throw_load(c->thread, r) : return_int(c, class_mirror(cls));
}
static NativeResult find_loaded(NativeCall *c) {
    Ref name = asked_name(c->args[1]), cls = name ? class_known(name, loader_number(c->args[0])) : 0;
    return return_int(c, cls && CLASS_GET(cls, STATE) != S_PARSED ? class_mirror(cls) : 0);
}
static NativeResult protection_domain(NativeCall *c) {      // of a class that the VM found: made at the first request
    Ref k = mirror_class(c->args[0]), have = mem_r32(c->args[0] + MIRROR_DOMAIN), launcher;
    if (have || CLASS_GET(k, LOADER) != PROGRAM || !CLASS_GET(k, PLACE)) return return_int(c, have);
    if (c->keep[0]) { heap_store(c->args[0], MIRROR_DOMAIN, c->result[0]); return NAT_DONE; }
    launcher = class_find(sym("sun/misc/Launcher"), 0);
    if (!class_ready(c->thread, launcher)) return NAT_CALL;
    if (!(c->keep[0] = string_new(path_text(CLASS_GET(k, PLACE))))) return throw_memory(c->thread);
    frame_push(c->thread, method_named(launcher, "domain", "(Ljava/lang/String;)Ljava/security/ProtectionDomain;"), c->keep);
    return NAT_CALL;
}
// The part of a class's name before the last '/', without it. False if there is none.
static bool package_of(Ref cls, char *to, uint32_t size) {
    if (CLASS_GET(cls, FLAGS) & (CF_ARRAY | CF_PRIMITIVE)) return false;
    sym_copy(CLASS_GET(cls, NAME), to, size);
    char *end = strrchr(to, '/');
    if (!end) end = to;
    *end = 0;
    return true;
}
static NativeResult set_loader(NativeCall *c) { if (loader_number(c->args[0]) != PROGRAM) vm_fatal("the program's class loader is not the first one"); return NAT_DONE; }
static NativeResult find_program(NativeCall *c) {
    Ref name = asked_name(c->args[0]), cls;
    if (!name || !sym_length(name)) return return_int(c, 0);
    LoadResult r = class_load(name, PROGRAM, &cls);
    if (r == LOAD_ASK && cls == name) return return_int(c, 0);
    if (r == LOAD_ASK) { class_resolve(c->thread, cls, PROGRAM, &cls); return NAT_CALL; }
    return r ? throw_load(c->thread, r) : return_int(c, class_mirror(cls));
}
static Ref in_package(Ref name, uint32_t loader) {          // a class that the VM found
    char want[700], have[700];
    string_utf8(name, want, sizeof want);
    uint32_t n = (uint32_t)strlen(want);
    if (n && want[n - 1] == '/') want[n - 1] = 0;           // java.lang.Package writes them so
    for (char *p = want; *p; ++p) if (*p == '.') *p = '/';
    for (Ref k = all_classes; k; k = CLASS_GET(k, ALL)) if (CLASS_GET(k, LOADER) == loader && CLASS_GET(k, PLACE) && package_of(k, have, sizeof have) && !strcmp(want, have)) return k;
    return 0;
}
static NativeResult place_of(NativeCall *c) {
    Ref k = c->args[0] ? in_package(c->args[0], PROGRAM) : 0, s = k ? string_new(path_text(CLASS_GET(k, PLACE))) : 0;
    return k && !s ? throw_memory(c->thread) : return_int(c, s);
}
static NativeResult system_package(NativeCall *c) {         // the jar with the library's manifest, wherever the class itself lies
    if (!in_package(c->args[0], 0)) return return_int(c, 0);
    char list[1000];                                    // rt.jar is one of the first
    path_list(true, list, sizeof list);
    char *end = strstr(list, "/rt.jar"), *start = end;
    if (!end) return return_int(c, 0);
    end[7] = 0;
    while (start > list && start[-1] != ':') --start;
    Ref s = string_new(start);
    return s ? return_int(c, s) : throw_memory(c->thread);
}
static NativeResult packages(NativeCall *c, uint32_t loader, char separator, const char *end) {
    enum { MOST = 400 };
    Ref list = native_alloc(4 * MOST);
    uint32_t count = 0;
    char name[700];
    for (Ref k = all_classes; k && count < MOST; k = CLASS_GET(k, ALL)) {
        if (CLASS_GET(k, LOADER) != loader || !CLASS_GET(k, PLACE) || !package_of(k, name, sizeof name) || (!name[0] && !loader)) continue;
        if (separator != '/') dotted(name);
        strcat(name, end);
        Ref s = sym(name);
        uint32_t i = 0;
        while (i < count && mem_r32(list + 4 * i) != s) ++i;
        if (i == count) mem_w32(list + 4 * count++, s);
    }
    c->keep[0] = heap_array(class_array_of(known[K_STRING]), count);
    for (uint32_t i = 0; c->keep[0] && i < count; ++i) { Ref s = string_from_sym(mem_r32(list + 4 * i)); if (s) heap_store(c->keep[0], 12 + 4 * i, s); else c->keep[0] = 0; }
    native_free(list);
    return c->keep[0] ? return_int(c, c->keep[0]) : throw_memory(c->thread);
}
static NativeResult program_packages(NativeCall *c) { return packages(c, PROGRAM, '.', ""); }
static NativeResult system_packages(NativeCall *c) { return packages(c, 0, '/', "/"); }
static NativeResult no_directives(NativeCall *c) {          // -ea and -da are not known here
    static const char *const fields[] = {"classes", "packages", "classEnabled", "packageEnabled"};
    if (!(c->keep[0] = heap_object(class_find(sym("java/lang/AssertionStatusDirectives"), 0)))) return throw_memory(c->thread);
    for (uint32_t i = 0; i < 4; ++i) {
        Ref a = heap_array(i < 2 ? class_array_of(known[K_STRING]) : class_array_of(primitive_class['Z']), 0);
        if (!a) return throw_memory(c->thread);
        heap_store(c->keep[0], field_offset(object_class(c->keep[0]), fields[i], i < 2 ? "[Ljava/lang/String;" : "[Z"), a);
    }
    return return_int(c, c->keep[0]);
}
static NativeResult latest_loader(NativeCall *c) {          // of the newest frame that is not the library's
    for (Ref f = c->thread->frame; f; f = mem_r32(f + 4 * FR_PREV)) {
        uint32_t loader = CLASS_GET(METHOD_GET(mem_r32(f + 4 * FR_METHOD), CLASS), LOADER);
        if (loader) return return_int(c, loader_object(loader));
    }
    return return_int(c, 0);
}
static NativeResult builtin_library(NativeCall *c) {        // these parts of the library have their C code in the VM
    static const char *const own[] = {"libzip.so", "libnet.so", "libnio.so", "libjava.so", "libawt.so", "libmanagement.so"};
    char name[200];
    string_utf8(c->args[0], name, sizeof name);
    for (unsigned i = 0; i < sizeof own / sizeof *own; ++i) if (!strcmp(name, own[i])) return return_int(c, c->args[0]);
    return return_int(c, 0);
}
static NativeResult load_library(NativeCall *c) {
    Ref o = c->args[0], cls = object_class(o);
    mem_w8(o + field_offset(cls, "loaded", "Z"), 1);
    mem_w32(o + field_offset(cls, "handle", "J"), 1);
    mem_w32(o + field_offset(cls, "jniVersion", "I"), 0x00010008);
    return NAT_DONE;
}

// ---- what java.lang.management tells about the VM ----

static NativeResult management_version(NativeCall *c) { Ref s = string_new("1.2"); return s ? return_int(c, s) : throw_memory(c->thread); }
static NativeResult no_arguments(NativeCall *c) { Ref a = heap_array(class_array_of(known[K_STRING]), 0); return a ? return_int(c, a) : throw_memory(c->thread); }
static NativeResult up_time(NativeCall *c) { return return_long(c, (vm_nanos() - vm_started) / 1000000); }
static NativeResult start_time(NativeCall *c) { return return_long(c, (uint64_t)vm_millis() - (vm_nanos() - vm_started) / 1000000); }

// ---- mathematics ----

static double arg_double(NativeCall *c) { uint64_t w = arg64(c->args); double v; memcpy(&v, &w, 8); return v; }
static NativeResult return_double(NativeCall *c, double v) { uint64_t w; memcpy(&w, &v, 8); return return_long(c, w); }
static NativeResult square_root(NativeCall *c) { return return_double(c, __builtin_sqrt(arg_double(c))); }
#define ONE(f) static NativeResult math_##f(NativeCall *c) { return return_double(c, fd_##f(arg_double(c))); }
#define TWO(f) static NativeResult math_##f(NativeCall *c) { uint64_t w = arg64(c->args + 2); double y; memcpy(&y, &w, 8); return return_double(c, fd_##f(arg_double(c), y)); }
ONE(sin) ONE(cos) ONE(tan) ONE(asin) ONE(acos) ONE(atan) ONE(cbrt) ONE(exp)
ONE(log) ONE(log10) ONE(log1p) ONE(expm1) ONE(sinh) ONE(cosh) ONE(tanh)
TWO(atan2) TWO(hypot) TWO(pow) TWO(remainder)

static NativeResult counter(NativeCall *c) {        // Perf.createLong: the library only counts in it
    if (c->step) return NAT_DONE;
    uint32_t args[1] = {8};
    frame_push(c->thread, method_named(class_find(sym("java/nio/ByteBuffer"), 0), "allocate", "(I)Ljava/nio/ByteBuffer;"), args);
    return NAT_CALL;
}
static NativeResult signal_number(NativeCall *c) { return return_int(c, 2); }
static NativeResult no_long(NativeCall *c) { return return_long(c, 0); }
static NativeResult time_zone(NativeCall *c) { Ref s = string_new("GMT"); return s ? return_int(c, s) : throw_memory(c->thread); }

// ---- java.io.ObjectStreamClass and the streams that use it ----

static NativeResult has_initializer(NativeCall *c) { return return_int(c, method_declared(mirror_class(c->args[0]), sym("<clinit>"), sym("()V")) != 0); }
static NativeResult numbers_to_bytes(NativeCall *c) {       // (float[] or double[], from, byte[], to, count), big-endian
    uint8_t type = (uint8_t)CLASS_GET(object_class(c->args[0]), TYPE);
    uint32_t size = type_size(type);
    Ref from = c->args[0] + array_data(type) + size * c->args[1], to = c->args[2] + 12 + c->args[3];
    for (uint32_t i = 0; i < c->args[4]; ++i) for (uint32_t k = 0; k < size; ++k) mem_w8(to + size * i + k, mem_r8(from + size * i + size - 1 - k));
    return NAT_DONE;
}
static NativeResult bytes_to_numbers(NativeCall *c) {       // (byte[], from, float[] or double[], to, count)
    uint8_t type = (uint8_t)CLASS_GET(object_class(c->args[2]), TYPE);
    uint32_t size = type_size(type);
    Ref from = c->args[0] + 12 + c->args[1], to = c->args[2] + array_data(type) + size * c->args[3];
    for (uint32_t i = 0; i < c->args[4]; ++i) for (uint32_t k = 0; k < size; ++k) mem_w8(to + size * i + size - 1 - k, mem_r8(from + size * i + k));
    return NAT_DONE;
}

#define M(name, f) {"java/lang/StrictMath", name, NULL, math_##f}
static const NativeEntry table[] = {
    {"java/io/ObjectStreamClass", "initNative", NULL, native_nothing}, {"java/io/ObjectStreamClass", "hasStaticInitializer", NULL, has_initializer},
    {"java/io/ObjectOutputStream", "floatsToBytes", NULL, numbers_to_bytes}, {"java/io/ObjectOutputStream", "doublesToBytes", NULL, numbers_to_bytes},
    {"java/io/ObjectInputStream", "bytesToFloats", NULL, bytes_to_numbers}, {"java/io/ObjectInputStream", "bytesToDoubles", NULL, bytes_to_numbers},
    {"java/lang/System", "initProperties", NULL, init_properties}, {"java/lang/System", "setIn0", NULL, set_stream}, {"java/lang/System", "setOut0", NULL, set_stream}, {"java/lang/System", "setErr0", NULL, set_stream},
    {"java/lang/System", "currentTimeMillis", NULL, millis}, {"java/lang/System", "nanoTime", NULL, nanos}, {"java/lang/System", "mapLibraryName", NULL, library_name},
    {"java/lang/Runtime", "availableProcessors", NULL, one}, {"java/lang/Runtime", "maxMemory", NULL, memory_max}, {"java/lang/Runtime", "totalMemory", NULL, memory_max}, {"java/lang/Runtime", "freeMemory", NULL, memory_free},
    {"java/lang/Runtime", "gc", NULL, collect}, {"java/lang/Runtime", "runFinalization0", NULL, run_finalizers}, {"java/lang/Runtime", "traceInstructions", NULL, native_nothing}, {"java/lang/Runtime", "traceMethodCalls", NULL, native_nothing},
    {"java/lang/Shutdown", "halt0", NULL, halt}, {"java/lang/Shutdown", "beforeHalt", NULL, native_nothing},
    {"java/security/AccessController", "doPrivileged", NULL, privileged, true}, {"java/security/AccessController", "getStackAccessControlContext", NULL, null}, {"java/security/AccessController", "getInheritedAccessControlContext", NULL, inherited_context},
    {"java/lang/ClassLoader", "defineClass0", NULL, define_class}, {"java/lang/ClassLoader", "defineClass1", NULL, define_class}, {"java/lang/ClassLoader", "resolveClass0", NULL, native_nothing},
    {"java/lang/ClassLoader", "findBootstrapClass", NULL, find_bootstrap}, {"java/lang/ClassLoader", "findLoadedClass0", NULL, find_loaded}, {"java/lang/ClassLoader", "findBuiltinLib", NULL, builtin_library},
    {"java/lang/ClassLoader$NativeLibrary", "load", NULL, load_library}, {"java/lang/ClassLoader$NativeLibrary", "unload", NULL, native_nothing}, {"java/lang/ClassLoader$NativeLibrary", "find", NULL, no_long},
    {"java/lang/reflect/Proxy", "defineClass0", NULL, define_proxy}, {"sun/misc/Unsafe", "defineClass", NULL, define_unsafe},
    {"java/lang/StrictMath", "sqrt", NULL, square_root}, 
    M("sin", sin), M("cos", cos), M("tan", tan), M("asin", asin), M("acos", acos), M("atan", atan), M("cbrt", cbrt), M("exp", exp), M("log", log), M("log10", log10), M("log1p", log1p), M("expm1", expm1), M("sinh", sinh), M("cosh", cosh), M("tanh", tanh), M("atan2", atan2), M("hypot", hypot), M("pow", pow), M("IEEEremainder", remainder),
    {"sun/misc/Perf", "createLong", NULL, counter},
    {"sun/misc/Signal", "findSignal", NULL, signal_number}, {"sun/misc/Signal", "handle0", NULL, no_long}, {"java/util/concurrent/atomic/AtomicLong", "VMSupportsCS8", NULL, one},
    {"java/util/TimeZone", "getSystemTimeZoneID", NULL, time_zone}, {"java/util/TimeZone", "getSystemGMTOffsetID", NULL, time_zone}, {"java/lang/Package", "getSystemPackage0", NULL, system_package}, {"java/lang/Package", "getSystemPackages0", NULL, system_packages},
    {"sun/management/VMManagementImpl", "getVersion0", NULL, management_version}, {"sun/management/VMManagementImpl", "initOptionalSupportFields", NULL, native_nothing}, {"sun/management/VMManagementImpl", "getProcessId", NULL, one},
    {"sun/management/VMManagementImpl", "getAvailableProcessors", NULL, one}, {"sun/management/VMManagementImpl", "getVmArguments0", NULL, no_arguments}, {"sun/management/VMManagementImpl", "getUptime0", NULL, up_time}, {"sun/management/VMManagementImpl", "getStartupTime", NULL, start_time},
    {"sun/misc/Launcher", "setLoader", NULL, set_loader}, {"sun/misc/Launcher", "find", NULL, find_program}, {"sun/misc/Launcher", "placeOf", NULL, place_of}, {"sun/misc/Launcher", "packages", NULL, program_packages},
    {"java/lang/Class", "getProtectionDomain0", NULL, protection_domain}, {"java/lang/ClassLoader", "retrieveDirectives", NULL, no_directives},
    {"sun/misc/VM", "latestUserDefinedLoader0", NULL, latest_loader},
};
void native_lang_start(void) { native_table(table, sizeof table / sizeof *table); }
