// The board's GPU: calls into its firmware (native_gpu_api_impl.h).
#include "plat.h"
#include "input.h"
#include "plat_board.h"
#include "pointer.h"
#include "mem.h"
#include "vm.h"
#include <stdio.h>
#include <string.h>

enum { REFUSED = -2, NOT_OURS = -4, LINK_STATUS = 0x104, RESET = 0x106, STATUS_BYTES = 64, FAILURES = 3 };
static bool drawing = true;                 // the program has begun a picture, so the hidden one must stay as it is
static uint32_t shown;                      // the picture on the screen, if it is not drawing
static bool lost;                           // until the drawing asks
static bool dirty;                          // until the program asks
static bool covered, repaint;               // the firmware shows its own text over a copy of the picture, which is the hidden one meanwhile; and it has ended
static uint32_t failures;                   // since the last picture

void board_window(void) { drawing = true; lost = dirty = covered = repaint = false; pointer_lost(); }
void board_lost(void) { board_window(); lost = dirty = true; }
void board_repaint(void) { dirty = true; repaint = covered; }
bool plat_window_dirty(void) { bool was = dirty; dirty = false; return was; }
bool plat_gpu_lost(void) {
    board_events();
    bool was = lost;
    lost = false;
    return was;
}
static void failed(unsigned command, int result) {
    static const char digits[] = "0123456789abcdef";
    uint8_t status[STATUS_BYTES] = {0};
    uint32_t to = (uint32_t)(uintptr_t)status;
    char line[80 + 2 * STATUS_BYTES];
    uint32_t n = (uint32_t)snprintf(line, 80, "java: the GPU answers %d to command %u; its status: ", result, command);
    if (board_gpu(LINK_STATUS, &to, 1) >= 0) for (int i = 0; i < STATUS_BYTES; ++i) { line[n++] = digits[status[i] >> 4]; line[n++] = digits[status[i] & 15]; }
    line[n++] = '\n';
    plat_out(2, line, n);
    board_log_now();
    board_gpu(RESET, 0, 0);                 // takes a second, or up to ten
    if (++failures == FAILURES) vm_fatal("the GPU does not answer");
}
// ---- times, for -Xstats ----

enum { SENDING, WAITING, READING, KINDS, EVERY = 20 };
static uint64_t spent[KINDS], since;        // nanoseconds, in the pictures since then
static uint32_t frames, passes, copies, sent, read_back;
static int submit(unsigned command, const uint32_t *args, unsigned words) {
    if (!config.stats) return board_gpu(command, args, words);
    uint64_t start = plat_nanos();
    int result = board_gpu(command, args, words);
    spent[command == GPU_WRITE ? SENDING : command == GPU_READ ? READING : WAITING] += plat_nanos() - start;
    if (command == GPU_WRITE) sent += args[2];
    if (command == GPU_READ) read_back += args[1];
    passes += command == GPU_PASS;
    copies += command == GPU_COPY;
    return result;
}
static uint32_t each(uint64_t nanos) { return (uint32_t)(nanos / (EVERY * 1000000)); }
static void count_picture(void) {
    static uint64_t reads;
    static uint32_t unpacked;
    char line[200];
    uint64_t now = plat_nanos();
    if (++frames % EVERY == 0) {
        MemStats m = mem_stats();
        if (since) plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "[frames] %u-%u: %u ms each: %u sending, %u waiting, %u reading back; %u page reads, %u unpacked\n", frames - EVERY + 1, frames, each(now - since), each(spent[SENDING]), each(spent[WAITING]), each(spent[READING]),
                                                       (unsigned)((m.reads - reads) / EVERY), (unsigned)((m.unstored - unpacked) / EVERY)));
        memset(spent, 0, sizeof spent);
        reads = m.reads;
        unpacked = m.unstored;
    }
    if (!since) { reads = mem_stats().reads; unpacked = mem_stats().unstored; }     // what the way to the first picture took is not a picture's
    if (frames % EVERY == 0 || !since) since = now;
}
void plat_gpu_statistics(void) {
    char line[120];
    if (frames) plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "[screen] %u frames, %u passes, %u copies, %u KB sent, %u KB read back\n", frames, passes, copies, sent / 1024, read_back / 1024));
}

// After a failure the picture is lost, and what the answer would have been does not matter.
static int call(unsigned command, const uint32_t *args, unsigned words) {
    int result = submit(command, args, words);
    if (result >= 0) return result;
    if (result == NOT_OURS) board_wait();
    else if (result == REFUSED && (command == GPU_PRESENT || command == GPU_COPY) && board_gpu(GPU_BACK, 0, 0) != (int)args[command == GPU_COPY ? 2 : 0]) {}
    else failed(command, result);           // but above, another program had the screen in between, and the other picture is hidden now
    board_lost();
    return 0;
}
static void show(uint32_t picture) {
    static uint32_t pictures;
    uint32_t a[2] = {picture, ++pictures};
    if (lost) return;
    drawing = covered = false;
    shown = picture;
    call(GPU_PRESENT, a, 2);
    if (!lost) failures = 0;
}
int plat_gpu(unsigned command, const uint32_t *args, unsigned words) {
    if (command == GPU_BACK) {              // the program begins
        int picture = call(command, args, words);
        if (!drawing) { drawing = true; pointer_undo((uint32_t)picture); }
        return picture;
    }
    if (command != GPU_PRESENT) return call(command, args, words);
    input_poll(0);                          // the arrow is where the mouse is now
    pointer_draw(args[0]);
    show(args[0]);
    if (config.stats && !lost) count_picture();
    return 0;
}
void board_pointer(uint32_t now) {
    enum { BETWEEN = 100 };                 // milliseconds: each time takes three hundredths of a second
    static uint32_t last;
    if (drawing || now - last < BETWEEN || !board_focused() || (covered ? !repaint : !pointer_moved(shown))) return;
    last = now;
    uint32_t hidden = (uint32_t)call(GPU_BACK, 0, 0);
    if (lost) return;
    if (hidden != shown) pointer_move(shown, hidden);
    else if (!repaint) { covered = true; return; }      // shown now, it would keep the text for good
    else { pointer_undo(shown); pointer_draw(shown); }
    repaint = false;
    show(hidden);
}
// A texture or a look at the whole screen may take longer than the 250 ms that the firmware gives after Alt+F4.
// Not after every small part: a picture may have thousands. And not right before a pass, which would find its lists gone.
static void moved(uint32_t bytes) {
    static uint32_t since_look;
    if ((since_look += bytes) < 16384) return;
    since_look = 0;
    board_attend();
}
int plat_gpu_write(uint32_t at, const void *from, uint32_t bytes) {
    uint32_t a[3] = {at, (uint32_t)(uintptr_t)from, bytes};
    moved(bytes);
    return call(GPU_WRITE, a, 3);
}
int plat_gpu_read(uint32_t at, void *to, uint32_t bytes) {
    uint32_t a[3] = {at, bytes, (uint32_t)(uintptr_t)to};
    moved(bytes);
    return call(GPU_READ, a, 3);
}
