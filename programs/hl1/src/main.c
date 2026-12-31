// Half-Life on the MPC-2350: the menus, travel between maps, and each frame of the game.
#include "menu.h"
#include "core/arena.h"
#include "core/assets.h"
#include "core/brushes.h"
#include "engine/server.h"
#include "platform/plat.h"
#include "render/draw.h"
#include "render/figure.h"
#include "render/records.h"
#include "render/sheet.h"
#include "render/surfcache.h"
#include "render/text.h"
#include "render/world.h"
#include "sound/sound.h"
#include "intro.h"

enum { UPLOAD_BUDGET = 48 * 1024, SAMPLE_EVERY = 16, LOG_US = 5000000, SKY = 0x0000 };
enum { ENTER_NEW, ENTER_EXIT, ENTER_SAVED };     // how a map is entered: from its start, through an exit, as it was left
enum { ALL_WEAPONS = 101, LIGHT_SWITCH = 100 };  // the game's numbers for single actions

static HlMap map;
static uint32_t map_memory;     // where the arena is free for maps
float view_eye[3], view_turn[3];                // not static: the tests look at them
char first_map[32];             // the tests start on a map instead of in the menu
static char current_map[32];    // empty: no game
static int submitted = -1;      // the buffer the GPU is drawing, not on screen yet
static int flying, action;
static const char *trouble;     // why there is no game any more

// Milliseconds in tenths, averaged over the last frames.
static struct { uint32_t frame, game, see, draw, bake, wait, send; } ms;
static void average(uint32_t *to, uint32_t us) { *to = (*to * 7 + us / 100 + 4) / 8; }

static char *put_tenths(char *p, const char *name, uint32_t tenths) {
    p = text_number(text_put(p, name), (int)(tenths / 10));
    *p++ = '.';
    return text_number(p, (int)(tenths % 10));
}

static void play_sounds(void) {
    float ahead[3], right[3], up[3];
    world_axes(view_turn, ahead, right, up);
    sound_update(view_eye, right, PLAYER, sound_place);
}

// Returns NULL, or what went wrong. Then there is no game any more.
static const char *load_map(const char *to, int how, const char *landmark) {
    static const char *const reasons[] = {"", "is not on the SD card", "is damaged", "was made by another version", "does not fit in memory", "cannot be read"};
    static char path[64], problem[96], name[32], from[32];
    strncpy(name, to, sizeof name - 1);
    strcpy(from, current_map);
    snprintf(path, sizeof path, "/hl/maps/%s.hlp", name);
    int joined = how == ENTER_EXIT && landmark[0], arrived = 0;
    if (joined) save_level();                   // while the old map is still there
    current_map[0] = 0;
    sound_quiet();
    arena_release(map_memory);
    surf_forget_all();
    assets_forget_map();
    PkgStatus status = map_load(path, &map);
    if (status == PKG_OK) {
        strcpy(strrchr(path, '.'), ".hla");
        if (!assets_of_map(path)) status = PKG_MEMORY;
        brushes_load(&map);
        if (!world_init(&map) || !surf_init(&map)) status = PKG_MEMORY;
    }
    if (status != PKG_OK) {
        snprintf(problem, sizeof problem, "%s %s", name, reasons[status]);
        return problem;
    }
    game_prepare(&map, name, landmark);
    if (how == ENTER_SAVED) {
        if (!save_restore(name)) return "The saved game is damaged";
        arrived = 1;
    } else if (joined) {
        if (!save_restore(name)) game_spawn();
        arrived = save_neighbors(from, landmark);
    } else {
        server.dll.pfnResetGlobalState();
        game_spawn();
    }
    game_activate(how != ENTER_SAVED && !joined);
    if (how != ENTER_EXIT) { hud_reset(); music_play(0, 0); }
    if (arrived) client_restore();
    else client_spawn();
    client_view(view_eye, view_turn);
    scene_new_map();
    scene_update();
    figure_prepare(1);
    strcpy(current_map, name);
    flying = 0;
    return NULL;
}

static void nothing(int face, int brush, const ScreenVert *v, int count, float nearest) {
    (void)face; (void)brush; (void)v; (void)count; (void)nearest;
}

static void draw_fade(void) {
    uint8_t c[3];
    int times, amount = message_fade(c, &times);
    if (times) shade_screen(RGB(c[0], c[1], c[2]), amount); else cover_screen(RGB(c[0], c[1], c[2]), amount);
}

// The game's own texts, each line centered or where the game wants it. From the end of the screen if below 0.
static int text_place(float at, int size, int whole, int room) {
    int p = at == -1 ? (room - size) / 2 : at < 0 ? (int)((1 + at) * (float)room) - whole : (int)(at * (float)room);
    return p + size > room ? room - size : p < 0 ? 0 : p;
}
// Between two colors, times a strength.
static uint32_t between(const uint8_t *a, const uint8_t *b, float part, float strength) {
    uint32_t c[3];
    for (int i = 0; i < 3; ++i) c[i] = (uint32_t)(((float)a[i] * (1 - part) + (float)b[i] * part) * strength);
    return RGB(c[0], c[1], c[2]);
}

static void draw_messages(void) {
    for (int i = 0; i < MESSAGE_CHANNELS; ++i) {
        float strength;
        const GameText *t = message_shown(i, &strength);
        if (!t || strength <= 0) continue;
        int lines = 1, high = type_height(FONT_MESSAGE), widest = 0, number = 0;
        uint32_t color = between(t->color, t->color, 0, strength);
        int flash = t->flicker && random_long(0, 99) < 10;
        for (const char *s = t->text; s; ++lines) {
            int w = type_width(FONT_MESSAGE, s);
            if (w > widest) widest = w;
            if (!(s = strchr(s, '\n'))) break;
            ++s;
        }
        int y = text_place(t->y, lines * high, lines * high, SCREEN_H);
        for (const char *s = t->text; *s; y += high) {
            int x = text_place(t->x, type_width(FONT_MESSAGE, s), widest, SCREEN_W);
            if (t->letter <= 0) {
                type_light(FONT_MESSAGE, x, y, s, color);
                if (flash) type_light(FONT_MESSAGE, x, y, s, RGB(t->start_color[0], t->start_color[1], t->start_color[2]));
                while (*s && *s != '\n') ++s;
            } else for (; *s && *s != '\n'; ++s) {          // written letter by letter
                char one[2] = {*s, 0};
                float age = server.time - t->start - t->letter * (float)++number;
                if (age >= 0) type_light(FONT_MESSAGE, x, y, one, age < t->bright ? between(t->start_color, t->color, age / t->bright, strength) : color);
                x += type_width(FONT_MESSAGE, one);
            }
            if (*s) ++s;
        }
    }
}

static void draw_overlay(void) {
    char line[96], *p;
    p = put_tenths(line, "", ms.frame ? 100000 / ms.frame : 0);
    p = put_tenths(text_put(p, " fps "), "", ms.frame);
    text_put(text_put(text_put(p, " ms "), current_map), draw_vertex_light ? " corner light" : "");
    rec_text(0, 0, line);
    p = put_tenths(line, "see ", ms.see);
    p = put_tenths(p, " draw ", ms.draw);
    p = put_tenths(p, " bake ", ms.bake);
    put_tenths(p, " game ", ms.game);
    rec_text(0, 1, line);
    p = put_tenths(line, "wait ", ms.wait);
    p = put_tenths(p, " send ", ms.send);
    p = text_number(text_put(p, " tri "), (int)frame_stats.triangles);
    p = text_number(text_put(p, " drop "), (int)frame_stats.dropped);
    p = text_number(text_put(p, " people "), figure_stats.drawn);
    rec_text(0, 2, line);
    if (!rec_in_fast_memory()) rec_text(0, 3, "slow: close other programs");
}

static void log_line(void) {
    static uint32_t at;
    static char line[256];
    static int failed;
    if (failed) return;
    char *p = line;
    if (!at) p = text_put(p, "map x y z yaw light ms see draw bake game wait send triangles dropped kb surfaces late fast figures figure_us reads sounds sound_us sound_reads\n");
    p = text_put(p, current_map);
    for (int i = 0; i < 3; ++i) p = text_number(text_put(p, " "), (int)view_eye[i]);
    p = text_number(text_put(p, " "), (int)view_turn[1]);
    p = text_put(p, draw_vertex_light ? " corner" : " baked");
    const uint32_t times[] = {ms.frame, ms.see, ms.draw, ms.bake, ms.game, ms.wait, ms.send};
    for (int i = 0; i < 7; ++i) p = put_tenths(p, " ", times[i]);
    p = text_number(text_put(p, " "), (int)frame_stats.triangles);
    p = text_number(text_put(p, " "), (int)frame_stats.dropped);
    p = text_number(text_put(p, " "), (int)((frame_stats.bytes + surf_stats.uploaded) / 1024));
    p = text_number(text_put(p, " "), (int)(surf_stats.made + surf_stats.reused));
    p = text_number(text_put(p, " "), (int)surf_stats.late);
    p = text_number(text_put(p, " "), rec_in_fast_memory());
    p = text_number(text_put(p, " "), figure_stats.drawn);
    p = text_number(text_put(p, " "), (int)figure_stats.us);
    p = text_number(text_put(p, " "), figure_stats.reads);
    p = text_number(text_put(p, " "), sound_stats.playing);
    p = text_number(text_put(p, " "), (int)sound_stats.us);
    p = text_number(text_put(p, " "), (int)sound_stats.reads);
    p = text_put(p, "\n");
    // Without a card each try stalls the game, so the first failure ends the log.
    if (plat_file_write("/hl/walk.txt", line, at, (uint32_t)(p - line)) == 0) at += (uint32_t)(p - line);
    else failed = 1;
}

static void look_around(int *wheel) {
    int dx, dy;
    plat_mouse(&dx, &dy, wheel);
    float speed = (float)(options.mouse + 1) * (1.0f / 60) * (float)view_fov * (1.0f / 90);
    view_angles[1] -= (float)dx * speed;
    view_angles[0] += (float)(options.invert ? -dy : dy) * speed;
    if (view_angles[1] >= 360) view_angles[1] -= 360;
    if (view_angles[1] < 0) view_angles[1] += 360;
    if (view_angles[0] > 89) view_angles[0] = 89;
    if (view_angles[0] < -89) view_angles[0] = -89;
}

static void control(float seconds) {
    static int choosing;                        // the button that chose a weapon does not fire it
    MoveInput in = {0};
    int wheel;
    look_around(&wheel);
    unsigned mouse = plat_mouse_buttons();
    float speed = plat_key(KEY_SHIFT) ? 120 : 400;
    in.forward = speed * (float)(plat_key(KEY_W) - plat_key(KEY_S));
    in.side = speed * (float)(plat_key(KEY_D) - plat_key(KEY_A));
    in.buttons = (plat_key(KEY_SPACE) ? MOVE_JUMP : 0) | (plat_key(KEY_CTRL) ? MOVE_CROUCH : 0) | (plat_key(KEY_R) ? MOVE_RELOAD : 0) |
                 (plat_key(KEY_E) ? MOVE_USE : 0) | (in.forward > 0 ? MOVE_FORWARD : in.forward < 0 ? MOVE_BACK : 0) |
                 (in.side > 0 ? MOVE_RIGHT : in.side < 0 ? MOVE_LEFT : 0);      // trains are driven with these
    for (unsigned i = 0; i < 5; ++i) if (key_pressed(KEY_1 + i)) hud_slot((int)i);
    hud_step(-wheel);
    if (mouse & MOUSE_LEFT && hud_choosing()) {
        const char *name = hud_choose();
        if (name) client_run(name);
        choosing = 1;
    }
    if (!(mouse & MOUSE_LEFT)) choosing = 0;
    if (mouse & MOUSE_LEFT && !choosing) in.buttons |= MOVE_ATTACK;
    if (mouse & MOUSE_RIGHT) in.buttons |= MOVE_ATTACK2;
    if (key_pressed(KEY_Q)) client_run("lastinv");
    if (key_pressed(KEY_F)) action = LIGHT_SWITCH;
    if (key_pressed(KEY_F1)) options.speed ^= 1;
    if (options.speed) {                        // for looking at the maps
        if (key_pressed(KEY_V)) client_fly(flying ^= 1);
        if (key_pressed(KEY_L)) draw_vertex_light ^= 1;
    }
    if (flying) in.up = 320.0f * (float)(plat_key(KEY_SPACE) - plat_key(KEY_CTRL));
    in.impulse = action;
    float before = server.time;
    game_frame(&in, seconds);
    if (server.time != before && action) {      // a frame too short for a step leaves it to the next one
        if (action == ALL_WEAPONS) {
            sound_quiet();                      // twenty pickups at once
            game_events.autosave = 1;           // dying leads back to a player who has them
        }
        action = 0;
        setting_put("sv_cheats", 0);
    }
    hud_geiger(seconds);
    client_view(view_eye, view_turn);
    play_sounds();
    scene_update();
    figure_prepare(0);
}

// Shows the frame the GPU is drawing. Its swap may still be pending afterwards.
static int present(int wait) {
    if (submitted < 0) return 0;
    uint32_t swap[2] = {(uint32_t)submitted, 0x68316c31};
    int result = plat_gpu(GPU_PRESENT_BEGIN, swap, 2);
    if (result == -1) return plat_gpu(GPU_PRESENT, swap, 2);        // firmware without overlapped swaps
    return result < 0 || !wait ? result : plat_gpu(GPU_PRESENT_END, 0, 0);
}

static int frame(int number) {
    int sample = options.speed && !menu.open && number % SAMPLE_EVERY == 0;       // costs time, so only while shown
    uint32_t t0 = plat_micros(), t1;
    if (sample) {
        world_draw(view_eye, view_turn, (float)view_fov, nothing);
        t1 = plat_micros();
        average(&ms.see, t1 - t0);
        t0 = t1;
    }
    // Built while the GPU draws the frame before.
    rec_begin(SKY);
    surf_begin_frame(UPLOAD_BUDGET);
    sheet_begin();
    if (!menu.open || menu.in_game) {
        draw_map(&map, view_eye, view_turn, (float)view_fov);
        draw_fade();
    }
    if (menu.open) menu_draw();
    else {
        hud_draw(1);
        draw_messages();
        if (options.speed) draw_overlay();
    }
    rec_prepare();
    t1 = plat_micros();
    average(&ms.draw, t1 - t0 - surf_stats.bake_us);
    average(&ms.bake, surf_stats.bake_us);
    // A sampled frame waits for the swap here, to tell waiting from sending.
    if (present(sample) < 0) return -1;
    // After a finished swap the firmware may show a banner and swap again, so ask.
    int target = submitted < 0 || sample ? plat_gpu(GPU_BACK, 0, 0) : submitted ^ 1;
    submitted = -1;
    if (target < 0) return -1;
    t0 = plat_micros();
    if (sample) average(&ms.wait, t0 - t1);
    if (rec_upload(target) < 0 || figure_flush() < 0 || surf_flush() < 0 || sheet_flush() < 0 || rec_submit() < 0) return -1;
    if (sample) average(&ms.send, plat_micros() - t0);
    submitted = target;
    return 0;
}

// The game's own picture until the first frame of a map. The surfaces it overwrites are made again for that map.
// Shows the frame begun before, and waits for it.
static int show(void) {
    rec_prepare();
    int target = plat_gpu(GPU_BACK, 0, 0);
    if (target < 0 || rec_upload(target) < 0 || rec_submit() < 0) return -1;
    submitted = target;
    int result = present(1);
    submitted = -1;
    return result;
}

static void loading(void) {
    present(1);
    submitted = -1;
    sound_pause();
    rec_begin(SKY);
    loading_picture();
    show();
}

// To a map, or back to the menu with the reason if that fails.
static void go(const char *name, int how, const char *landmark) {
    loading();
    trouble = load_map(name, how, landmark);
    if (trouble) { menu_open(0); menu.note = trouble; }
    else menu_close();
    keys_forget();
    int dx, dy, wheel;
    plat_mouse(&dx, &dy, &wheel);               // movement made while loading
}

static void start_game(const char *name) {
    save_forget_levels();
    go(name, ENTER_NEW, "");
    if (!trouble) save_game(SAVE_AUTO);         // where dying leads back to
}

static void open_game(int slot) {
    SaveInfo info;
    loading();
    if (save_open(slot, &info)) go(info.map, ENTER_SAVED, "");
    else {
        current_map[0] = 0;                     // its levels are mixed up with the other game's now
        menu_open(0);
        menu.note = "This game cannot be loaded";
    }
}

// Returns 1 to leave the program.
static int choose_in_menu(void) {
    switch (menu_step()) {
    case MENU_RESUME: menu_close(); keys_forget(); break;
    case MENU_NEW: start_game(menu.map); break;
    case MENU_CHAPTER:
        start_game(menu.map);
        if (trouble || !strcmp(menu.map, "c0a0") || !strcmp(menu.map, "c1a0")) break;
        if (!strcmp(menu.map, "c1a1")) {        // only the suit has been found
            edict_num(PLAYER)->v.weapons |= (int)(1u << 31);
            game_events.autosave = 1;
        } else {
            setting_put("sv_cheats", 1);        // later chapters expect the player to have found weapons
            action = ALL_WEAPONS;
        }
        break;
    case MENU_LOAD: open_game(menu.slot); break;
    case MENU_SAVE:
        if (save_game(menu.slot)) { menu_close(); keys_forget(); message_title("GAMESAVED"); }
        else { menu_open(1); menu.note = "The game could not be saved"; }
        break;
    case MENU_LEAVE: current_map[0] = 0; sound_quiet(); menu_open(0); break;
    case MENU_QUIT: return 1;
    default: break;
    }
    return 0;
}

// What the game and the keys ask for between two frames. Returns 1 if a map was loaded.
static int follow_events(void) {
    if (game_events.ended) { current_map[0] = 0; sound_quiet(); menu_open(0); return 1; }
    if (game_events.next_map[0]) {
        char name[32], landmark[32];
        strcpy(name, game_events.next_map);
        strcpy(landmark, game_events.landmark);
        go(name, ENTER_EXIT, landmark);
        return 1;
    }
    if (game_events.reload || key_pressed(KEY_F7)) {        // the game asks for a reload when the player has died
        int slot = game_events.reload ? save_newest() : SAVE_QUICK;
        SaveInfo info = {0};
        if (slot >= 0) save_look(slot, &info);
        if (info.used) open_game(slot);
        else if (game_events.reload) { char name[32]; strcpy(name, current_map); start_game(name); }
        else return 0;
        return 1;
    }
    int quick = key_pressed(KEY_F6);
    if (quick || game_events.autosave) {
        game_events.autosave = 0;
        present(1);                             // the last picture stays while the card is busy
        submitted = -1;
        sound_pause();
        if (save_game(quick ? SAVE_QUICK : SAVE_AUTO) && quick) message_title("GAMESAVED");
        return 1;
    }
    if (key_pressed(KEY_ESCAPE)) { sound_pause(); menu_open(1); return 1; }
    return 0;
}

int main(void) {
    if (text_upload()) return 1;
    sound_init();
    options_load();
    if (!first_map[0] && !intro_play(show) && text_upload()) return 1;
    loading();
    if (!game_init()) return 4;
    map_memory = arena_mark();
    plat_mouse_capture(1);
    if (first_map[0]) start_game(first_map);
    else menu_open(0);
    uint32_t last = plat_micros(), last_log = last;
    for (int number = 1;; ++number) {
        int event = plat_focus_event(), failed = 0;
        if (event != FOCUS_LOST && event != FOCUS_GAINED) {
            uint32_t now = plat_micros(), passed = now - last;
            last = now;
            if (menu.open) {
                if (choose_in_menu()) break;
                if (!menu.open) { last = plat_micros(); continue; }
                failed = frame(number) < 0;
            } else {
                average(&ms.frame, passed);
                control((float)passed * 1e-6f);
                average(&ms.game, plat_micros() - now);
                if (follow_events()) { last = plat_micros(); continue; }
                failed = frame(number) < 0;
                if (options.speed && now - last_log > LOG_US) { last_log = now; log_line(); }
            }
        }
        if (failed || event == FOCUS_LOST) {
            // Another program has the screen, or the GPU was reset. Wait to get it back.
            for (int waited = 0; (event = event == FOCUS_GAINED ? event : plat_focus_event()) != FOCUS_GAINED; waited += 20) {
                if (event == FOCUS_LOST) failed = 0;
                if (failed && waited > 2000) return 2;
                plat_sleep(20);
            }
        }
        if (event == FOCUS_GAINED) {
            submitted = -1;
            figure_forget();
            sheet_forget();
            surf_forget_all();          // graphics memory now holds the other program's data
            if (text_upload()) return 3;        // these uploads wait for the GPU, so none after them meets an old pass
            plat_mouse_capture(1);
            int dx, dy, wheel;
            plat_mouse(&dx, &dy, &wheel);
            last = plat_micros();
        }
    }
    present(1);
    plat_mouse_capture(0);
    return 0;
}
