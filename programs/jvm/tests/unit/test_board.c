// The parts of the board build that can run on the PC: numbers, formatting, options.
#include "check.h"
#include "../../src/launch.h"
#include <math.h>
#include <stdarg.h>
#define HOST_TEST
#include "../../src/board/double.c"
#include "../../src/board/format.c"
#define plat_input board_input
#include "../../src/board/input_board.c"

static uint64_t seed = 88172645463325252u;
static uint64_t any(void) { seed ^= seed << 13; seed ^= seed >> 7; return seed ^= seed << 17; }
static uint64_t pick(void) {
    static const uint64_t special[] = {0, 1ull << 63, 0x7ff0000000000000u, 0xfff0000000000000u, 0x7ff8000000000000u, 1, 0x7fefffffffffffffu, 0x0010000000000000u, 0x000fffffffffffffu};
    uint64_t v = any();
    switch (any() % 6) {
    case 0: return v & 0x800fffffffffffffu;                                         // denormal
    case 1: return v & 0xfff0000000000000u;                                         // a power of two
    case 2: return (v & 0x800fffffffffffffu) | (1000 + (v >> 52) % 47) << 52;       // near each other
    case 3: return v & ~0ull << v % 52;                                             // few bits
    case 4: return special[v % (sizeof special / sizeof *special)];
    default: return v;
    }
}
static double value(uint64_t w) { double v; memcpy(&v, &w, 8); return v; }
static bool same(double want, double got) { return want != want ? got != got : !memcmp(&want, &got, 8); }
static void test_division(void) { for (int i = 0; i < 5000000; ++i) { double a = value(pick()), b = value(pick()); CHECK(same(a / b, board_ddiv(a, b))); } }
static void test_root(void) { for (int i = 0; i < 5000000; ++i) { double a = value(pick()); CHECK(same(sqrt(a), board_sqrt(a))); } }

static void both(size_t room, const char *format, ...) {
    char a[200], b[200];
    memset(a, 7, sizeof a); memset(b, 7, sizeof b);
    va_list x, y;
    va_start(x, format); va_copy(y, x);
    int n = __mingw_vsnprintf(a, room, format, x), m = board_vsnprintf(b, room, format, y);
    if (n != m || memcmp(a, b, sizeof a)) { printf("%s: '%s' and '%s', %d and %d\n", format, a, b, n, m); exit(1); }
}
static void test_format(void) {
    static const int numbers[] = {0, -1, INT32_MIN, INT32_MAX, 42};
    for (int i = 0; i < 5; ++i) { both(200, "%d %u %x %X", numbers[i], numbers[i], numbers[i], numbers[i]); both(200, "%5d|%-5d|%05d|%08x", numbers[i], numbers[i], numbers[i], numbers[i]); }
    both(200, "%lld %llu %llx", INT64_MIN, UINT64_MAX, 0x123456789abcdefull);
    both(200, "%lld %5lld %d", -7ll, 7ll, 9);
    both(200, "%.*s|%.0s|%10s|%-10s|%.3s", 3, "abcdef", "gone", "right", "left", "cut off");
    both(200, "%c%%%s", 'x', "");
    both(5, "%s", "longer than that"); both(1, "%d", 12345); both(17, "%s", "exactly sixteen.");
    char c = 9;
    CHECK(board_snprintf(&c, 0, "%d", 123) == 3 && c == 9);
}

static BoardKey next_key; static BoardMouse next_mouse;
static uint16_t held_key;
bool board_key(BoardKey *k) { *k = next_key; next_key.action = 0; return k->action; }
bool board_mouse(BoardMouse *m) { *m = next_mouse; next_mouse.type = 0; return m->type; }
bool board_key_held(unsigned key) { return key == held_key; }
static InputEvent press(uint16_t key, uint32_t character) { InputEvent e; next_key = (BoardKey){.key = key, .action = 1, .character = character}; CHECK(board_input(0, &e) && e.kind == INPUT_KEY && e.down && !e.repeat); return e; }
static void test_keys(void) {
    static const int known[][2] = {{0x04, 30}, {0x28, 28}, {0x29, 1}, {0x3a, 59}, {0x45, 88}, {0x52, 200}, {0x4e, 209}, {0x58, 156}, {0xe4, 157}, {0xe3, 219}, {0x48, 0}, {0, 0}, {0x1d, 44}, {0x27, 11}, {0x38, 53}, {0x62, 82}, {0x65, 221}, {0xffff, 0}, {0xe8, 0}, {0x66, 0}};
    for (size_t i = 0; i < sizeof known / sizeof *known; ++i) CHECK(board_key_code((uint16_t)known[i][0]) == known[i][1]);
    int count = 0;
    for (int a = 0; a < 300; ++a) {
        if (board_key_code((uint16_t)a)) { ++count; CHECK(input_names[board_key_code((uint16_t)a)]); }
        for (int b = 0; b < a; ++b) CHECK(!board_key_code((uint16_t)a) || board_key_code((uint16_t)a) != board_key_code((uint16_t)b));
    }
    CHECK(count == 103);                            // all that keyboard_runtime.h names, but Pause has none there
    CHECK(press(0x04, 'A').character == 'A' && press(0x28, 0).character == '\r' && press(0x2a, 0).character == '\b' && press(0x52, '8').character == 0 && press(0x3a, 20015).character == 0 && press(0x60, '8').character == '8' && press(0x60, 20029).character == 0);
}
static void test_mouse(void) {
    InputEvent e;
    next_mouse = (BoardMouse){.type = 1 | 2 | 8, .dx = 5, .dy = -7, .wheel = -2, .buttons = 1 | 4};     // all at once
    CHECK(board_input(0, &e) && e.kind == INPUT_MOVE && e.x == 5 && e.y == -7);
    CHECK(board_input(0, &e) && e.kind == INPUT_BUTTON && e.code == 0 && e.down);
    CHECK(board_input(0, &e) && e.kind == INPUT_BUTTON && e.code == 2 && e.down);
    CHECK(board_input(0, &e) && e.kind == INPUT_WHEEL && e.wheel == 240);           // away from the user is more
    CHECK(!board_input(0, &e));
    next_mouse = (BoardMouse){.type = 64, .buttons = 2 | 4};                        // the firmware lost clicks and says how it is now
    CHECK(board_input(0, &e) && e.code == 0 && !e.down && board_input(0, &e) && e.code == 1 && e.down && !board_input(0, &e));
}

static void parse(Launch *l, int count, const char *const *words) {
    static char text[20][40]; static char *argv[20];
    for (int i = 0; i < count; ++i) { strcpy(text[i], words[i]); argv[i] = text[i]; }
    launch_parse(count, argv, l);
}
#define PARSE(l, ...) do { const char *const w_[] = {"java", __VA_ARGS__}; parse(l, sizeof w_ / sizeof *w_, w_); } while (0)
static void test_options(void) {
    Launch l = {.vm = {.frames = 1600, .heap_max = 5}};
    PARSE(&l, "-Xframes=64", "-Xnursery=8", "-Xmx32m", "-cp", "a;b", "Main", "x", "-y");
    CHECK(l.vm.frames == 64 && l.vm.nursery_pages == 8 && l.vm.heap_max == 32u << 20 && !l.vm.shake && l.vm.fast_frames == 10);
    CHECK(!strcmp(l.path, "a;b") && !strcmp(l.main_class, "Main") && l.count == 2 && !strcmp(l.args[0], "x") && !strcmp(l.args[1], "-y"));
    Launch m = {.vm = {.frames = 1600}};
    PARSE(&m, "Main");
    CHECK(m.vm.frames == 1600 && m.vm.nursery_pages == 32 && m.vm.fast_frames == 48 && !m.count && !m.path);
    PARSE(&m, "-Xfast=0", "Main");
    CHECK(m.vm.fast_frames == 0);
    PARSE(&m, "-Xframes=262144", "Main");
    CHECK(m.vm.frames == 262144);
}
static void test_too_few(void) { Launch l = {0}; PARSE(&l, "-Xframes=5", "Main"); }
static void test_too_many(void) { Launch l = {0}; PARSE(&l, "-Xframes=262145", "Main"); }
static void test_overflowing(void) { Launch l = {0}; PARSE(&l, "-Xmx=99999999999999999999", "Main"); }
static void test_unknown(void) { Launch l = {0}; PARSE(&l, "-Xbad", "Main"); }
static void test_no_main(void) { Launch l = {.vm = {.frames = 64}}; PARSE(&l, "-cp", "a"); }

const Test tests[] = {
    {"division", test_division}, {"root", test_root}, {"format", test_format}, {"options", test_options}, {"keys", test_keys}, {"mouse", test_mouse},
    {"too_few", test_too_few, 2, "a number from 16 to 262144 is needed"}, {"too_many", test_too_many, 2, "a number from 16 to 262144 is needed"},
    {"overflowing", test_overflowing, 2, "-Xmx=99999999999999999999: a number"}, {"unknown", test_unknown, 2, "unknown option -Xbad"}, {"no_main", test_no_main, 2, "usage: java"},
};
const int test_count = sizeof tests / sizeof *tests;
