#include "console.h"
#include "font.h"
#include "plat_board.h"
#include <stdio.h>
#include <string.h>

// Each line of text is a picture of 640 x 16 pixels that stays in the GPU's memory. The lines form a ring, so scrolling
// changes one picture. A frame copies the 30 pictures to the screen.
enum { COLUMNS = 80, ROWS = 30, PICTURE = 640 * 16 * 2, HEAP = 0x280000, PART = 956, TAB = 8 };
enum { GPU_WRITE = 3, GPU_COPY = 5, GPU_FENCE = 6, GPU_PRESENT = 7, GPU_BACK = 0x100 };
enum { GRAY = 0xAD55, RED = 0xFAAA };
enum { BETWEEN = 100, TRIES = 3 };          // milliseconds between two pictures; failures in a row before the screen is given up
static struct { uint8_t letter[COLUMNS], red[COLUMNS]; bool changed; } lines[ROWS];
static uint32_t top, row, column;           // top: the line shown first; row counts from it
static bool started, changed, drawn, off;
static bool ended;                          // the line is complete; the next letter starts a new one
static bool typing;                         // a cursor is shown where the next letter goes
static uint32_t drawn_at, failures;

static void clear(uint32_t line) { for (int i = 0; i < COLUMNS; ++i) lines[line].letter[i] = ' '; lines[line].changed = true; }
static void start(void) { started = changed = true; for (uint32_t i = 0; i < ROWS; ++i) clear(i); }
static void next_line(void) {
    column = 0;
    if (++row < ROWS) return;
    row = ROWS - 1;
    clear(top);
    top = (top + 1) % ROWS;
}
static uint32_t here(void) { return (top + row) % ROWS; }
static void place_cursor(void) {            // its line is drawn again
    if (typing && ended) { next_line(); ended = false; }
    lines[here()].changed = changed = true;
}
void console_write(int stream, const char *text, uint32_t bytes) {
    if (!started) start();
    if (typing) place_cursor();
    for (; bytes--; ++text) {
        uint8_t c = (uint8_t)*text;
        if (ended) { next_line(); ended = false; }
        if (c == '\n') ended = true;
        else if (c == '\r') column = 0;
        else if (c == '\b') column -= column > 0;
        else if (c >= 0x80 && c < 0xc0) continue;               // the rest of a letter that the font does not have
        else {
            uint32_t n = c == '\t' ? TAB - column % TAB : 1;
            if (column == COLUMNS) next_line();
            for (; n--; ++column) {
                uint32_t l = here();
                lines[l].letter[column] = c == '\t' ? ' ' : c < 32 || c > 126 ? '?' : c;
                lines[l].red[column] = stream == 2;
                lines[l].changed = true;
            }
        }
    }
    if (typing) place_cursor();
    changed = true;
}

enum { KEY_D = 0x07, KEY_ENTER = 0x28, KEY_BACKSPACE = 0x2a, KEY_PAD_DIVIDE = 0x54, KEY_PAD_ENTER = 0x58, KEY_RELEASED = 2, KEY_CONTROL = 2 };
static void erase(void) {
    if (!column) { if (!row) return; --row; column = COLUMNS; }        // the line goes on from the one above
    --column;
    lines[here()].letter[column] = ' ';
    place_cursor();
}
static int32_t typed_line(int32_t result) {
    place_cursor();                         // without the cursor
    typing = false;
    if (column) console_write(1, "\n", 1);
    return result;
}
int32_t console_line(char to[LINE_MOST]) {
    static char line[LINE_MOST];
    static uint32_t used;
    if (!started) start();
    if (!typing) { typing = true; place_cursor(); }
    for (BoardKey k; board_key(&k);) {
        if (k.action == KEY_RELEASED) continue;
        char c = k.key == KEY_PAD_DIVIDE ? '/' : k.character >= ' ' && k.character <= '~' ? (char)k.character : 0;
        if (k.modifiers & KEY_CONTROL) {
            if (k.key == KEY_D && !used) return typed_line(CONSOLE_END);
        } else if (k.key == KEY_ENTER || k.key == KEY_PAD_ENTER) {
            int32_t n = (int32_t)used;
            memcpy(to, line, used);
            used = 0;
            if (!column) console_write(1, "\n", 1);        // an empty line, or a full one that ends at the edge
            return typed_line(n);
        } else if (k.key == KEY_BACKSPACE) {
            if (used) { --used; erase(); }
        } else if (c && used < LINE_MOST) {
            line[used++] = c;
            console_write(1, &c, 1);
        }
    }
    return CONSOLE_WAIT;
}
void console_lost(void) {
    if (!started) start();
    for (uint32_t i = 0; i < ROWS; ++i) lines[i].changed = true;
    changed = true;
}

static bool load(uint32_t l) {
    static uint16_t pixels[PICTURE / 2];
    for (uint32_t c = 0; c < COLUMNS; ++c) {
        const uint8_t *rows = font[(typing && l == here() && c == column ? '_' : lines[l].letter[c]) - ' '];
        uint16_t ink = lines[l].red[c] ? RED : GRAY, *p = pixels + c * 8;
        for (int y = 0; y < 16; ++y, p += 640) for (int x = 0; x < 8; ++x) p[x] = rows[y] << x & 0x80 ? ink : 0;
    }
    for (uint32_t at = 0; at < PICTURE; at += PART) {
        uint32_t a[3] = {HEAP + l * PICTURE + at, (uint32_t)(uintptr_t)pixels + at, PICTURE - at < PART ? PICTURE - at : PART};
        if (board_gpu(GPU_WRITE, a, 3) < 0) return false;
    }
    lines[l].changed = false;
    return true;
}
static bool draw(void) {
    static uint32_t frames;
    uint32_t fence = ++frames;
    if (board_gpu(GPU_FENCE, &fence, 1) < 0) return false;      // the last frame's copies have read the pictures
    for (uint32_t l = 0; l < ROWS; ++l) if (lines[l].changed && !load(l)) return false;
    int target = board_gpu(GPU_BACK, 0, 0);
    if (target < 0) return false;
    for (uint32_t i = 0; i < ROWS; ++i) {
        uint32_t a[14] = {1, 0, (uint32_t)target, 0, 0, 0, i * 16, 640, 16, HEAP + (top + i) % ROWS * PICTURE, 640, 16, 1280, 0};
        if (board_gpu(GPU_COPY, a, 14) < 0) return false;
    }
    uint32_t a[2] = {(uint32_t)target, frames};
    return board_gpu(GPU_PRESENT, a, 2) >= 0;
}
static bool show(void) {
    if (off || !changed || !board_focused()) return !off;
    if (draw()) { changed = false; failures = 0; }
    else {
        console_lost();                     // what a broken upload left there is unknown
        if (board_focused() && ++failures == TRIES) off = true;
    }
    return !off;
}
void console_poll(uint32_t milliseconds) {
    if (!changed || off || (drawn && milliseconds - drawn_at < BETWEEN) || !board_focused()) return;
    drawn = true;
    drawn_at = milliseconds;
    show();
}
bool console_end(int status) {
    char line[60];
    if (column && !ended) console_write(1, "\n", 1);
    console_write(1, line, (uint32_t)snprintf(line, sizeof line, "Java ended (%d). Press Escape", status));
    for (int i = 0; i < TRIES && changed && !off; ++i) show();
    return !off;
}
