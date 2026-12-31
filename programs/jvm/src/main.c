// The PC's java.exe: where things are when the command line does not say.
#include "launch.h"
#include "files.h"
#include "plat.h"
#include "start.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// "/" is the root of the drive in use, which Windows accepts too, so that paths look as they do on the board.
static char *slashes(char *path) {
    for (char *p = path; *p; ++p) if (*p == '\\') *p = '/';
    return path[0] && path[1] == ':' ? path + 2 : path;
}
int main(int argc, char **argv) {
    static char here_path[] = ".", swap[400], boot[4000], home[700], folder_now[700];
    plat_start();
    const char *folder = getenv("TEMP");
    Launch l = {.vm = {.frames = 1600, .heap_max = 128u << 20, .swap_path = swap}, .boot = getenv("JAVA_BOOT"), .path = here_path};
    snprintf(swap, sizeof swap, "%s/jvm-swap-%u.bin", folder ? folder : ".", (unsigned)getpid());
    char exe[600];                                  // build/pc/java.exe; the replacement classes lie next to it, the library in build/library
    snprintf(exe, sizeof exe, "%s", argv[0]);
    char *here = slashes(exe), *end = strrchr(here, '/');
    if (end) *end = 0; else here = ".";
    if (!l.boot) {
        static const char *const jars[] = {"rt", "jsse", "jce", "charsets", "resources", "ext/localedata", "ext/sunjce_provider", "ext/zipfs"};
        int n = snprintf(boot, sizeof boot, "%s/overlay", here);
        for (unsigned i = 0; i < sizeof jars / sizeof *jars; ++i) n += snprintf(boot + n, sizeof boot - (size_t)n, ";%s/../library/jre/lib/%s.jar", here, jars[i]);
        l.boot = boot;
    }
    snprintf(home, sizeof home, "java.home=%s/../library/jre", here);
    start_property(home);
    char now[600];
    snprintf(folder_now, sizeof folder_now, "user.dir=%s", getcwd(now, sizeof now) ? slashes(now) : "/");
    start_property(folder_now);
    files_folder(folder_now + 9);
    launch_parse(argc, argv, &l);
    launch_run(&l);
}
