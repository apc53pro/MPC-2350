// The menus as the game has them: the entries of resource/GameMenu.res, and dialogs laid out like its .res files in the
// colors and fonts of TrackerScheme.res. Chapters is an addition, in the place of the button for Half-Life: Uplink.
#include "menu.h"
#include "engine/server.h"
#include "platform/plat.h"
#include "render/records.h"
#include "render/sheet.h"
#include "sound/sound.h"

enum { PAGE_MAIN, PAGE_NEW, PAGE_CHAPTERS, PAGE_LOAD, PAGE_SAVE, PAGE_OPTIONS, PAGE_QUIT };
enum { ENTRY, LABEL, BUTTON, CHECK, SLIDER, COMBO, LIST };
enum { WIDGETS = 14, ROWS = 20, WIDE = 40, ROW_HIGH = 14, OPTIONS_MAGIC = 0x324f4c48 };
enum { ENTRY_LEFT = 44, ENTRY_STEP = 34, ENTRY_LAST = 420 };
typedef struct { uint8_t kind; int8_t id; int16_t x, y, w, h; const char *text; } Widget;     // places inside the dialog

Options options = {OPTIONS_MAGIC, 5, 8, 8, 0, 0};
struct Menu menu;
static Options edited;                  // until OK
static Widget widget[WIDGETS];
static struct { char text[WIDE], more[16]; int8_t value; } row[ROWS];
static int page, count, focus, rows, chosen, first_row, skill = 2, sliding = -1;
static struct { int x, y, w, h; const char *title; } dialog;
static int pointer_x = SCREEN_W / 2, pointer_y = SCREEN_H / 2;
static uint8_t down[256];

int key_pressed(unsigned key) {
    int now = plat_key(key), was = down[key];
    down[key] = (uint8_t)now;
    return now && !was;
}
static int mouse_down;
void keys_forget(void) {
    memset(down, 1, sizeof down);
    mouse_down = 1;
}

// Where each chapter starts, and the key of its name in the game's titles.txt.
static const struct { const char *map, *title; } chapters[] = {
    {"t0a0", "T0A0TITLE"}, {"c0a0", "C0A0TITLE"}, {"c1a0", "C0A1TITLE"}, {"c1a1", "C1A1TITLE"}, {"c1a2", "C1A2TITLE"},
    {"c1a3", "C1A3TITLE"}, {"c1a4", "C1A4TITLE"}, {"c2a1", "C2A1TITLE"}, {"c2a2", "C2A2TITLE"}, {"c2a3", "C2A3TITLE"},
    {"c2a4", "C2A4TITLE1"}, {"c2a4d", "C2A4TITLE2"}, {"c2a5", "C2A5TITLE"}, {"c3a1", "C3A1TITLE"}, {"c3a2", "C3A2TITLE"},
    {"c4a1", "C4A1TITLE"}, {"c4a2", "C4A2TITLE"}, {"c4a1a", "C4A1ATITLE"}, {"c4a3", "C4A3TITLE"}, {"c5a1", "C5TITLE"}};
enum { CHAPTERS = sizeof chapters / sizeof *chapters };

void map_title(const char *map, char *to, int size) {
    int best = -1;
    for (int i = 0; i < CHAPTERS; ++i) {
        const char *name = chapters[i].map;
        size_t n = strlen(name);
        // The longest name that this one starts with. Parts after c2a4d belong to its chapter as well.
        if (!strncmp(map, name, n) && (best < 0 || n > strlen(chapters[best].map))) best = i;
        else if (n == 5 && !strncmp(map, name, 4) && map[4] > name[4]) best = i;
    }
    if (best < 0 || !title_text(chapters[best].title, to, size)) { strncpy(to, map, (size_t)size - 1); to[size - 1] = 0; }
}

static void set_volumes(const Options *o) {
    sound_volume = (float)o->volume * 0.125f;
    music_volume = (float)o->music * 0.125f;
}

void options_load(void) {
    Options o;
    if (!plat_file_read("/hl/options.dat", &o, 0, sizeof o) && o.magic == OPTIONS_MAGIC && o.mouse >= 0 && o.mouse <= 10 && o.volume >= 0 && o.volume <= 10 && o.music >= 0 && o.music <= 10)
        options = o;
    set_volumes(&options);
}

// ---- What is on a page.

enum { DO_RESUME, DO_NEW, DO_SAVE, DO_LOAD, DO_OPTIONS, DO_LEAVE, DO_QUIT,          // the entries, as in fontconv.py
       DO_TRAIN, DO_PLAY, DO_CHAPTERS, DO_OK, DO_CANCEL, SET_SKILL, SET_INVERT, SET_SPEED, SET_MOUSE, SET_VOLUME, SET_MUSIC };

static void add(int kind, int id, int x, int y, int w, int h, const char *text) {
    if (count < WIDGETS) widget[count++] = (Widget){(uint8_t)kind, (int8_t)id, (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, text};
}
static void open_dialog(int w, int h, const char *title) {
    dialog.x = (SCREEN_W - w) / 2; dialog.y = (SCREEN_H - h) / 2; dialog.w = w; dialog.h = h; dialog.title = title;
}
static void add_row(int value, const char *text, const char *more) {
    if (rows == ROWS) return;
    strncpy(row[rows].text, text, WIDE - 1);
    strncpy(row[rows].more, more, sizeof row[0].more - 1);
    row[rows++].value = (int8_t)value;
}

static void add_slots(int saving) {
    static const char *const names[] = {"[autosave] ", "[quick] "};
    int empty = 0;
    for (int i = saving ? SAVE_QUICK + 1 : 0; i < SAVE_SLOTS; ++i) {
        char line[80], title[WIDE], time[16];
        SaveInfo info;
        save_look(i, &info);
        if (!info.used) {
            if (saving && !empty++) add_row(i, "New saved game", "New");
            continue;
        }
        map_title(info.map, title, sizeof title);
        snprintf(line, sizeof line, "%s%s", i <= SAVE_QUICK ? names[i] : "", title);
        snprintf(time, sizeof time, "%d:%02d", (int)info.time / 60, (int)info.time % 60);
        add_row(i, line, time);
    }
}

static void add_list(const char *help, const char *ok) {
    open_dialog(508, 414, page == PAGE_SAVE ? "Save Game" : page == PAGE_LOAD ? "Load Game" : "Chapters");
    add(LABEL, 0, 20, 30, 470, 50, help);
    add(LIST, DO_OK, 16, 82, 478, 288, NULL);
    add(BUTTON, DO_OK, 282, 378, 102, 24, ok);
    add(BUTTON, DO_CANCEL, 394, 378, 102, 24, "Cancel");
    focus = 1;
}

static void show(int to) {
    static const char *const entries[] = {"Resume game", "New game", "Save game", "Load game", "Options", "Leave game", "Quit"};
    page = to;
    count = focus = rows = chosen = first_row = 0;
    sliding = -1;
    memset(row, 0, sizeof row);
    switch (page) {
    case PAGE_MAIN: {
        int y = ENTRY_LAST - (menu.in_game ? 6 : 3) * ENTRY_STEP;
        dialog.x = dialog.y = 0;
        for (int i = 0; i <= DO_QUIT; ++i) {
            if (!menu.in_game && (i == DO_RESUME || i == DO_SAVE || i == DO_LEAVE)) continue;
            add(ENTRY, i, ENTRY_LEFT, y, type_width(FONT_MENU, entries[i]), type_height(FONT_MENU), entries[i]);
            y += ENTRY_STEP;
        }
        break;
    }
    case PAGE_NEW:
        open_dialog(280, 302, "New Game");
        add(LABEL, 0, 40, 40, 220, 24, "Select Difficulty");
        add(COMBO, SET_SKILL, 40, 68, 200, 24, NULL);
        add(BUTTON, DO_TRAIN, 40, 120, 200, 24, "Training Room");
        add(BUTTON, DO_PLAY, 40, 180, 200, 24, "Play Half-Life");
        add(BUTTON, DO_CHAPTERS, 40, 216, 200, 24, "Chapters");
        add(BUTTON, DO_CANCEL, 166, 264, 72, 24, "Cancel");
        focus = 3;
        break;
    case PAGE_CHAPTERS:
        add_list("Select a chapter in the list below, then press 'Play'.", "Play");
        for (int i = 1; i < CHAPTERS; ++i) { char title[WIDE]; map_title(chapters[i].map, title, sizeof title); add_row(i, title, chapters[i].map); }
        break;
    case PAGE_LOAD: add_list("Select a saved game in the list below, then press 'Load game'.", "Load"); add_slots(0); break;
    case PAGE_SAVE:
        add_list("Select 'New Saved Game' in the list to create a new file, or select\na previously saved game to overwrite a file.", "Save");
        add_slots(1);
        break;
    case PAGE_OPTIONS:
        open_dialog(512, 400, "Options");
        add(CHECK, SET_INVERT, 30, 40, 160, 24, "Invert mouse");
        add(LABEL, 0, 208, 40, 280, 24, "Reverse mouse up-down axis");
        add(CHECK, SET_SPEED, 30, 68, 160, 24, "Show speed");
        add(LABEL, 0, 208, 68, 280, 24, "Frames a second and times, also F1");
        add(LABEL, 0, 34, 116, 164, 24, "Aim sensitivity");
        add(SLIDER, SET_MOUSE, 34, 140, 272, 40, NULL);
        add(LABEL, 0, 34, 196, 200, 24, "Sound effects volume");
        add(SLIDER, SET_VOLUME, 34, 220, 272, 40, NULL);
        add(LABEL, 0, 34, 276, 200, 24, "Music volume");
        add(SLIDER, SET_MUSIC, 34, 300, 272, 40, NULL);
        add(BUTTON, DO_OK, 284, 364, 102, 24, "OK");
        add(BUTTON, DO_CANCEL, 398, 364, 102, 24, "Cancel");
        edited = options;
        break;
    case PAGE_QUIT:
        open_dialog(300, 130, "Quit game");
        add(LABEL, 0, 20, 40, 260, 24, "Do you wish to stop playing now?");
        add(BUTTON, DO_OK, 84, 92, 96, 24, "Quit game");
        add(BUTTON, DO_CANCEL, 190, 92, 90, 24, "Cancel");
        focus = 1;
        break;
    }
}

void menu_open(int in_game) {
    if (!menu.open || menu.in_game != in_game) sheet_large(!in_game);
    menu.in_game = in_game;
    menu.open = 1;
    menu.note = NULL;
    keys_forget();
    show(PAGE_MAIN);
}
void menu_close(void) {
    if (menu.open) sheet_large(0);
    menu.open = 0;
}

// ---- What the player does.

static int *value_of(int id) { return id == SET_MOUSE ? &edited.mouse : id == SET_VOLUME ? &edited.volume : id == SET_MUSIC ? &edited.music : id == SET_INVERT ? &edited.invert : &edited.speed; }

static void change(const Widget *w, int by) {
    if (w->kind == COMBO) skill = (skill - 1 + by + 3) % 3 + 1;
    else if (w->kind == CHECK) *value_of(w->id) ^= 1;
    else if (w->kind == SLIDER) {
        int v = *value_of(w->id) + by;
        *value_of(w->id) = v < 0 ? 0 : v > 10 ? 10 : v;
        set_volumes(&edited);                   // heard at once
    }
}

static void cancel(void) {
    set_volumes(&options);
    show(page == PAGE_CHAPTERS ? PAGE_NEW : PAGE_MAIN);
}

static MenuAction play(const char *map, MenuAction how) {
    setting_put("skill", (float)skill);
    menu.map = map;
    return how;
}

static MenuAction pick(int id) {
    int v = rows ? row[chosen].value : -1;
    switch (id) {
    case DO_RESUME: return MENU_RESUME;
    case DO_NEW: show(PAGE_NEW); break;
    case DO_SAVE: show(PAGE_SAVE); break;
    case DO_LOAD: show(PAGE_LOAD); break;
    case DO_OPTIONS: show(PAGE_OPTIONS); break;
    case DO_LEAVE: return MENU_LEAVE;
    case DO_QUIT: show(PAGE_QUIT); break;
    case DO_TRAIN: return play(chapters[0].map, MENU_NEW);
    case DO_PLAY: return play(chapters[1].map, MENU_NEW);
    case DO_CHAPTERS: show(PAGE_CHAPTERS); break;
    case DO_CANCEL: cancel(); break;
    case DO_OK:
        if (page == PAGE_QUIT) return MENU_QUIT;
        if (page == PAGE_OPTIONS) {
            options = edited;
            show(PAGE_MAIN);
            if (plat_file_write("/hl/options.dat", &options, 0, sizeof options)) menu.note = "The options could not be saved";
        } else if (v < 0) break;
        else if (page == PAGE_CHAPTERS) return play(chapters[v].map, MENU_CHAPTER);
        else { menu.slot = v; return page == PAGE_SAVE ? MENU_SAVE : MENU_LOAD; }
    }
    return MENU_NOTHING;
}

static int shown_rows(const Widget *list) { return (list->h - 22) / ROW_HIGH; }
static void choose_row(int to) {
    int shown = shown_rows(&widget[focus]);
    chosen = to;
    if (chosen < first_row) first_row = chosen;
    if (chosen >= first_row + shown) first_row = chosen - shown + 1;
}

// Up and down go through a list first, then to the next control.
static void move_focus(int by, int through_list) {
    if (through_list && widget[focus].kind == LIST && chosen + by >= 0 && chosen + by < rows) { choose_row(chosen + by); return; }
    do focus = (focus + by + count) % count; while (widget[focus].kind == LABEL);
}

static int hit(const Widget *w) {
    int x = pointer_x - dialog.x - w->x, y = pointer_y - dialog.y - w->y;
    return w->kind != LABEL && x >= 0 && y >= 0 && x < w->w && y < w->h;
}
static void slide(const Widget *w) {
    int v = ((pointer_x - dialog.x - w->x - 8) * 10 + (w->w - 16) / 2) / (w->w - 16);
    change(w, v - *value_of(w->id));
}

static MenuAction use_mouse(void) {
    int dx, dy, wheel, held = (plat_mouse_buttons() & MOUSE_LEFT) != 0, clicked = held && !mouse_down;
    mouse_down = held;
    plat_mouse(&dx, &dy, &wheel);
    pointer_x += dx; pointer_y += dy;
    pointer_x = pointer_x < 0 ? 0 : pointer_x > SCREEN_W - 1 ? SCREEN_W - 1 : pointer_x;
    pointer_y = pointer_y < 0 ? 0 : pointer_y > SCREEN_H - 1 ? SCREEN_H - 1 : pointer_y;
    if (!held) sliding = -1;
    if (sliding >= 0) slide(&widget[sliding]);
    if (wheel && widget[focus].kind == LIST && rows) {
        int to = chosen - wheel;
        choose_row(to < 0 ? 0 : to >= rows ? rows - 1 : to);
    }
    if (clicked && page != PAGE_MAIN && pointer_x >= dialog.x + dialog.w - 26 && pointer_x < dialog.x + dialog.w &&
        pointer_y >= dialog.y && pointer_y < dialog.y + 26) { cancel(); return MENU_NOTHING; }
    if (!dx && !dy && !clicked) return MENU_NOTHING;
    for (int i = 0; i < count; ++i) {
        const Widget *w = &widget[i];
        if (!hit(w)) continue;
        if (w->kind == ENTRY || w->kind == BUTTON || clicked) focus = i;
        if (!clicked) break;
        if (w->kind == ENTRY || w->kind == BUTTON) return pick(w->id);
        if (w->kind == SLIDER) { sliding = i; slide(w); }
        else if (w->kind == LIST) {
            int line = (pointer_y - dialog.y - w->y - 20) / ROW_HIGH + first_row;
            if (pointer_y - dialog.y - w->y < 20 || line >= rows || line >= first_row + shown_rows(w)) break;
            if (line == chosen) return pick(w->id);         // a second click
            chosen = line;
        } else change(w, 1);
        break;
    }
    return MENU_NOTHING;
}

MenuAction menu_step(void) {
    MenuAction action = use_mouse();
    int move = key_pressed(KEY_ARROW_DOWN) - key_pressed(KEY_ARROW_UP) + key_pressed(KEY_S) - key_pressed(KEY_W);
    int side = key_pressed(KEY_ARROW_RIGHT) - key_pressed(KEY_ARROW_LEFT), tab = key_pressed(KEY_TAB);
    // All are asked, so that none counts later.
    int enter = key_pressed(KEY_ENTER), space = key_pressed(KEY_SPACE), escape = key_pressed(KEY_ESCAPE);
    if (action) return action;
    if (move || side || tab || enter || space) menu.note = NULL;
    if (move) move_focus(move > 0 ? 1 : -1, 1);
    if (tab) move_focus(1, 0);
    const Widget *w = &widget[focus];
    if (side) {
        if (w->kind == BUTTON || w->kind == LIST) move_focus(side > 0 ? 1 : -1, 0);
        else if (w->kind != ENTRY) change(w, side);
    }
    if (escape) {
        if (page == PAGE_MAIN) return menu.in_game ? MENU_RESUME : MENU_NOTHING;
        cancel();
    } else if (enter || space) {
        if (w->kind == CHECK || w->kind == COMBO) change(w, 1);
        else return pick(w->kind == SLIDER ? DO_OK : w->id);
    }
    return MENU_NOTHING;
}

// ---- Drawing.

static const uint32_t CONTROL = RGB(76, 88, 68), LIGHT = RGB(136, 145, 128), DARK = RGB(40, 46, 34), WINDOW = RGB(62, 70, 55), CHOSEN = RGB(149, 136, 49);
enum { INK_ENTRY = INK_MENU, INK_ARMED, INK_SHADOW, INK_HINT, INK_TEXT, INK_BRIGHT, INK_YELLOW, INK_DIM, INK_LIST, INK_CHOSEN, INK_NOTE, INK_HEAD };

static void set_inks(void) {
    ink_set(INK_ENTRY, RGB(238, 174, 0), 0);
    ink_set(INK_ARMED, RGB(255, 186, 0), RGB(140, 98, 36));     // in front of its glow
    ink_set(INK_SHADOW, RGB(8, 8, 8), RGB(8, 8, 8));
    ink_set(INK_HINT, RGB(104, 104, 104), 0);
    ink_set(INK_TEXT, RGB(216, 222, 211), CONTROL);
    ink_set(INK_BRIGHT, RGB(255, 255, 255), CONTROL);
    ink_set(INK_YELLOW, RGB(196, 181, 80), WINDOW);
    ink_set(INK_DIM, RGB(160, 170, 149), CONTROL);
    ink_set(INK_LIST, RGB(216, 222, 211), WINDOW);
    ink_set(INK_CHOSEN, RGB(255, 255, 255), CHOSEN);
    ink_set(INK_NOTE, RGB(216, 222, 211), 0);
}

static void border(int x, int y, int w, int h, int raised) {
    uint32_t a = raised ? LIGHT : DARK, b = raised ? DARK : LIGHT;
    rec_box(x, y, w, 1, a);
    rec_box(x, y, 1, h, a);
    rec_box(x, y + h - 1, w, 1, b);
    rec_box(x + w - 1, y, 1, h, b);
}

static void draw_entry(const Widget *w, int armed) {
    static const char *const hints[] = {"", "Start a new single player game.", "", "Load a previously saved game.",
                                        "Change game settings, configure controls.", "", "Quit playing Half-Life."};
    if (armed) {
        char glow[] = "glow_0";
        glow[5] = (char)('0' + w->id);
        picture_draw(glow, w->x - 16, w->y - 12);
        type_draw(FONT_HINT, INK_HINT, ENTRY_LEFT + 200, w->y + 5, hints[w->id]);
    }
    if (menu.in_game && !armed) type_draw(FONT_MENU, INK_SHADOW, w->x + 1, w->y + 1, w->text);
    type_draw(FONT_MENU, armed ? INK_ARMED : INK_ENTRY, w->x, w->y, w->text);
}

static void draw_list(const Widget *w, int x, int y, int focused) {
    rec_box(x, y, w->w, w->h, WINDOW);
    border(x, y, w->w, w->h, 0);
    rec_box(x + 1, y + 1, w->w - 2, 18, CONTROL);
    border(x + 1, y + 1, 360, 18, 1);
    border(x + 361, y + 1, w->w - 362, 18, 1);
    type_draw(FONT_DIALOG, INK_TEXT, x + 8, y + 2, page == PAGE_CHAPTERS ? "Chapter" : "Game");
    type_draw(FONT_DIALOG, INK_TEXT, x + 368, y + 2, page == PAGE_CHAPTERS ? "Map" : "Elapsed Time");
    for (int i = 0; i < shown_rows(w) && first_row + i < rows; ++i) {
        int n = first_row + i, top = y + 20 + i * ROW_HIGH, ink = n == chosen ? INK_CHOSEN : INK_LIST;
        if (n == chosen) {
            rec_box(x + 1, top, w->w - 2, ROW_HIGH, CHOSEN);
            if (focused) border(x + 1, top, w->w - 2, ROW_HIGH, 1);
        }
        type_draw(FONT_DIALOG, ink, x + 8, top - 1, row[n].text);
        type_draw(FONT_DIALOG, ink, x + 368, top - 1, row[n].more);
    }
    if (!rows) type_draw(FONT_DIALOG, INK_LIST, x + 8, y + 22, "There are no saved games");
}

static void draw_widget(const Widget *w, int focused) {
    static const char *const skills[] = {"Easy", "Medium", "Hard"};
    int x = dialog.x + w->x, y = dialog.y + w->y, ink = focused ? INK_BRIGHT : INK_TEXT;
    switch (w->kind) {
    case ENTRY: draw_entry(w, focused); break;
    case LABEL: {
        const char *s = w->text;
        for (int at = y + 4; s; at += 16) {
            type_draw(FONT_DIALOG, INK_DIM, x, at, s);
            if ((s = strchr(s, '\n'))) ++s;
        }
        break;
    }
    case BUTTON:
        if (focused) { rec_box(x - 1, y - 1, w->w + 2, w->h + 2, RGB(8, 8, 8)); rec_box(x, y, w->w, w->h, CONTROL); }
        border(x, y, w->w, w->h, 1);
        type_draw(FONT_DIALOG, ink, x + 8, y + 4, w->text);
        break;
    case CHECK:
        rec_box(x, y + 5, 14, 14, WINDOW);
        border(x, y + 5, 14, 14, 0);
        if (*value_of(w->id)) for (int i = 0; i < 7; ++i) rec_box(x + 3 + i, y + 5 + (i < 3 ? 6 + i : 10 - i), 1, 3, RGB(196, 181, 80));
        type_draw(FONT_DIALOG, ink, x + 22, y + 4, w->text);
        break;
    case SLIDER: {
        int room = w->w - 16, at = x + 8 + *value_of(w->id) * room / 10;
        rec_box(x + 8, y + 10, room, 4, RGB(31, 31, 31));
        border(x + 8, y + 10, room, 4, 0);
        for (int i = 0; i <= 10; ++i) rec_box(x + 8 + i * room / 10, y + 24, 1, 5, RGB(127, 140, 127));
        rec_box(at - 4, y + 3, 8, 18, focused ? LIGHT : CONTROL);
        border(at - 4, y + 3, 8, 18, 1);
        break;
    }
    case COMBO:
        rec_box(x, y, w->w, w->h, WINDOW);
        border(x, y, w->w, w->h, 0);
        type_draw(FONT_DIALOG, focused ? INK_YELLOW : INK_LIST, x + 6, y + 4, skills[skill - 1]);
        for (int i = 0; i < 4; ++i) rec_box(x + w->w - 17 + i, y + 10 + i, 8 - i * 2, 1, RGB(160, 170, 149));
        break;
    case LIST: draw_list(w, x, y, focused); break;
    }
}

void menu_draw(void) {
    set_inks();
    rec_all_visible();
    if (!menu.in_game) {                // the large letters behind it all move slowly
        static const int16_t place[4][2] = {{262, 118}, {452, 118}, {240, 252}, {450, 252}};
        float t = (float)(plat_micros() >> 10) * 0.0003f;
        for (int i = 0; i < 4; ++i) {
            char name[] = "big_0";
            name[4] = (char)('0' + i);
            picture_draw(name, place[i][0] + (int)(13 * sinf(t + (float)i * 1.7f)), place[i][1] + (int)(8 * sinf(t * 0.7f + (float)i)));
        }
    }
    picture_draw("title_half", 64, 40);
    picture_draw("title_life", 320, 40);
    if (page != PAGE_MAIN) {
        rec_box(dialog.x, dialog.y, dialog.w, dialog.h, CONTROL);
        border(dialog.x, dialog.y, dialog.w, dialog.h, 1);
        type_draw(FONT_BOLD, INK_BRIGHT, dialog.x + 10, dialog.y + 7, dialog.title);
        type_draw(FONT_BOLD, INK_TEXT, dialog.x + dialog.w - 18, dialog.y + 6, "x");
    }
    for (int i = 0; i < count; ++i) draw_widget(&widget[i], i == focus);
    if (menu.note) type_draw(FONT_HINT, INK_NOTE, ENTRY_LEFT, 90, menu.note);
    // At the right and bottom edges the pointer stops where all of it is seen.
    picture_draw("pointer", pointer_x > SCREEN_W - 12 ? SCREEN_W - 12 : pointer_x, pointer_y > SCREEN_H - 18 ? SCREEN_H - 18 : pointer_y);
}
