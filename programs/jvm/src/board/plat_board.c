// The MPC-2350's side of plat.h: calls into its firmware (native_abi.h), files on the SD card, and the jar in flash.
#include "plat_board.h"
#include "console.h"
#include "files.h"
#include "input.h"
#include "jit.h"
#include "mem.h"
#include "plat.h"
#include <stdio.h>

typedef struct Context Context;
typedef int (*Submit)(Context *, unsigned, const uint32_t *, unsigned);
typedef struct {
    uint32_t header[4];
    Submit invoke;
    void (*yield)(Context *, unsigned);
    void (*exit)(Context *, int);
    const void *(*interface)(Context *, unsigned number, unsigned version, unsigned least);
} Api;
typedef struct { uint32_t header[2]; Submit submit; } Device;
typedef struct { uint32_t header[2]; int (*key_down)(Context *, unsigned); int (*poll_event)(Context *, BoardKey *); } Keyboard;
typedef struct { uint32_t header[2]; int (*state)(Context *, uint32_t *); int (*poll_event)(Context *, BoardMouse *); } Mouse;
typedef struct { uint32_t bytes; uint16_t major, minor; uint32_t (*status)(Context *); int (*voices)(Context *, void *, uint32_t); } Audio;
struct Context {
    uint32_t header[2];
    const Api *api;
    uint32_t memory[7];
    volatile uint32_t *yield_requested;
    uint32_t capabilities[2];
    const Keyboard *keyboard;
    const Device *gpu;
    const void *audio;
    const Device *file;
};
_Static_assert(offsetof(Context, gpu) == 56 && offsetof(Context, file) == 64, "the firmware's context");
register Context *context __asm__("r10");

bool board_code_write(const uint16_t *destination, const void *source, uint32_t bytes) {
    uint32_t a[] = {(uint32_t)destination, (uint32_t)source, bytes};
    return context->api->invoke(context, NARM_CODE_WRITE_ID, a, 3) == 0;
}

enum { MOUSE_INTERFACE = 0x101, AUDIO_INTERFACE = 0x700, SERVICE_MILLIS = 1, SERVICE_MICROS = 2, SERVICE_SLEEP = 4, SERVICE_FOCUS = 9, SERVICE_EVENT = 12 };
enum { EVENT_FOCUS_GAINED = 1, EVENT_CLOSE = 3, EVENT_REDRAW = 5 };
enum { FILE_CREATE = 2, FILE_REMOVE = 3, FILE_RENAME = 4, FILE_SIZE = 5, FILE_READ = 6, FILE_WRITE = 7, FILE_MAKE_FOLDER = 8, FILE_REMOVE_FOLDER = 9, FILE_ENTRY = 10, SD_CARD = 1 };
enum { HANDLE_OPEN = 11, HANDLE_READ = 12, HANDLE_WRITE = 13, HANDLE_SYNC = 14, HANDLE_CLOSE = 15 };       // since API 1.23
enum { OPEN_READ = 1, OPEN_WRITE = 2, OPEN_CREATE = 4, OPEN_EMPTY = 8 };
static uint32_t service(unsigned id) { return (uint32_t)context->api->invoke(context, id, 0, 0); }
static void sleep_ms(uint32_t ms) { context->api->invoke(context, SERVICE_SLEEP, &ms, 1); }
int board_gpu(unsigned command, const uint32_t *args, unsigned words) { return context->gpu->submit(context, command, args, words); }
bool board_key(BoardKey *k) { return context->keyboard->poll_event(context, k) == 1; }
bool board_key_held(unsigned key) { return context->keyboard->key_down(context, key) > 0; }
static const Mouse *mouse(void) {
    static const Mouse *m;
    if (!m) m = context->api->interface(context, MOUSE_INTERFACE, 1, 0);
    return m;
}
bool board_mouse(BoardMouse *e) { return mouse() && mouse()->poll_event(context, e) == 1; }
bool board_mouse_there(void) { uint32_t state[4] = {0}; return mouse() && mouse()->state(context, state) == 0 && state[3] & 1; }
const char *board_voices(void *table, uint32_t count) {
    static const Audio *audio;
    if (!audio) audio = context->api->interface(context, AUDIO_INTERFACE, 2, 0);
    if (!audio) return "the firmware has no table of voices";
    if (count && audio->status(context) != 3) return "the firmware's sound does not run";
    return audio->voices(context, table, count) ? "the firmware refused the table of voices" : NULL;
}
bool board_focused(void) { return (int)service(SERVICE_FOCUS) > 0; }

// ---- memory ----

enum { ARENA = 6420 * 1024, FAST_PAGES = 48 };
static uint64_t arena[ARENA / 8];
VM_FAST uint64_t fast_pages[FAST_PAGES * PAGE / 8];
static uint32_t arena_used;
void *plat_ram(uint32_t bytes) {
    bytes = (bytes + 7) & ~7u;
    if (bytes > ARENA - arena_used) vm_fatal("%u KB more memory is needed, and %u KB are left", bytes / 1024 + 1, (ARENA - arena_used) / 1024);
    void *p = (uint8_t *)arena + arena_used;
    arena_used += bytes;
    return p;
}
uint32_t plat_ram_left(void) { return ARENA - arena_used; }
void *plat_fast_ram(uint32_t bytes) { return bytes <= sizeof fast_pages ? fast_pages : NULL; }

enum { STACK_SPARE_BYTES = 9 * 1024 };                                  // loading and linking the last class takes about 2 KB of it
static uintptr_t stack_top;
bool plat_stack_low(void) { char here; return stack_top - (uintptr_t)&here > C_STACK_BYTES - STACK_SPARE_BYTES; }

// ---- time ----

// The firmware counts milliseconds in 32 bits (49 days) and microseconds in 32 bits (71 minutes), of the same clock.
uint64_t plat_nanos(void) {
    static uint32_t last, turns;
    uint32_t ms = service(SERVICE_MILLIS), us = service(SERVICE_MICROS);
    if (ms < last) ++turns;
    last = ms;
    uint64_t rough = ((uint64_t)turns << 32 | ms) * 1000;
    return (rough + (uint64_t)(int64_t)(int32_t)(us - (uint32_t)rough)) * 1000;      // the time near the milliseconds that ends in these 32 bits
}
static int64_t started_at;                  // the date, in milliseconds since 1970, when plat_nanos was 0
int64_t plat_millis(void) { return started_at + (int64_t)(plat_nanos() / 1000000); }
void plat_sleep(uint64_t nanos) {
    uint64_t left = (nanos + 999999) / 1000000;
    while (left) {
        uint32_t part = left < 50 ? (uint32_t)left : 50;
        plat_poll();
        sleep_ms(part);
        left -= part;
    }
}

// ---- files: most calls name the file again; the swap file and some that are read stay open, if the firmware can do that ----

enum { CLOSED = -1, ON_CARD, IN_FLASH };
#define FLASH_PATH "/java/boot.jar"                                     // so the jar in flash is a file too
const uint8_t *asset_pack __attribute__((section(".data"))) = NULL;     // the loader puts the jar's address here
static const char *removed_at_end;
static int32_t removed_handle;
static int last_error;

// Without a card the firmware takes four seconds to say so. Once it has, it is not asked again.
enum { NO_CARD = -2 };
static bool card_gone;
static void own_card(void);
static int call_card(unsigned command, const uint32_t *args, unsigned words) {
    if (command != FILE_SIZE && command != FILE_READ && command != FILE_ENTRY && command != HANDLE_OPEN) own_card();
    if (card_gone) return NO_CARD;
    int result = context->file->submit(context, command, args, words);
    if (result == NO_CARD) card_gone = true;
    return result;
}
static int file(unsigned command, const char *path, const void *memory, uint32_t at, uint32_t bytes) {
    uint32_t a[5] = {(uint32_t)path, (uint32_t)memory, at, bytes, SD_CARD};
    return last_error = call_card(command, a, 5);
}
static int card_size(const char *path, uint32_t *size) {
    uint32_t a[3] = {(uint32_t)path, SD_CARD, (uint32_t)size};
    return last_error = call_card(FILE_SIZE, a, 3);
}
static bool name_only(unsigned command, const char *path) {     // the firmware gives no reason for a failure
    uint32_t a[2] = {(uint32_t)path, SD_CARD};
    return call_card(command, a, 2) == 1;
}
const char *plat_error(void) {
    static char text[40];
    switch (last_error) {
    case NO_CARD: return "no card (-2)";
    case -3: return "not on the card (-3)";
    case -4: return "it cannot be opened (-4)";
    case 0: return "the card is full or failing";
    }
    snprintf(text, sizeof text, last_error < 0 ? "error %d" : "only %d bytes", last_error);
    return text;
}

// ---- files that stay open. A result of STALE: the card was away, and whatever there is now, no old handle works any more. ----

enum { STALE = -2, FAILED = -6, NO_PIECE = -7 };
static bool keeps_files(void) { return context->api->header[1] >> 16 >= 23; }
static int32_t with_handle(unsigned command, int32_t handle, const void *memory, uint32_t at, uint32_t bytes) {
    if (card_gone) return NO_CARD;
    uint32_t a[4] = {(uint32_t)handle, (uint32_t)memory, at, bytes};
    unsigned words = command == HANDLE_READ || command == HANDLE_WRITE ? 4 : 1;
    int result = context->file->submit(context, command, a, words);
    if (result != FAILED || command == HANDLE_CLOSE) return result;
    uint32_t size;                          // a card that was pulled is only noticed by a call with a path; then the handle is stale
    if (card_size("/java", &size) == NO_CARD) return NO_CARD;
    return context->file->submit(context, command, a, words);
}
static int32_t card_open(const char *path, uint32_t flags, uint32_t reserve) {
    uint32_t a[3] = {(uint32_t)path, flags, reserve};
    return last_error = call_card(HANDLE_OPEN, a, 3);
}
static void card_close(int32_t handle) { with_handle(HANDLE_CLOSE, handle, NULL, 0, 0); }

// Three files that are read again and again, by path.
enum { HELD = 3 };
static struct { int32_t handle; uint32_t used; char path[PATH_BYTES]; } held[HELD];
static char read_last[PATH_BYTES];          // read by its path; the next time in a row it is opened
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool same(const char *a, const char *b) { while (*a && lower(*a) == lower(*b)) ++a, ++b; return lower(*a) == lower(*b); }
static int held_find(const char *path) { for (int i = 0; i < HELD; ++i) if (held[i].handle && same(held[i].path, path)) return i; return -1; }
static void held_drop(const char *path) {   // NULL: all. Before anything that changes a file: the firmware refuses it while the file is open
    for (int i = 0; i < HELD; ++i) if (held[i].handle && (!path || same(held[i].path, path))) { card_close(held[i].handle); held[i].handle = 0; }
    if (!path || same(read_last, path)) read_last[0] = 0;
}
static int32_t held_read(const char *path, void *to, uint32_t at, uint32_t bytes) {
    static uint32_t uses;
    if (!keeps_files() || !bytes) return file(FILE_READ, path, to, at, bytes);
    int i = held_find(path);
    if (i < 0 && same(read_last, path)) {
        i = 0;
        for (int k = 1; k < HELD; ++k) if (!held[k].handle ? held[i].handle : held[i].handle && held[k].used < held[i].used) i = k;
        if (held[i].handle) card_close(held[i].handle);
        int32_t handle = card_open(path, OPEN_READ, 0);
        held[i].handle = handle > 0 ? handle : 0;
        if (handle > 0) strcpy(held[i].path, path); else { read_last[0] = 0; return file(FILE_READ, path, to, at, bytes); }
    }
    if (i >= 0) {
        held[i].used = ++uses;
        int32_t n = with_handle(HANDLE_READ, held[i].handle, to, at, bytes);
        if (n != STALE) return last_error = n;
        held_drop(NULL);
    } else if (strlen(path) < PATH_BYTES) strcpy(read_last, path);
    return file(FILE_READ, path, to, at, bytes);
}

// The computer has no clock with a date. This file keeps the date from one program to the next; the time between them is lost.
#define CLOCK "/java/clock.txt"
enum { CLOCK_DIGITS = 13, CLOCK_WAIT = 600000 };
static uint32_t clock_time;
static void clock_read(void) {
    char text[CLOCK_DIGITS + 2];
    int n = file(FILE_READ, CLOCK, text, 0, sizeof text), i = 0;
    int64_t t = 0, now = (int64_t)BUILD_SECONDS * 1000;
    for (; i < n && i <= CLOCK_DIGITS && text[i] >= '0' && text[i] <= '9'; ++i) t = t * 10 + text[i] - '0';
    if (i == CLOCK_DIGITS && t > now && t < 4102444800000) now = t;         // before 2100
    started_at = now - (int64_t)(plat_nanos() / 1000000);
    clock_time = service(SERVICE_MILLIS);
}
static void clock_write(void) {
    held_drop(CLOCK);
    char text[CLOCK_DIGITS + 1];
    int64_t t = plat_millis();
    text[CLOCK_DIGITS] = '\n';
    for (int i = CLOCK_DIGITS; i--; t /= 10) text[i] = (char)('0' + t % 10);
    if (file(FILE_WRITE, CLOCK, text, 0, sizeof text) < 0 && !card_gone && name_only(FILE_CREATE, CLOCK)) file(FILE_WRITE, CLOCK, text, 0, sizeof text);
}

bool plat_is_folder(const char *path) {
    PathKind kind;
    uint32_t size;
    return !plat_path(path, &kind, &size) && kind == PATH_FOLDER;
}
bool plat_open(PlatFile *f, const char *path, bool write) {
    if (!strcmp(path, FLASH_PATH)) {
        const uint8_t *jar = *(const uint8_t *volatile *)&asset_pack;       // the compiler must not take the NULL above for its value
        if (!jar) return false;
        uint32_t size;
        memcpy(&size, jar, 4);
        *f = (PlatFile){IN_FLASH, size, path};
        return true;
    }
    if (strlen(path) >= PATH_BYTES) { last_error = -4; return false; }
    uint32_t size = 0;
    if (write) {
        name_only(FILE_REMOVE, path);
        if (!name_only(FILE_CREATE, path)) { if (card_size(path, &size) != NO_CARD) last_error = 0; return false; }
        removed_at_end = path;
    } else {
        if (card_size(path, &size)) return false;
    }
    *f = (PlatFile){ON_CARD, size, path};
    return true;
}

// The swap file has a mark at its start: after the card was away, it must be there again.
static PlatFile *swap;                      // once it has its mark
static uint32_t swap_seen;                  // when it was read or written last, in milliseconds
static bool swap_marked(PlatFile *f, uint32_t *mark) {      // writes it, and lets the card know what it has
    memset(mark, 0, SWAP_START);
    plat_random(&f->mark, 4);
    mark[0] = f->mark;
    int32_t n = f->handle ? with_handle(HANDLE_WRITE, f->handle, mark, 0, SWAP_START) : file(FILE_WRITE, f->path, mark, 0, SWAP_START);
    if (n == SWAP_START && (!f->handle || !with_handle(HANDLE_SYNC, f->handle, NULL, 0, 0))) {
        f->saved = SWAP_START;
        swap = f->handle ? f : NULL;
        swap_seen = service(SERVICE_MILLIS);
        return true;
    }
    last_error = n == NO_CARD ? NO_CARD : 0;
    return false;
}
bool plat_open_swap(PlatFile *f, const char *path, uint32_t *room) {
    static const uint32_t sizes[] = {256u << 20, 128u << 20, 0};
    if (!keeps_files()) {
        if (!plat_open(f, path, true) || !swap_marked(f, room)) return false;
        f->size = SWAP_START;
        return true;
    }
    for (int i = 0; i < 3; ++i) {
        int32_t handle = card_open(path, OPEN_READ | OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, sizes[i]);
        if (handle == NO_PIECE) continue;
        if (handle <= 0) { if (handle != NO_CARD) last_error = 0; return false; }
        *f = (PlatFile){.fd = ON_CARD, .size = sizes[i] ? sizes[i] : SWAP_START, .path = path, .handle = handle};
        removed_at_end = path;
        removed_handle = handle;
        return swap_marked(f, room);
    }
    return false;
}
void plat_swap_text(const PlatFile *f, char *to, uint32_t size) {
    snprintf(to, size, "%u MB%s, %s", (unsigned)(f->size >> 20), f->size >= 128u << 20 ? " reserved" : "", f->handle ? "open" : "by path");
}
static int32_t swap_call(unsigned command, PlatFile *f, const void *memory, uint32_t at, uint32_t bytes) {
    int32_t n = with_handle(command, f->handle, memory, at, bytes);
    if (n >= 0) swap_seen = service(SERVICE_MILLIS);
    if (n != STALE) return n;
    card_close(f->handle);
    int32_t handle = card_open(f->path, OPEN_READ | OPEN_WRITE, 0);
    removed_handle = handle > 0 ? handle : 0;
    if (handle <= 0 && handle == NO_CARD) return handle;
    uint32_t found = ~f->mark;
    if (handle > 0) with_handle(HANDLE_READ, handle, &found, 0, 4);
    if (found != f->mark) {
        if (handle > 0) card_close(handle);
        removed_at_end = NULL;              // it is somebody else's
        removed_handle = 0;
        card_gone = true;                   // nothing more is written to it
        vm_fatal("the card was changed. The memory of the program was on the other one");
    }
    f->handle = handle;
    swap_seen = service(SERVICE_MILLIS);
    return with_handle(command, handle, memory, at, bytes);
}
// Before a call that changes something by its path: is it still the same card? Nobody exchanges it in less than a fifth of a second.
static void own_card(void) {
    uint32_t mark, size;
    if (!swap || card_gone || service(SERVICE_MILLIS) - swap_seen < 200) return;
    swap_seen = service(SERVICE_MILLIS);
    if (card_size("/java", &size) != NO_CARD) swap_call(HANDLE_READ, swap, &mark, 0, 4);       // only a call with a path looks for the card
}
bool plat_read(PlatFile *f, uint64_t at, void *to, uint32_t bytes) {
    if (at + bytes > f->size) { last_error = 0; return false; }
    if (f->fd == IN_FLASH) { memcpy(to, asset_pack + 4 + at, bytes); return true; }
    if (f->handle) return (last_error = swap_call(HANDLE_READ, f, to, (uint32_t)at, bytes)) == (int)bytes;
    return !bytes || held_read(f->path, to, (uint32_t)at, bytes) == (int)bytes;
}
bool plat_write(PlatFile *f, uint64_t at, const void *from, uint32_t bytes) {
    if (f->handle) {
        if ((last_error = swap_call(HANDLE_WRITE, f, from, (uint32_t)at, bytes)) != (int)bytes) { if (last_error == FAILED) last_error = 0; return false; }
        if (at + bytes > f->saved) {        // the card notes how far a file is written only now, and must know it if it is pulled
            for (int32_t handle; handle = f->handle, true;) {
                if ((last_error = swap_call(HANDLE_SYNC, f, NULL, 0, 0))) return false;
                if (f->handle == handle) break;
                if ((last_error = swap_call(HANDLE_WRITE, f, from, (uint32_t)at, bytes)) != (int)bytes) return false;   // the card was away before it knew
            }
            f->saved = (uint32_t)(at + bytes);
        }
    } else if (file(FILE_WRITE, f->path, from, (uint32_t)at, bytes) != (int)bytes) return false;
    if (at + bytes > f->size) f->size = at + bytes;
    return true;
}
void plat_close(PlatFile *f) { f->fd = CLOSED; }

// ---- files by path, for Java programs ----

enum { CANNOT_OPEN = -4, NO_SUCH_PLACE = -5, NOT_THERE = -3 };
#define SWAP "/java/swap.bin"
#define LOG "/java/out.txt"
static bool ours(const char *path) { return same(path, SWAP) || same(path, LOG); }       // the VM writes them itself
static const uint8_t *flash_jar(const char *path) { return same(path, FLASH_PATH) ? *(const uint8_t *volatile *)&asset_pack : NULL; }
static int reason(int result) { return result == NO_CARD ? E_DEVICE : result == NOT_THERE ? E_MISSING : E_IO; }

// The firmware does not tell folders from files. A folder cannot be opened for writing. A file can, and then has no place after its end; nothing is written.
int plat_path(const char *path, PathKind *kind, uint32_t *size) {
    const uint8_t *jar = flash_jar(path);
    *size = 0;
    *kind = PATH_NONE;
    if (ours(path)) return E_BUSY;
    *kind = PATH_FILE;
    if (jar) { memcpy(size, jar, 4); return 0; }
    if (!path[1]) { *kind = PATH_FOLDER; return 0; }
    int result = card_size(path, size);
    if (result == NOT_THERE) { *kind = PATH_NONE; return 0; }
    if (result) { *kind = PATH_NONE; return reason(result); }
    if (*size > INT32_MAX) return E_LARGE;
    if (*size % 512 || held_find(path) >= 0) return 0;        // a folder has whole sectors, and is not open
    char start[2] = "", name[4];
    result = file(FILE_WRITE, path, start, 0xffffffff, 1);
    if (result == NO_SUCH_PLACE) return 0;
    if (result != CANNOT_OPEN) return reason(result);
    int32_t first = plat_entry(path, 0, name, sizeof name);         // a folder, or a file that must not be written
    if (first < 0) return -first;
    if (!first) {
        int n = file(FILE_READ, path, start, 0, 2);
        if (n < 0) return reason(n);
        if (n < 2 || !(!memcmp(start, ". ", 2) || !start[0] || start[0] == 5)) return 0;        // what an empty folder starts with, on FAT32 and exFAT
    }
    *kind = PATH_FOLDER;
    *size = 0;
    return 0;
}
int32_t plat_read_at(const char *path, uint32_t at, void *to, uint32_t bytes) {
    const uint8_t *jar = flash_jar(path);
    if (jar) {
        uint32_t size;
        memcpy(&size, jar, 4);
        uint32_t n = at >= size ? 0 : size - at < bytes ? size - at : bytes;
        memcpy(to, jar + 4 + at, n);
        return (int32_t)n;
    }
    if (ours(path)) return -E_BUSY;
    int n = held_read(path, to, at, bytes);
    return n < 0 ? -reason(n) : n;
}
int plat_write_at(const char *path, uint32_t at, const void *from, uint32_t bytes) {
    if (flash_jar(path) || ours(path)) return E_BUSY;
    held_drop(path);
    int n = file(FILE_WRITE, path, from, at, bytes);
    return n == (int)bytes ? 0 : n >= 0 ? E_FULL : reason(n);
}
static int why(const char *path, bool new_name) {   // after a call that only said no
    uint32_t size;
    char folder[PATH_BYTES];
    if (card_gone || card_size("/java", &size) == NO_CARD) return E_DEVICE;
    if (!new_name) return E_IO;
    for (const char *p = path; *p; ++p) if (strchr("\"*:<>?\\|", *p) || *p < ' ') return E_INVALID;
    strcpy(folder, path);
    *strrchr(folder, '/') = 0;
    return *folder && card_size(folder, &size) == NOT_THERE ? E_MISSING : E_FULL;
}
static int change(unsigned command, const char *path, bool new_name) {
    if (flash_jar(path) || ours(path)) return E_BUSY;
    held_drop(path);
    return name_only(command, path) ? 0 : why(path, new_name);
}
int plat_create(const char *path) { return change(FILE_CREATE, path, true); }
int plat_remove(const char *path) { return change(FILE_REMOVE, path, false); }
int plat_make_folder(const char *path) { return change(FILE_MAKE_FOLDER, path, true); }
int plat_remove_folder(const char *path) { return change(FILE_REMOVE_FOLDER, path, false); }
int plat_rename(const char *from, const char *to) {
    uint32_t a[3] = {(uint32_t)from, (uint32_t)to, SD_CARD};
    if (flash_jar(from) || ours(from) || flash_jar(to) || ours(to)) return E_BUSY;
    held_drop(NULL);                        // from may be a folder above some
    return call_card(FILE_RENAME, a, 3) == 1 ? 0 : why(to, true);
}
int32_t plat_entry(const char *folder, uint32_t index, char *name, uint32_t size) {
    uint32_t length, type, a[7] = {(uint32_t)folder, index, (uint32_t)name, size, (uint32_t)&length, (uint32_t)&type, SD_CARD};
    int result = last_error = call_card(FILE_ENTRY, a, 7);
    return result < 0 ? -reason(result) : result ? 1 : 0;
}
void plat_random(void *to, uint32_t bytes) {        // splitmix, from the clock and what the calls before left
    static uint64_t state;
    for (uint32_t i = 0; i < bytes; ++i) {
        state = (state ^ service(SERVICE_MICROS)) + 0x9e3779b97f4a7c15u;
        uint64_t z = (state ^ state >> 30) * 0xbf58476d1ce4e5b9u;
        z = (z ^ z >> 27) * 0x94d049bb133111ebu;
        ((uint8_t *)to)[i] = (uint8_t)(z >> 56);
    }
}

int32_t board_read_start(const char *path, void *to, uint32_t most) { return file(FILE_READ, path, to, 0, most); }

// ---- text ----

enum { ESCAPE = 0x29 };
enum { LOG_MOST = 1024 * 1024, LOG_WAIT = 2000 };                       // bytes; milliseconds until text is on the card
static char log_buffer[4096];
static uint32_t log_used, log_written, log_time;
static bool log_full, log_gap;
static void log_flush(void) {
    if (!log_used || card_gone) return;
    int done = file(FILE_WRITE, LOG, log_buffer, log_written, log_used);
    if (done > 0) {                         // what was not written stays for the next time
        log_written += (uint32_t)done;
        log_used -= (uint32_t)done;
        memmove(log_buffer, log_buffer + done, log_used);
    } else if (card_gone) {
        static const char text[] = "\njava: " LOG " ends here: no card (-2)\n";
        console_write(2, text, sizeof text - 1);
    }
}
static void log_text(const void *bytes, uint32_t count);
void plat_start(void) {
    char here;
    uint32_t size;
    stack_top = (uintptr_t)&here;
    if (card_size(LOG, &size) != NO_CARD) name_only(FILE_CREATE, LOG);      // creating alone would not say that there is no card
    clock_read();
    if (!keeps_files()) {
        static const char text[] = "[files] this firmware keeps no files open\n";
        log_text(text, sizeof text - 1);
    }
}
static void log_add(const void *bytes, uint32_t count) {
    if (log_gap && log_used < sizeof log_buffer / 2) {
        log_gap = false;
        log_add("\n[some text is missing here]\n", 29);
    }
    for (const char *p = bytes; count;) {
        uint32_t n = sizeof log_buffer - log_used;
        if (!n) { log_gap = !card_gone; return; }       // the card failed; plat_poll tries again
        if (n > count) n = count;
        memcpy(log_buffer + log_used, p, n);
        log_used += n; p += n; count -= n;
        if (log_used == sizeof log_buffer) log_flush();
    }
}
static void log_text(const void *bytes, uint32_t count) {
    if (log_full) return;
    uint32_t used = log_written + log_used, room = used < LOG_MOST ? LOG_MOST - used : 0;
    log_add(bytes, count < room ? count : room);
    if (count > room) {
        log_full = true;
        log_add("\n[the log is full]\n", 19);
    }
}
void plat_out(int stream, const void *bytes, uint32_t count) { console_write(stream, bytes, count); log_text(bytes, count); }
static bool closed, window;
void plat_window(bool open) {
    window = open;
    if (open) { board_input_clear(); board_window(); }
    else console_lost();              // the window's pictures lie where the letters were
}
void board_events(void) {
    for (uint32_t e; (e = service(SERVICE_EVENT));) {
        if (e == EVENT_FOCUS_GAINED || e == EVENT_REDRAW) console_lost();
        if (e == EVENT_FOCUS_GAINED && window) { board_lost(); board_let_go(); }       // keys: plat_input sees which are still held
        if (e == EVENT_REDRAW && window) board_repaint();
        if (e == EVENT_CLOSE) closed = true;
    }
}
static uint32_t attended;
static void attend(uint32_t now) {          // what must go on in any case
    attended = now;
    board_events();
    if (closed) {                           // the firmware leaves 250 ms
        files_end();                        // at most four blocks
        log_add("closed\n", 7);
        plat_exit(1);
    }
    if (now - log_time >= LOG_WAIT) { log_time = now; log_flush(); }
    if (now - clock_time >= CLOCK_WAIT) { clock_time = now; clock_write(); }
}
void board_attend(void) { uint32_t now = service(SERVICE_MILLIS); if (now - attended >= 20) attend(now); }
void board_log_now(void) { log_flush(); }
void board_wait(void) { do { sleep_ms(20); attend(service(SERVICE_MILLIS)); } while (!board_focused()); }
void plat_poll(void) {
    static uint32_t last;
    uint32_t now = service(SERVICE_MILLIS);
    if (now - last < 20) return;
    last = now;
    attend(now);
    if (window) {
        input_poll(0);                      // the firmware keeps only 32 events
        board_pointer(now);
    }
    else console_poll(now);
}

static char typed[LINE_MOST + 1];           // a line and its end
static uint32_t typed_used, typed_given;
static bool typed_end;
uint32_t plat_in_ready(void) {
    if (typed_given == typed_used && !typed_end && !window) {
        int32_t n = console_line(typed);
        if (n == CONSOLE_END) typed_end = true;
        if (n < 0) return 0;
        typed[n] = '\n';
        typed_used = (uint32_t)n + 1;
        typed_given = 0;
        log_text(typed, typed_used);
    }
    return typed_used - typed_given;
}
int32_t plat_in(void *bytes, uint32_t count) {
    uint32_t n = plat_in_ready();
    if (!n) { bool end = typed_end; typed_end = false; return end ? 0 : -1; }
    if (n > count) n = count;
    memcpy(bytes, typed + typed_given, n);
    typed_given += n;
    return (int32_t)n;
}
void plat_exit(int status) {
    char line[30];
    if (window) plat_window(false);
    bool wait = !closed && console_end(status);         // before the card is used again, which may take long if it fails
    if (log_used == sizeof log_buffer) log_flush();     // the card failed: room for the last line
    log_add(line, (uint32_t)snprintf(line, sizeof line, "exit %d\n", status));
    for (int i = 0; i < 3 && log_used; ++i) log_flush();        // more than once if only part of it was written
    clock_write();
    if (removed_handle) card_close(removed_handle);
    if (removed_at_end) name_only(FILE_REMOVE, removed_at_end);
    if (wait) {
        for (int released = 0; !closed;) {  // a key held since before does not count
            bool down = board_focused() && board_key_held(ESCAPE);
            if (down && released) break;
            released |= !down;
            sleep_ms(20);
            board_events();
            console_poll(service(SERVICE_MILLIS));
        }
    }
    context->api->exit(context, status);
    for (;;) {}
}

const char *plat_screen, *plat_keys;        // for the PC only
