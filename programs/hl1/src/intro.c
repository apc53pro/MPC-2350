#include "intro.h"
#include "core/arena.h"
#include "core/cinepak.h"
#include "platform/plat.h"
#include "render/records.h"
#include "sound/sound.h"
#include <string.h>

// The file, written by tools/hlconv/introconv.py. Its sound is track 1.
typedef struct { char magic[4]; uint16_t width, height, rate, frames; uint32_t bytes; } FilmHead;
enum { PITCH = 512, ROWS = 256, PIECE = 32 * 1024, AHEAD = 4 * PIECE, TRACK = 1 };
static const char path[] = "/hl/media/valve.hlv";

static int key_down(void) {
    if (plat_mouse_buttons()) return 1;
    for (unsigned key = KEY_A; key <= KEY_ARROW_UP; ++key) if (plat_key(key)) return 1;
    return 0;
}

static int show_picture(const FilmHead *film, int (*show)(void)) {
    float w = film->width, h = film->height, x = ((float)SCREEN_W - w) * 0.5f, y = ((float)SCREEN_H - h) * 0.5f;
    const GpuTexture picture = {.base = VRAM_SURFACES, .width = PITCH, .height = ROWS, .pitch = PITCH * 2, .s_scale = 1, .t_scale = 1, .s_max = w, .t_max = h};
    const ScreenVert corner[4] = {{x, y, 0.5f, 1, 0, 0}, {x + w, y, 0.5f, 1, w, 0}, {x + w, y + h, 0.5f, 1, w, h}, {x, y + h, 0.5f, 1, 0, h}};
    rec_begin(0);
    rec_all_visible();
    rec_polygon(corner, 4, &picture, 0xffffff, NULL);
    return show();
}

// Waits for another program to give the screen back.
static void wait_for_focus(void) {
    music_play(0, 0);
    while (plat_focus_event() != FOCUS_GAINED) plat_sleep(20);
}

int intro_play(int (*show)(void)) {
    static const float still[3];
    static Cinepak codes;
    FilmHead film;
    uint32_t mark = arena_mark(), size, have = 0, at = 0, start = 0;
    int armed = 0, kept = 1;                            // armed: no key is held from before
    if (plat_file_size(path, &size) || size < sizeof film || plat_file_read(path, &film, 0, sizeof film) || memcmp(film.magic, "HLV1", 4) ||
        film.bytes != size - sizeof film || film.width > PITCH || film.height > ROWS || !film.rate) return 1;
    uint8_t *data = arena_alloc(film.bytes);
    uint16_t *picture = arena_alloc(PITCH * ROWS * 2);
    if (data && picture) {
        memset(picture, 0, PITCH * ROWS * 2);
        int top = 0, bottom = film.height;              // rows that graphics memory does not have yet
        for (uint32_t number = 0; number < film.frames;) {
            uint32_t frame = 0;
            int whole = at + 4 <= have && at + (frame = cinepak_size(data + at)) <= have, early = !start || (int32_t)(plat_micros() - start) < (int32_t)(number * 1000000u / film.rate);
            if (have < film.bytes && (!whole || (early && have - at < AHEAD))) {       // the card has time now, or must have it
                uint32_t bytes = film.bytes - have < PIECE ? film.bytes - have : PIECE;
                if (!start) bytes = film.bytes < AHEAD ? film.bytes : AHEAD;
                if (plat_file_read(path, data + have, sizeof film + have, bytes)) break;
                have += bytes;
            } else if (!whole) break;
            else if (start && early) plat_sleep(1);
            else {
                if (!start) { music_play(TRACK, 0); start = plat_micros(); }
                int first, last;
                if (cinepak_frame(&codes, data + at, frame, picture, film.width, film.height, PITCH, &first, &last)) break;
                at += frame;
                ++number;
                if (first < top) top = first;
                if (last > bottom) bottom = last;
                // If the next one is due already, this one is not shown.
                if (top < bottom && (int32_t)(plat_micros() - start) < (int32_t)(number * 1000000u / film.rate)) {
                    if (plat_upload(VRAM_SURFACES + (uint32_t)(top * PITCH * 2), picture + top * PITCH, (uint32_t)((bottom - top) * PITCH * 2)) || show_picture(&film, show) < 0) {
                        if (plat_focus_event() == FOCUS_LOST) { wait_for_focus(); kept = 0; }
                        break;
                    }
                    top = film.height;
                    bottom = 0;
                }
            }
            sound_update(still, still, 0, 0);
            if (plat_focus_event() == FOCUS_LOST) { wait_for_focus(); kept = 0; break; }
            int down = key_down();
            if (down && armed) break;
            if (!down) armed = 1;
        }
    }
    music_play(0, 0);
    for (int waited = 0; armed && key_down() && waited < 1000; waited += 10) plat_sleep(10);       // that key is not for the menu
    arena_release(mark);
    return kept;
}
