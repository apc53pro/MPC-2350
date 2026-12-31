// java.narm: its command line is the first line of /java/run.txt, or typed if there is no such file.
#include "console.h"
#include "files.h"
#include "jit.h"
#include "launch.h"
#include "start.h"
#include "plat.h"
#include "plat_board.h"
#include <stdio.h>
#include <string.h>

// The page store is independent of the firmware's executable JIT regions.
enum { LONGEST = 1000, WORDS = 200, FILES = 4, FRAMES = 928, STORE_KB = 2048 };
#define RUN_FILE "/java/run.txt"
#define EXAMPLE "Write there what to run, for example: -cp /java/classes Hello"

static char *words[WORDS] = {"java"};
static int count = 1;
static void insert(int at, char *line, const char *file) {        // the words of the text's first line, in front of words[at]
    char *p = line;
    if (!strncmp(p, "\xef\xbb\xbf", 3)) p += 3;         // Notepad's mark for UTF-8
    while (*p && *p != '\n' && *p != '\r') {
        if (*p == ' ' || *p == '\t') { *p++ = 0; continue; }
        if (count == WORDS) vm_fatal("%s has more than %d words", file, WORDS - 1);
        memmove(words + at + 1, words + at, (size_t)(count++ - at) * sizeof *words);
        words[at++] = p;
        while (*p && *p != '\n' && *p != '\r' && *p != ' ' && *p != '\t') ++p;
    }
    if (p - line > LONGEST) vm_fatal("the line in %s is longer than %d letters", file, LONGEST);
    *p = 0;
}
static char *next_text(void) {              // room for one more file's first line
    static char texts[FILES][LONGEST + 4];
    static int used;
    if (used == FILES) vm_fatal("more than %d files name what to run", FILES - 1);
    return texts[used++];
}
static bool read_words(int at, const char *file, bool needed) {
    char *text = next_text();
    int32_t n = board_read_start(file, text, LONGEST + 3);
    if (n == BOARD_NOT_THERE && !needed) return false;
    if (n < 0) vm_fatal("%s cannot be read: %s. " EXAMPLE, file, plat_error());
    text[n] = 0;
    insert(at, text, file);
    return true;
}
static void ask(void) {
    char name[PATH_BYTES], line[PATH_BYTES + 20];
    static char answer[LINE_MOST + 2];
    static const char title[] = "Java for the MPC-2350. What shall run? For example Hello, or -jar and a file:\n";
    plat_out(1, title, sizeof title - 1);
    for (uint32_t i = 0; plat_entry("/java", i, name, sizeof name) > 0; ++i) {
        size_t n = strlen(name);
        if (n > 4 && name[n - 4] == '.' && (name[n - 3] | 32) == 'j' && (name[n - 2] | 32) == 'a' && (name[n - 1] | 32) == 'r') plat_out(1, line, (uint32_t)snprintf(line, sizeof line, "  -jar %s\n", name));
    }
    while (count == 1) {
        int32_t n;
        plat_out(1, "java ", 5);
        while ((n = plat_in(answer, sizeof answer - 1)) < 0) plat_sleep(20000000);
        if (!n) plat_exit(0);
        answer[n] = 0;
        insert(1, answer, "the answer");
    }
}
static void put_in_files(void) {            // @name stands for the first line of /java/name.txt, as far as the main class
    for (int i = 1; i < count;) {
        if (words[i][0] == '@') {
            char file[PATH_BYTES];
            if ((size_t)snprintf(file, sizeof file, "/java/%s.txt", words[i] + 1) >= sizeof file) vm_fatal("%s is too long", words[i]);
            memmove(words + i, words + i + 1, (size_t)(--count - i) * sizeof *words);
            read_words(i, file, true);
        } else if (words[i][0] != '-' || !strcmp(words[i], "-jar")) return;
        else i += !strcmp(words[i], "-cp") || !strcmp(words[i], "-classpath") ? 2 : 1;
    }
}

int main(void) {
    static char boot[] = "/java/boot.jar", path[] = "/java/classes", library[] = "/java/lib/rt.jar;/java/lib/jsse.jar;/java/lib/jce.jar;/java/lib/charsets.jar;/java/lib/resources.jar;/java/lib/ext/localedata.jar;/java/lib/ext/sunjce_provider.jar;/java/lib/ext/zipfs.jar";
    plat_start();
    files_folder("/java");
    start_property("user.dir=/java");
    start_property("user.home=/java");
    start_property("java.io.tmpdir=/java");
    if (!read_words(1, RUN_FILE, false)) ask();
    else if (count == 1) vm_fatal("%s is empty. " EXAMPLE, RUN_FILE);
    put_in_files();
    Launch l = {.vm = {.frames = FRAMES, .store_kb = STORE_KB, .heap_max = 64u << 20,
                       .jit = 200, .jit_psram = JIT_PSRAM_BYTES, .swap_path = "/java/swap.bin"},
                .boot = boot, .path = path, .late = library, .full_paths = true};
    launch_parse(count, words, &l);
    launch_run(&l);
}
