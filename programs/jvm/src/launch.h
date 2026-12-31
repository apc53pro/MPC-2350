// The command line, for every platform: java [-Xsettings] -cp FOLDER[;FOLDER] Main [arguments], or java [-Xsettings] -jar FILE [arguments]
#ifndef LAUNCH_H
#define LAUNCH_H
#include "vm.h"
typedef struct {
    VmConfig vm;
    char *boot, *path, *late;                      // where classes are looked for, separated by ';', in this order
    const char *jar;                               // given with -jar: it names the main class. Then it is the path too
    const char *main_class;
    uint32_t count;
    const char *const *args;
    bool full_paths;                               // the platform knows no folder where relative paths begin
} Launch;
void launch_parse(int argc, char **argv, Launch *);     // over the defaults already there. argv[0] is not looked at
_Noreturn void launch_run(const Launch *);              // cuts the lists up
#endif
