// Messages from the game to the player: text on the screen and screen fades. All others are dropped.
#include "server.h"
#include "../core/assets.h"
#include "../core/pool.h"
#include "../core/text_scan.h"

enum { TEMP_ENTITY = 23, WEAPON_ANIMATION = 35, FIRST_USER_MESSAGE = 64, TITLE_CHANNEL = 4 };
enum { MSG_HUD_TEXT = FIRST_USER_MESSAGE, MSG_FADE, MSG_TITLE, MSG_TEXT, MSG_OTHER };
enum { FADE_OUT = 1, FADE_TIMES = 2, FADE_STAY = 4 };

static GameText shown_texts[MESSAGE_CHANNELS];
static struct { float start, length, hold; int flags; uint8_t color[4]; } fade;
static uint8_t buffer[600];
static int kind, length;

int message_number(const char *name) {
    return !strncmp(name, "HudText", 7) ? MSG_HUD_TEXT : !strcmp(name, "ScreenFade") ? MSG_FADE :
           !strcmp(name, "GameTitle") ? MSG_TITLE : !strcmp(name, "TextMsg") ? MSG_TEXT : hud_message_number(name) ? hud_message_number(name) : MSG_OTHER;
}
void messages_clear(void) {
    memset(shown_texts, 0, sizeof shown_texts);
    memset(&fade, 0, sizeof fade);
}
void message_begin(int type) { kind = type; length = 0; }
void message_byte(int v) { if (length < (int)sizeof buffer) buffer[length++] = (uint8_t)v; }
void message_short(int v) { message_byte(v); message_byte(v >> 8); }
void message_text(const char *s) {
    if (kind != TEMP_ENTITY && kind != MSG_HUD_TEXT && kind != MSG_TEXT && kind < HUD_MESSAGES) return;
    for (; *s && length < (int)sizeof buffer - 1; ++s) message_byte(*s);
    message_byte(0);
}
static int short_at(int i) { return (int16_t)(buffer[i] | buffer[i + 1] << 8); }
static float time_at(int i) { return (float)(uint16_t)short_at(i) * (1.0f / 256.0f); }

static char *line_end(char *s) { while (*s && *s != '\n') ++s; return s; }

// A text that titles.txt does not have is shown as it is.
static void show_plain(const char *text) {
    GameText *t = &shown_texts[TITLE_CHANNEL];
    *t = (GameText){.x = -1, .y = 0.7f, .hold = 5, .start = server.time, .color = {255, 255, 255}};
    strncpy(t->text, text, sizeof t->text - 1);
}

// The time to appear is then that of one letter.
static void write_out(GameText *t) {
    t->letter = t->fade_in;
    t->hold += t->fade_in * (float)strlen(t->text);
    t->fade_in = 0;
}

// Text from titles.txt: settings in lines starting with $, then NAME, {, the text, }.
static int find_title(const char *name, GameText *to) {
    int found = 0;
    uint32_t bytes;
    const char *titles = asset_find("titles.txt", &bytes);
    if (!titles) return 0;
    char *file = file_memory(bytes + 1);
    if (!file) return 0;
    int written = 0;                            // letter by letter
    GameText t = {.x = -1, .y = -1, .fade_in = 1, .hold = 4, .fade_out = 1, .color = {255, 255, 255}};
    memcpy(file, titles, bytes + 1);            // the pack ends each file with a zero
    for (char *s = file, *end; *s; s = *end ? end + 1 : end) {
        end = line_end(s);
        while (*s == ' ' || *s == '\t') ++s;
        if (*s == '$') {
            char word[16];
            float v[3];
            int n = 0;
            for (++s; *s > ' ' && n < 15; ++s) word[n++] = *s;
            word[n] = 0;
            scan_vector(s, v);
            if (!strcmp(word, "position")) { t.x = v[0]; t.y = v[1]; }
            else if (!strcmp(word, "color")) for (int i = 0; i < 3; ++i) t.color[i] = (uint8_t)v[i];
            else if (!strcmp(word, "color2")) for (int i = 0; i < 3; ++i) t.start_color[i] = (uint8_t)v[i];
            else if (!strcmp(word, "effect")) { written = v[0] == 2; t.flicker = v[0] == 1; }
            else if (!strcmp(word, "fxtime")) t.bright = v[0];
            else if (!strcmp(word, "fadein")) t.fade_in = v[0];
            else if (!strcmp(word, "fadeout")) t.fade_out = v[0];
            else if (!strcmp(word, "holdtime")) t.hold = v[0];
        } else if (*s && *s != '/' && *s != '\r' && *s != '\n') {
            size_t n = strlen(name);
            int match = !strncasecmp(s, name, n) && (unsigned char)s[n] <= ' ';
            while (*end && *end != '{') ++end;
            if (*end) end = line_end(end);
            char *text = *end ? end + 1 : end, *stop = text;
            while (*stop && !(*stop == '}' && (stop == text || stop[-1] == '\n'))) ++stop;
            if (match) {
                int k = 0;
                for (char *c = text; c < stop && k < (int)sizeof t.text - 1; ++c) if (*c != '\r') t.text[k++] = *c;
                while (k && t.text[k - 1] == '\n') --k;
                t.text[k] = 0;
                t.start = server.time;
                if (written) write_out(&t);
                *to = t;
                found = 1;
                break;
            }
            end = line_end(stop);
        }
    }
    pool_free(file);
    return found;
}

static void show_title(const char *name) {
    if (name[0] == '#') ++name;
    if (name[0] && !find_title(name, &shown_texts[TITLE_CHANNEL])) show_plain(name);
}

void message_title(const char *name) { show_title(name); }

int title_text(const char *name, char *to, int size) {
    static GameText t;
    if (!find_title(name, &t)) return 0;
    strncpy(to, t.text, (size_t)size - 1);
    to[size - 1] = 0;
    *line_end(to) = 0;
    return 1;
}

void message_end(void) {
    message_byte(0);
    buffer[length - 1] = buffer[sizeof buffer - 1] = 0;
    if (kind >= HUD_MESSAGES) hud_message(kind, buffer, length - 1);
    if (kind == WEAPON_ANIMATION) held_animate(buffer[0], buffer[1]);
    if (kind == TEMP_ENTITY) effects_message(buffer, length - 1);
    if (kind == TEMP_ENTITY && buffer[0] == 29 && length > 21) {
        GameText *t = &shown_texts[buffer[1] & 3];
        t->x = (float)short_at(2) * (1.0f / 8192);
        t->y = (float)short_at(4) * (1.0f / 8192);
        memcpy(t->color, buffer + 7, 3);
        memcpy(t->start_color, buffer + 11, 3);
        t->letter = 0;
        t->flicker = buffer[6] == 1;
        t->fade_in = time_at(15);
        t->fade_out = time_at(17);
        t->hold = time_at(19);
        const char *text = (const char *)buffer + (buffer[6] == 2 ? 23 : 21);
        strncpy(t->text, text, sizeof t->text - 1);
        if (buffer[6] == 2) { t->bright = time_at(21); write_out(t); }
        t->start = server.time;
    } else if (kind == MSG_HUD_TEXT) show_title((const char *)buffer);
    else if (kind == MSG_TEXT) show_title((const char *)buffer + 1);
    else if (kind == MSG_TITLE) show_title("GAMETITLE");
    else if (kind == MSG_FADE) {
        fade.start = server.time;
        fade.length = (float)(uint16_t)short_at(0) * (1.0f / 4096);
        fade.hold = (float)(uint16_t)short_at(2) * (1.0f / 4096);
        fade.flags = short_at(4);
        memcpy(fade.color, buffer + 6, 4);
    }
    kind = 0;
}

const GameText *message_shown(int channel, float *strength) {
    const GameText *t = &shown_texts[channel];
    float at = server.time - t->start;
    if (!t->text[0] || at < 0 || at > t->fade_in + t->hold + t->fade_out) return NULL;
    *strength = at < t->fade_in ? at / t->fade_in : at < t->fade_in + t->hold ? 1 : 1 - (at - t->fade_in - t->hold) / t->fade_out;
    return t;
}

int message_fade(uint8_t color[3], int *times) {
    *times = fade.flags & FADE_TIMES;
    float at = server.time - fade.start, part;
    memcpy(color, fade.color, 3);
    if (!fade.color[3] || at < 0) return 0;
    if (fade.flags & FADE_STAY) part = 1;
    else if (fade.flags & FADE_OUT) part = at < fade.length ? at / fade.length : at < fade.length + fade.hold ? 1 : 0;
    else part = at < fade.hold ? 1 : at < fade.hold + fade.length ? 1 - (at - fade.hold) / fade.length : 0;
    return (int)(part * (float)fade.color[3]);
}
