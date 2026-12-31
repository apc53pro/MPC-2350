// The firmware's keyboard and mouse as events of plat.h.
#include "../input.h"
#include "plat_board.h"
#include <string.h>

static const uint8_t codes[] = {            // LWJGL's numbers, from USB's 0x04 on
    30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44,        // A to Z
    2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 28, 1, 14, 15, 57, 12, 13, 26, 27, 43, 0, 39, 40, 41, 51, 52, 53, 58,          // 1 to 0, Enter, Escape, Backspace, Tab, Space, - = [ ] \, none, ; ' ` , . /, Caps Lock
    59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88, 183, 70, 0, 210, 199, 201, 211, 207, 209, 205, 203, 208, 200,       // F1 to F12, Print Screen, Scroll Lock, none (the firmware has no Pause), Insert, Home, Page Up, Delete, End, Page Down, right, left, down, up
    69, 181, 55, 74, 78, 156, 79, 80, 81, 75, 76, 77, 71, 72, 73, 82, 83, 0, 221,          // the number block, none, Application
};
static const uint8_t held_codes[8] = {29, 42, 56, 219, 157, 54, 184, 220};          // from 0xe0 on: left Ctrl, Shift, Alt and Windows, then the right ones
enum { FIRST = 0x04, FIRST_HELD = 0xe0, KEYS = 256, WHEEL_STEP = 120, KEY_INSERT = 0x49, KEY_UP = 0x52 };
uint8_t board_key_code(uint16_t usb) {
    if (usb >= FIRST && usb < FIRST + sizeof codes) return codes[usb - FIRST];
    return usb >= FIRST_HELD && usb < FIRST_HELD + sizeof held_codes ? held_codes[usb - FIRST_HELD] : 0;
}
static uint16_t character(const BoardKey *k, int code) {
    uint16_t own = input_character(code, false);
    if (own && (own < ' ' || own == 127)) return own;           // Enter, Escape, Backspace, Tab and Delete have letters in LWJGL
    if (k->key >= KEY_INSERT && k->key <= KEY_UP) return 0;     // the firmware gives them those of the number block
    return k->character >= ' ' && k->character <= '~' ? (uint16_t)k->character : 0;
}
static BoardMouse m;                        // what is left of the last thing the mouse did
static uint32_t buttons;                    // as the program knows them
void board_let_go(void) { memset(&m, 0, sizeof m); }
void board_input_clear(void) {
    BoardKey k;
    while (board_key(&k)) {}
    while (board_mouse(&m)) {}
    memset(&m, 0, sizeof m);
    buttons = 0;
}
bool plat_input(uint32_t frame, InputEvent *e) {
    BoardKey k;
    (void)frame;
    memset(e, 0, sizeof *e);
    while (board_key(&k)) {
        e->code = board_key_code(k.key);
        if (!e->code) continue;
        e->down = k.action != BOARD_KEY_RELEASED;
        e->repeat = k.action == BOARD_KEY_REPEATS;
        if (e->down) e->character = character(&k, e->code);
        return true;
    }
    for (uint32_t usb = FIRST; usb < KEYS; ++usb) {             // the firmware forgets a release if its queue is full, or if another program had the keyboard
        int code = board_key_code((uint16_t)usb);
        if (code && input_down(code) && !input_kept(code) && !board_key_held(usb)) { e->code = (uint16_t)code; return true; }
    }
    for (;;) {
        if (m.dx || m.dy) {
            e->kind = INPUT_MOVE;
            e->x = (int16_t)m.dx; e->y = (int16_t)m.dy;
            m.dx = m.dy = 0;
            return true;
        }
        for (uint32_t i = 0; i < INPUT_BUTTONS; ++i) if ((m.buttons ^ buttons) >> i & 1) {
            buttons ^= 1u << i;
            e->kind = INPUT_BUTTON;
            e->code = (uint16_t)i;
            e->down = buttons >> i & 1;
            return true;
        }
        if (m.wheel) {
            e->kind = INPUT_WHEEL;
            e->wheel = (int16_t)(-m.wheel * WHEEL_STEP);        // the firmware counts toward the user
            m.wheel = 0;
            return true;
        }
        BoardMouse next;
        if (!board_mouse(&next)) return false;
        m = next;
    }
}
