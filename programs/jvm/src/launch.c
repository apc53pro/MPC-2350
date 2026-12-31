#include "launch.h"
#include "jit.h"
#include "files.h"
#include "interp.h"
#include "jar.h"
#include "plat.h"
#include "start.h"
#include <stdarg.h>
#include <stdio.h>

VmConfig config;
static const char *main_class;

void vm_fatal(const char *format, ...) {
    char text[1000];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(text, sizeof text - 1, format, args);
    va_end(args);
    if (n > (int)sizeof text - 2) n = sizeof text - 2;
    text[n++] = '\n';
    plat_out(2, "java: ", 6);
    plat_out(2, text, (uint32_t)n);
    static bool ending;
    if (!ending) { ending = true; files_end(); }
    plat_exit(2);
}

static uint32_t number(const char *text, uint32_t least, uint32_t most, const char *option) {      // with K, M or G
    const char *p = text;
    uint64_t v = 0;
    for (; *p >= '0' && *p <= '9'; ++p) if (v <= UINT32_MAX) v = v * 10 + (uint64_t)(*p - '0');
    bool digits = p > text;
    if (*p == 'k' || *p == 'K') { v <<= 10; ++p; } else if (*p == 'm' || *p == 'M') { v <<= 20; ++p; } else if (*p == 'g' || *p == 'G') { v <<= 30; ++p; }
    if (*p || !digits || v < least || v > most) vm_fatal("%s: a number from %u to %u is needed", option, least, most);
    return (uint32_t)v;
}
static bool starts(const char *text, const char *with) { return !strncmp(text, with, strlen(with)); }

void launch_parse(int argc, char **argv, Launch *l) {
    VmConfig *c = &l->vm;
    int i = 1;
    bool fast_given = false;
    for (; i < argc && argv[i][0] == '-'; ++i) {
        char *a = argv[i];
        if (starts(a, "-Xframes=")) c->frames = number(a + 9, 16, 1u << 18, a);
        else if (starts(a, "-Xjit=")) c->jit = number(a + 6, 0, 65534, a);
        else if (starts(a, "-Xjit-cache=")) c->jit_cache = number(a + 12, 256, JIT_SRAM_BYTES, a);
        else if (starts(a, "-Xjit-psram="))
            c->jit_psram = !strcmp(a + 12, "0") ? 0 : number(a + 12, 256, JIT_PSRAM_BYTES, a);
        else if (starts(a, "-Xjit-exit=")) c->jit_exit = number(a + 11, 0, 3000, a);
        else if (starts(a, "-Xnursery=")) c->nursery_pages = number(a + 10, 1, 1u << 16, a);
        else if (starts(a, "-Xfast=")) { c->fast_frames = number(a + 7, 0, 1u << 16, a); fast_given = true; }
        else if (starts(a, "-Xstore=")) c->store_kb = number(a + 8, 0, 8191u << 10, a) >> 10;
        else if (starts(a, "-Xclock=")) c->clock = number(a + 8, 1, 1000, a);
        else if (starts(a, "-Xpicture=")) c->picture = number(a + 10, 0, 1000, a);
        else if (starts(a, "-Xmx=")) c->heap_max = number(a + 5, 1u << 20, 2000u << 20, a);
        else if (starts(a, "-Xmx")) c->heap_max = number(a + 4, 1u << 20, 2000u << 20, a);
        else if (starts(a, "-Xswap=")) c->swap_path = a + 7;
        else if (starts(a, "-Xscreen=")) plat_screen = a + 9;
        else if (starts(a, "-Xsound=")) plat_sound_file = a + 8;
        else if (starts(a, "-Xkeys=")) plat_keys = a + 7;
        else if (starts(a, "-Xboot=")) l->boot = a + 7;
        else if (!strcmp(a, "-Xgc-always")) c->gc_always = true;
        else if (!strcmp(a, "-Xshake")) c->shake = true;
        else if (!strcmp(a, "-Xcount")) c->count = true;
        else if (!strcmp(a, "-Xstats")) c->stats = true;
        else if (!strcmp(a, "-Xlatch")) c->latch = true;
        else if (!strcmp(a, "-Xtest")) c->test = true;
        else if (!strcmp(a, "-verbose:class")) c->verbose_class = true;
        else if ((!strcmp(a, "-cp") || !strcmp(a, "-classpath")) && i + 1 < argc) l->path = argv[++i];
        else if (!strcmp(a, "-jar") && i + 1 < argc) { l->jar = l->path = argv[++i]; ++i; break; }
        else if (starts(a, "-D")) start_property(a + 2);
        else vm_fatal("unknown option %s", a);
    }
    if (i >= argc && !l->jar) vm_fatal("usage: java [-Xsettings] -cp FOLDER[;FOLDER] Main [arguments], or java [-Xsettings] -jar FILE [arguments]");
    if (!c->nursery_pages) c->nursery_pages = c->frames >= 256 ? 32 : c->frames >= 64 ? 8 : 2;
    if (!fast_given) {                      // some for the stacks too
        c->fast_frames = c->nursery_pages + (c->frames >= 256 ? 16 : 2);
        if (c->fast_frames + 12 > c->frames) c->fast_frames = c->frames - 12;
    }
    if (!l->jar) l->main_class = argv[i++];
    l->count = (uint32_t)(argc - i);
    l->args = (const char *const *)argv + i;
}

static bool full_paths;
static const char *full(const char *path) {
    static char texts[2000];
    static uint32_t used;
    char to[PATH_BYTES];
    if (!full_paths || path[0] == '/') return path;
    if (file_full_path(path, to) || used + strlen(to) >= sizeof texts) vm_fatal("the class path is too long");
    char *kept = strcpy(texts + used, to);
    used += (uint32_t)strlen(to) + 1;
    return kept;
}
static void class_path(char *list, bool library) {
    while (list && *list) {
        char *end = strchr(list, ';');
        if (end) *end++ = 0;
        for (char *p = list; *p; ++p) if (*p == '\\') *p = '/';
        if (list[1] == ':') list += 2;              // Java's own list is separated by ':'
        if (*list) path_add(full(list), library);
        list = end;
    }
}
static _Noreturn void refuse(const char *format, const char *file) {        // in Java's words
    char line[900];
    plat_out(2, line, (uint32_t)snprintf(line, sizeof line, format, file));
    plat_exit(1);
}
static void main_of_jar(const char *file, const char *given) {      // given: before class_path() changed it
    static char name[600];
    const char *problem;
    PlatFile f;
    JarEntry e;
    if (!plat_open(&f, file, false)) refuse("Error: Unable to access jarfile %s\n", given);
    plat_close(&f);
    int jar = jar_open(file, &problem);
    if (jar < 0 || !jar_find(jar, "META-INF/MANIFEST.MF", &e)) refuse("Error: Invalid or corrupt jarfile %s\n", given);
    if (!jar_attribute(jar, "Main-Class", name, sizeof name)) refuse("no main manifest attribute, in %s\n", given);
    for (char *end = name + strlen(name); end > name && end[-1] == ' ';) *--end = 0;
    main_class = name;
}
void launch_run(const Launch *l) {
    vm_started = plat_nanos();
    full_paths = l->full_paths;
    mem_start(&l->vm);
    heap_start();
    jit_start();
    main_class = l->main_class;
    char *file = l->path;
    if (l->jar) {
        static char given[600];
        snprintf(given, sizeof given, "%s", l->jar);
        class_path(l->path, false);
        main_of_jar(full(file[0] && file[1] == ':' ? file + 2 : file), given);
    }
    class_path(l->boot, true);
    if (!l->jar) class_path(l->path, l->vm.test);       // -Xtest: there is no loader for the program's classes
    class_path(l->late, true);
    static char program[2100] = "java.class.path=", library[2100] = "sun.boot.class.path=";
    path_list(false, program + 16, sizeof program - 16);
    path_list(true, library + 20, sizeof library - 20);
    start_property(program);
    start_property(library);
    vm_start(main_class, l->count, l->args);
    interp_run();
    vm_exit(0);
}
