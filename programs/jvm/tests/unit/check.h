// A tiny test frame: each test runs in its own process, so a test may end the program.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/vm.h"
#include "../../src/plat.h"
#include "../../src/mem.h"
typedef struct { const char *name; void (*run)(void); int status; const char *message; } Test;     // expected end
#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
extern const Test tests[];
extern const int test_count;
int main(int argc, char **argv) {
    plat_start();
    if (argc < 2) {
        for (int i = 0; i < test_count; ++i) printf("%s\t%d\t%s\n", tests[i].name, tests[i].status, tests[i].message ? tests[i].message : "");
        return 0;
    }
    for (int i = 0; i < test_count; ++i) if (!strcmp(tests[i].name, argv[1])) { tests[i].run(); return 0; }
    return 3;
}
