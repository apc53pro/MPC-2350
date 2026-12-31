#include "input.h"
#include "gpu.h"
#include <string.h>

const char *const input_names[INPUT_KEYS] = {
    [0] = "NONE", [1] = "ESCAPE", [2] = "1", [3] = "2", [4] = "3", [5] = "4", [6] = "5", [7] = "6", [8] = "7", [9] = "8", [10] = "9", [11] = "0", [12] = "MINUS",
    [13] = "EQUALS", [14] = "BACK", [15] = "TAB", [16] = "Q", [17] = "W", [18] = "E", [19] = "R", [20] = "T", [21] = "Y", [22] = "U", [23] = "I", [24] = "O", [25] = "P",
    [26] = "LBRACKET", [27] = "RBRACKET", [28] = "RETURN", [29] = "LCONTROL", [30] = "A", [31] = "S", [32] = "D", [33] = "F", [34] = "G", [35] = "H", [36] = "J",
    [37] = "K", [38] = "L", [39] = "SEMICOLON", [40] = "APOSTROPHE", [41] = "GRAVE", [42] = "LSHIFT", [43] = "BACKSLASH", [44] = "Z", [45] = "X", [46] = "C", [47] = "V",
    [48] = "B", [49] = "N", [50] = "M", [51] = "COMMA", [52] = "PERIOD", [53] = "SLASH", [54] = "RSHIFT", [55] = "MULTIPLY", [56] = "LMENU", [57] = "SPACE",
    [58] = "CAPITAL", [59] = "F1", [60] = "F2", [61] = "F3", [62] = "F4", [63] = "F5", [64] = "F6", [65] = "F7", [66] = "F8", [67] = "F9", [68] = "F10", [69] = "NUMLOCK",
    [70] = "SCROLL", [71] = "NUMPAD7", [72] = "NUMPAD8", [73] = "NUMPAD9", [74] = "SUBTRACT", [75] = "NUMPAD4", [76] = "NUMPAD5", [77] = "NUMPAD6", [78] = "ADD",
    [79] = "NUMPAD1", [80] = "NUMPAD2", [81] = "NUMPAD3", [82] = "NUMPAD0", [83] = "DECIMAL", [87] = "F11", [88] = "F12", [100] = "F13", [101] = "F14", [102] = "F15",
    [156] = "NUMPADENTER", [157] = "RCONTROL", [179] = "NUMPADCOMMA", [181] = "DIVIDE", [183] = "SYSRQ", [184] = "RMENU", [197] = "PAUSE", [199] = "HOME", [200] = "UP",
    [201] = "PRIOR", [203] = "LEFT", [205] = "RIGHT", [207] = "END", [208] = "DOWN", [209] = "NEXT", [210] = "INSERT", [211] = "DELETE", [219] = "LMETA", [220] = "RMETA",
    [221] = "APPS", [222] = "POWER", [223] = "SLEEP",
};
static const char types[INPUT_KEYS][2] = {          // alone, and with shift
    [1] = {27, 27}, [2] = {'1', '!'}, [3] = {'2', '@'}, [4] = {'3', '#'}, [5] = {'4', '$'}, [6] = {'5', '%'}, [7] = {'6', '^'}, [8] = {'7', '&'}, [9] = {'8', '*'},
    [10] = {'9', '('}, [11] = {'0', ')'}, [12] = {'-', '_'}, [13] = {'=', '+'}, [14] = {'\b', '\b'}, [15] = {'\t', '\t'}, [16] = {'q', 'Q'}, [17] = {'w', 'W'},
    [18] = {'e', 'E'}, [19] = {'r', 'R'}, [20] = {'t', 'T'}, [21] = {'y', 'Y'}, [22] = {'u', 'U'}, [23] = {'i', 'I'}, [24] = {'o', 'O'}, [25] = {'p', 'P'},
    [26] = {'[', '{'}, [27] = {']', '}'}, [28] = {'\r', '\r'}, [30] = {'a', 'A'}, [31] = {'s', 'S'}, [32] = {'d', 'D'}, [33] = {'f', 'F'}, [34] = {'g', 'G'},
    [35] = {'h', 'H'}, [36] = {'j', 'J'}, [37] = {'k', 'K'}, [38] = {'l', 'L'}, [39] = {';', ':'}, [40] = {'\'', '"'}, [41] = {'`', '~'}, [43] = {'\\', '|'},
    [44] = {'z', 'Z'}, [45] = {'x', 'X'}, [46] = {'c', 'C'}, [47] = {'v', 'V'}, [48] = {'b', 'B'}, [49] = {'n', 'N'}, [50] = {'m', 'M'}, [51] = {',', '<'},
    [52] = {'.', '>'}, [53] = {'/', '?'}, [55] = {'*', '*'}, [57] = {' ', ' '}, [71] = {'7', '7'}, [72] = {'8', '8'}, [73] = {'9', '9'}, [74] = {'-', '-'},
    [75] = {'4', '4'}, [76] = {'5', '5'}, [77] = {'6', '6'}, [78] = {'+', '+'}, [79] = {'1', '1'}, [80] = {'2', '2'}, [81] = {'3', '3'}, [82] = {'0', '0'},
    [83] = {'.', '.'}, [156] = {'\r', '\r'}, [181] = {'/', '/'}, [211] = {127, 127},
};
int input_key(const char *name) {
    for (int i = 0; i < INPUT_KEYS; ++i) if (input_names[i] && !strcmp(input_names[i], name)) return i;
    return -1;
}
uint16_t input_character(int key, bool shift) { return (uint8_t)types[key & 255][shift]; }

// The events wait here for the program. When it does not ask for them, the oldest are lost.
enum { WAITING = 64, HEIGHT = 480, WIDTH = 640 };
typedef struct { InputEvent at[WAITING]; uint32_t first, count; } Queue;
static Queue keys, mouse;
static uint8_t down[INPUT_KEYS / 8], buttons;
static int32_t x = WIDTH / 2, y = HEIGHT / 2, way[3];
static bool held, closing, repeats;

static int16_t sum(int16_t a, int16_t b) { int v = a + b; return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static void add(Queue *q, const InputEvent *e) {
    InputEvent *last = q->count ? &q->at[(q->first + q->count - 1) % WAITING] : NULL;
    if (last && e->kind == INPUT_MOVE && last->kind == INPUT_MOVE) {        // one way instead of many, or they would push the buttons out
        last->x = e->x; last->y = e->y;
        last->way_x = sum(last->way_x, e->way_x); last->way_y = sum(last->way_y, e->way_y);
        return;
    }
    if (q->count == WAITING) { ++q->first; --q->count; }
    q->at[(q->first + q->count++) % WAITING] = *e;
}
static bool take(Queue *q, InputEvent *e) {
    if (!q->count) return false;
    *e = q->at[q->first++ % WAITING];
    --q->count;
    return true;
}

// ---- -Xlatch: while Scroll Lock is on, a press goes to the program without its release, and the next press is the release ----

enum { SCROLL_LOCK = 70, THINGS = INPUT_KEYS + INPUT_BUTTONS };     // a thing is a key, or INPUT_KEYS + a button
static bool latch;
static uint8_t touched[THINGS / 8 + 1], kept[THINGS / 8 + 1], over[THINGS / 8 + 1];        // under a finger; down without one; its press was the release, and until the finger is gone it says nothing
static bool bit(const uint8_t *set, uint32_t i) { return set[i / 8] >> i % 8 & 1; }
static void put(uint8_t *set, uint32_t i, bool on) { if (on) set[i / 8] |= (uint8_t)(1 << i % 8); else set[i / 8] &= (uint8_t)~(1 << i % 8); }
static void set_down(InputEvent *e) {
    if (e->kind == INPUT_KEY) { put(down, e->code, e->down); add(&keys, e); return; }
    e->wheel = 0;
    if (e->down) buttons |= (uint8_t)(1 << e->code); else buttons &= (uint8_t)~(1 << e->code);
    e->x = (int16_t)x; e->y = (int16_t)y;
    e->way_x = e->way_y = 0;
    add(&mouse, e);
}
static void let_go(bool all) {                      // of what is kept, or of all that is down
    for (uint32_t i = 0; i < THINGS; ++i) {
        bool is_down = i < INPUT_KEYS ? input_down((int)i) : input_button((int)i - INPUT_KEYS);
        InputEvent e = {.kind = i < INPUT_KEYS ? INPUT_KEY : INPUT_BUTTON, .code = (uint16_t)(i < INPUT_KEYS ? i : i - INPUT_KEYS)};
        if (is_down && (all || (bit(kept, i) && !bit(touched, i)))) set_down(&e);
    }
    memset(kept, 0, sizeof kept);
    if (all) { memset(touched, 0, sizeof touched); memset(over, 0, sizeof over); latch = false; }
}
static bool latched(const InputEvent *e) {          // true: the program does not hear of it as it is
    uint32_t i = e->kind == INPUT_KEY ? e->code : INPUT_KEYS + e->code;
    if (!config.latch || e->code == SCROLL_LOCK) return false;
    if (bit(over, i)) {
        if (e->down && e->repeat) return true;
        put(over, i, false);
        put(touched, i, false);
        if (!e->down) return true;                      // else the release was lost, and this is a new press
    }
    bool first = e->down && !e->repeat && !bit(touched, i);
    put(touched, i, e->down);
    if (first && bit(kept, i)) {
        InputEvent up = {.kind = e->kind, .code = e->code};
        put(kept, i, false);
        put(over, i, true);
        set_down(&up);
        return true;
    }
    if (first && latch) put(kept, i, true);
    return !e->down && bit(kept, i);
}
static int32_t within(int32_t v, int32_t end) { return v < 0 ? 0 : v >= end ? end - 1 : v; }
void input_poll(uint32_t frame) {
    static uint32_t losses;
    InputEvent e;
    if (config.latch && losses != gpu_losses) let_go(true);         // another program had the keyboard
    losses = gpu_losses;
    while (plat_input(frame, &e)) switch (e.kind) {
        case INPUT_KEY:
            if (e.code >= INPUT_KEYS || (e.repeat && !repeats && input_down(e.code))) break;
            if (latched(&e)) break;
            e.repeat = e.repeat && input_down(e.code);          // if not, its press was lost
            if (!e.repeat && e.down == input_down(e.code)) break;
            set_down(&e);
            if (config.latch && e.code == SCROLL_LOCK && e.down && !e.repeat && !(latch = !latch)) let_go(false);
            break;
        case INPUT_MOVE: {                          // x and y: the way, y downward
            int32_t to_x = within(x + e.x, WIDTH), to_y = within(y - e.y, HEIGHT);
            if (held) { to_x = x; to_y = y; } else { e.x = (int16_t)(to_x - x); e.y = (int16_t)(y - to_y); }
            x = to_x; y = to_y;
            way[0] += e.x; way[1] -= e.y;
            e.wheel = 0; e.code = 0xffff; e.down = false;
            e.way_x = e.x; e.way_y = (int16_t)-e.y;
            e.x = (int16_t)x; e.y = (int16_t)y;
            add(&mouse, &e);
            break;
        }
        case INPUT_BUTTON: case INPUT_WHEEL:
            if (e.kind == INPUT_BUTTON && e.code >= INPUT_BUTTONS) break;
            if (e.kind == INPUT_BUTTON) { if (!latched(&e)) set_down(&e); break; }
            way[2] += e.wheel; e.code = 0xffff; e.down = false;
            e.x = (int16_t)x; e.y = (int16_t)y;
            e.way_x = e.way_y = 0;
            add(&mouse, &e);
            break;
        case INPUT_CLOSE: closing = true; if (config.latch) let_go(true); break;
    }
}
bool input_next_key(InputEvent *e) { return take(&keys, e); }
bool input_next_mouse(InputEvent *e) { return take(&mouse, e); }
bool input_kept(int key) { return bit(kept, (uint32_t)key) && !bit(touched, (uint32_t)key); }
bool input_down(int key) { return key >= 0 && key < INPUT_KEYS && down[key / 8] >> key % 8 & 1; }
bool input_button(int button) { return button >= 0 && button < INPUT_BUTTONS && buttons >> button & 1; }
int32_t input_mouse(int which) {
    if (which < 2) return which ? y : x;
    int32_t v = way[which - 2];
    way[which - 2] = 0;
    return v;
}
void input_clear(void) {
    memset(kept, 0, sizeof kept); memset(touched, 0, sizeof touched); memset(over, 0, sizeof over);
    latch = false;
    keys.count = mouse.count = 0; memset(down, 0, sizeof down); buttons = 0; way[0] = way[1] = way[2] = 0;
}
void input_place(int32_t to_x, int32_t to_y) { x = within(to_x, WIDTH); y = within(to_y, HEIGHT); }
void input_hold(bool on) { held = on; way[0] = way[1] = 0; }
void input_repeats(bool on) { repeats = on; }
bool input_held(void) { return held; }
bool input_closing(void) { return closing; }
