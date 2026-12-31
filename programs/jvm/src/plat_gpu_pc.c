// The PC's GPU: tools/screen.cpp in a process of its own, behind a pipe.
#include "plat.h"
#include "input.h"
#include "vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

const char *plat_screen;                            // -Xscreen
static HANDLE to_gpu, from_gpu;
static int back = 1;                                // without a helper
static uint8_t waiting[1 << 16];                    // requests not sent yet: a pipe is slow for small pieces
static uint32_t used;

static bool started(void) {
    static bool tried;
    if (tried || !plat_screen) return to_gpu != NULL;
    tried = true;
    char exe[MAX_PATH], line[2 * MAX_PATH + 100];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    char *end = strrchr(exe, '\\');
    snprintf(end ? end + 1 : exe, 12, "screen.exe");
    snprintf(line, sizeof line, "\"%s\" \"%s\"", exe, plat_screen);
    SECURITY_ATTRIBUTES open = {.nLength = sizeof open, .bInheritHandle = TRUE};
    HANDLE its_in, its_out;
    STARTUPINFOA s = {.cb = sizeof s, .dwFlags = STARTF_USESTDHANDLES, .hStdError = GetStdHandle(STD_ERROR_HANDLE)};
    PROCESS_INFORMATION p;
    if (!CreatePipe(&its_in, &to_gpu, &open, 1 << 20) || !CreatePipe(&from_gpu, &its_out, &open, 1 << 16)) vm_fatal("no pipe for the screen");
    SetHandleInformation(to_gpu, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(from_gpu, HANDLE_FLAG_INHERIT, 0);
    s.hStdInput = its_in; s.hStdOutput = its_out;
    if (!CreateProcessA(exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &s, &p)) vm_fatal("%s cannot be started", exe);
    CloseHandle(its_in); CloseHandle(its_out); CloseHandle(p.hThread); CloseHandle(p.hProcess);
    return true;
}
static void flush(void) {
    for (uint32_t at = 0; at < used;) {
        DWORD n;
        if (!WriteFile(to_gpu, waiting + at, used - at, &n, NULL)) vm_fatal("the screen has ended");
        at += n;
    }
    used = 0;
}
static void send(uint32_t command, const void *a, uint32_t a_bytes, const void *b, uint32_t b_bytes) {
    uint32_t head[2] = {command, a_bytes + b_bytes};
    if (used + 8 + a_bytes + b_bytes > sizeof waiting) flush();
    memcpy(waiting + used, head, 8); used += 8;
    if (a_bytes) memcpy(waiting + used, a, a_bytes);
    used += a_bytes;
    if (b_bytes) memcpy(waiting + used, b, b_bytes);
    used += b_bytes;
}
static void take(void *to, uint32_t bytes) {
    for (uint32_t at = 0; at < bytes;) {
        DWORD n;
        if (!ReadFile(from_gpu, (char *)to + at, bytes - at, &n, NULL) || !n) vm_fatal("the screen has ended");
        at += n;
    }
}
static int answer(void *to, uint32_t bytes) {
    int32_t head[2];
    flush();
    take(head, 8);
    if ((uint32_t)head[1] != bytes) vm_fatal("the screen answers %d bytes, not %u", head[1], bytes);
    if (bytes) take(to, bytes);
    return head[0];
}
static bool lost, dirty;
bool plat_window_dirty(void) { bool was = dirty; dirty = false; return was; }
bool plat_gpu_lost(void) { bool was = lost; lost = false; return was; }
int plat_gpu(unsigned command, const uint32_t *args, unsigned words) {
    if (command == GPU_LOSE) lost = dirty = true;           // for tests: as if another program had the screen
    if (started()) { send(command, args, words * 4, NULL, 0); return answer(NULL, 0); }
    if (command == GPU_BACK) return back;
    if (command == GPU_PRESENT) back ^= 1;
    return 0;
}
int plat_gpu_write(uint32_t at, const void *from, uint32_t bytes) {
    if (started()) send(GPU_WRITE, &at, 4, from, bytes);
    return 0;
}
int plat_gpu_read(uint32_t at, void *to, uint32_t bytes) {
    uint32_t args[2] = {at, bytes};
    if (started()) { send(GPU_READ, args, 8, NULL, 0); return answer(to, bytes); }
    memset(to, 0, bytes);
    return 0;
}
void plat_window(bool open) { (void)open; }
void plat_gpu_statistics(void) {
    uint32_t v[6];
    if (!to_gpu) return;
    send(GPU_STATISTICS, NULL, 0, NULL, 0);
    answer(v, sizeof v);
    char line[300];
    plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "[screen] %u frames, %u passes, %u records, %u copies, %u KB sent, %u KB read back\n", v[0], v[1], v[2], v[3], v[4] / 1024, v[5] / 1024));
}

// ---- -Xkeys=FILE: lines "FRAME key NAME down|repeat|up", "FRAME mouse X Y" (from the picture's upper left), "FRAME button N down|up",
// "FRAME wheel N", "FRAME text LETTERS", "FRAME close" and "FRAME lost", in the order of the frames ----

const char *plat_keys;
static void typed(InputEvent *e, char c) {          // the key for it
    for (int key = 1; key < INPUT_KEYS; ++key) if (input_character(key, false) == (uint8_t)c || input_character(key, true) == (uint8_t)c) { e->code = (uint16_t)key; e->character = (uint8_t)c; return; }
    vm_fatal("%s: no key types '%c'", plat_keys, c);
}
bool plat_input(uint32_t frame, InputEvent *e) {
    static FILE *file;
    static char line[300];
    static const char *rest;                   // rest: letters still to be typed
    static bool waiting, up;
    static int at_x = 320, at_y = 239;              // where input.c starts
    if (!plat_keys) return false;
    if (!file && !(file = fopen(plat_keys, "r"))) vm_fatal("%s cannot be read", plat_keys);
    memset(e, 0, sizeof *e);
    if (rest) {
        typed(e, *rest);
        e->down = !up;
        if (up) { e->character = 0; if (!*++rest) rest = NULL; }
        up = !up;
        return true;
    }
    if (!waiting && !fgets(line, sizeof line, file)) return false;
    unsigned when;
    int start, a, b;
    char what[20], name[40], way[10];
    line[strcspn(line, "\r\n")] = 0;
    if (sscanf(line, "%u %19s %n", &when, what, &start) < 2) vm_fatal("%s: bad line \"%s\"", plat_keys, line);
    if ((waiting = when > frame)) return false;
    const char *p = line + start;
    if (!strcmp(what, "text")) { rest = *p ? p : NULL; return plat_input(frame, e); }
    if (!strcmp(what, "lost")) { plat_gpu(GPU_LOSE, NULL, 0); return plat_input(frame, e); }
    if (!strcmp(what, "close")) { e->kind = INPUT_CLOSE; return true; }
    if (!strcmp(what, "key") && sscanf(p, "%39s %9s", name, way) == 2 && input_key(name) >= 0) {
        e->code = (uint16_t)input_key(name); e->down = strcmp(way, "up");
        e->repeat = !strcmp(way, "repeat");
        if (e->down) e->character = input_character(e->code, input_down(42) || input_down(54));
        return true;
    }
    if (!strcmp(what, "mouse") && sscanf(p, "%d %d", &a, &b) == 2) { e->kind = INPUT_MOVE; e->x = (int16_t)(a - at_x); e->y = (int16_t)(b - at_y); at_x = a; at_y = b; return true; }
    if (!strcmp(what, "button") && sscanf(p, "%d %9s", &a, way) == 2) { e->kind = INPUT_BUTTON; e->code = (uint16_t)a; e->down = !strcmp(way, "down"); return true; }
    if (!strcmp(what, "wheel") && sscanf(p, "%d", &a) == 1) { e->kind = INPUT_WHEEL; e->wheel = (int16_t)a; return true; }
    vm_fatal("%s: bad line \"%s\"", plat_keys, line);
}
