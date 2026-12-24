// Nano GPU renderer. Heap addresses below remain valid for one focus session.
// Pass scratch is recycled only after the submitted frame has been presented.
#include "narm_gpu.tch"

#define PG_PASS NARM_GPU_USER_HEAP
#define PG_RECORDS 0x28c000u
#define PG_PELLETS 0x290000u
#define PG_MAP 0x340000u
#define PG_ASSETS 0x400000u
// Header, texture, key and pitch, source, two corners; records keep a fixed
// stride and tile lists carry their length.
#define PG_SPRITE_WORDS 6
#define PG_DOT_WORDS 3
#define PG_RECORD_BYTES (PG_SPRITE_WORDS * 4)
#define PG_MAP_HEIGHT (DISPLAY_TILES_Y * 16)
#define PG_KEY 0xf81fu
#define PG_COLS NARM_GPU_TILE_COLUMNS
#define PG_TILES NARM_GPU_TILE_COUNT
#define PG_DRAW_COUNT 32
// A pellet lies in one bin. The widest label can span seven columns, and
// every item is at most 32 pixels high, so it can span at most two rows.
#define PG_MAX_REFS (DISPLAY_TILES_X * VISIBLE_TILES_Y + PG_DRAW_COUNT * 14)
#define PG_PASS_WORDS (8 + PG_TILES * 2 + PG_MAX_REFS)

_Static_assert(PG_PASS + PG_PASS_WORDS * 4 <= PG_RECORDS, "GPU pass heap overlap");
_Static_assert(PG_RECORDS + PG_DRAW_COUNT * PG_RECORD_BYTES <= PG_PELLETS,
               "GPU frame record heap overlap");
_Static_assert(PG_PELLETS + (VIEW_MAX_Y - VIEW_MIN_Y + 1) * AI_NODE_COUNT *
               PG_RECORD_BYTES <= PG_MAP, "GPU pellet record heap overlap");
_Static_assert(PG_MAP + PG_MAP_HEIGHT * NARM_GPU_COLOR_PITCH <= PG_ASSETS,
               "GPU maze heap overlap");

enum {
    PG_FRUIT, PG_PACMAN, PG_GHOSTS,
    PG_LABELS = PG_GHOSTS + NUM_GHOSTS,
    PG_SCORE = PG_LABELS + 8, PG_HIGH = PG_SCORE + 6, PG_LIVES = PG_HIGH + 6
};

enum {
    PG_TITLE, PG_SUBTITLE, PG_START, PG_TOGGLE, PG_ON, PG_OFF,
    PG_SCORE_TEXT, PG_HIGH_TEXT, PG_LIVES_TEXT, PG_READY, PG_OVER, PG_FINAL,
    PG_LABEL_COUNT
};

typedef struct PgDraw {
    unsigned base;
    short x, y, w, h;
    short source_x, texture_w, texture_h;
} PgDraw;

typedef struct PgBuffer {
    PgDraw scene[PG_DRAW_COUNT];
    unsigned char pellets[AI_NODE_COUNT];
    int layout;
    int view;
} PgBuffer;

static PgBuffer pg_buffers[2];
static PgDraw pg_scene[PG_DRAW_COUNT];
static PgDraw pg_record_cache[PG_DRAW_COUNT];
static unsigned short pg_record_clip[PG_DRAW_COUNT];
static unsigned short pg_pixels[16 * NARM_GPU_WIDTH];
static unsigned pg_pass[PG_PASS_WORDS];
static unsigned pg_record[PG_SPRITE_WORDS];
static unsigned pg_sprite_base[64][32];
static unsigned pg_pac_flip[5][4];
static unsigned pg_label_base[PG_LABEL_COUNT];
static unsigned pg_label_width[PG_LABEL_COUNT];
static unsigned pg_life, pg_digits, pg_pill;
static unsigned pg_next_asset, pg_token;
static unsigned pg_poll_at;
static int pg_ready, pg_focused;
static int pg_pending = -1;
static int pg_sprite_slot;

static int pg_upload(unsigned base, const void *data, unsigned size) {
    const unsigned char *bytes = data;
    while (size) {
        unsigned n = size > NARM_GPU_MAX_UPLOAD_BYTES ? NARM_GPU_MAX_UPLOAD_BYTES : size;
        int result = narm_gpu_write_heap(base, bytes, n);
        if (result) return result;
        base += n;
        bytes += n;
        size -= n;
    }
    return 0;
}

static unsigned pg_color(unsigned color) {
    unsigned r = color >> 5;
    unsigned g = (color >> 2) & 7;
    unsigned b = color & 3;
    return ((r * 31 / 7) << 11) | ((g * 63 / 7) << 5) | (b * 31 / 3);
}

static unsigned pg_rgb888(unsigned color) {
    unsigned r = (color >> 11) & 31;
    unsigned g = (color >> 5) & 63;
    unsigned b = color & 31;
    return ((r << 3) | (r >> 2)) |
           (((g << 2) | (g >> 4)) << 8) |
           (((b << 3) | (b >> 2)) << 16);
}

// Decode and scale an arcade ROM bitmap into a startup staging strip.
static void pg_bitmap(int x, int y, int pitch, const uint *rom, int side,
                      int color, int flip, unsigned transparent) {
    for (int j = 0; j < side; j++) {
        int ry = flip & 2 ? side - j - 1 : j;
        for (int i = 0; i < side; i++) {
            int rx = flip & 1 ? side - i - 1 : i;
            int at = ry * side + rx;
            unsigned index = (rom[at >> 2] >> ((3 - (at & 3)) * 8)) & 255;
            unsigned pixel = index ? pg_color(pal_rgb332[color * 4 + index]) : transparent;
            int dest = (y + j * 2) * pitch + x + i * 2;
            pg_pixels[dest] = pg_pixels[dest + 1] = pixel;
            pg_pixels[dest + pitch] = pg_pixels[dest + pitch + 1] = pixel;
        }
    }
}

static void pg_glyph(int x, int y, int pitch, int tile, int color, unsigned transparent) {
    pg_bitmap(x, y, pitch, tile_idx + tile * 16, 8, color, 0, transparent);
}

static int pg_asset(unsigned *address, unsigned bytes) {
    *address = pg_next_asset;
    pg_next_asset += bytes;
    return pg_upload(*address, pg_pixels, bytes);
}

static int pg_load_sprite(int tile, int color, int flip, unsigned *address) {
    pg_bitmap(0, 0, 32, sprite_idx + tile * 64, 16, color, flip, PG_KEY);
    return pg_asset(address, 32 * 32 * 2);
}

static int pg_load_assets(void) {
    static const char labels[PG_LABEL_COUNT][12] = {
        "PACMAN.C", "TINY C", "SPACE START", "T TOGGLE AI", "AI ON", "AI OFF",
        "SCORE", "HIGH SCORE", "LIVES", "READY!", "GAME OVER", "FINAL SCORE"
    };
    static const unsigned char colors[PG_LABEL_COUNT] = {
        COLOR_PACMAN, COLOR_PACMAN, COLOR_PACMAN, COLOR_DEFAULT, COLOR_PACMAN, COLOR_DEFAULT,
        COLOR_DEFAULT, COLOR_DEFAULT, COLOR_DEFAULT, COLOR_PACMAN, COLOR_BLINKY, COLOR_DEFAULT
    };
    int result;
    pg_next_asset = PG_ASSETS;
    for (int tile = 44; tile <= 48; tile++) {
        result = pg_load_sprite(tile, COLOR_PACMAN, 0, &pg_sprite_base[tile][COLOR_PACMAN]);
        if (result) return result;
        // Horizontal and vertical movement each need only its own mirrored poses.
        if (tile == 44 || tile == 46 || tile == 48) {
            result = pg_load_sprite(tile, COLOR_PACMAN, 1, &pg_pac_flip[tile - 44][1]);
            if (result) return result;
        }
        if (tile == 45 || tile == 47 || tile == 48) {
            result = pg_load_sprite(tile, COLOR_PACMAN, 2, &pg_pac_flip[tile - 44][2]);
            if (result) return result;
        }
    }
    for (int tile = 52; tile <= 63; tile++) {
        result = pg_load_sprite(tile, COLOR_PACMAN, 0, &pg_sprite_base[tile][COLOR_PACMAN]);
        if (result) return result;
    }
    for (int tile = 32; tile <= 39; tile++) {
        for (int color = COLOR_BLINKY; color <= COLOR_CLYDE; color += 2) {
            result = pg_load_sprite(tile, color, 0, &pg_sprite_base[tile][color]);
            if (result) return result;
        }
        if (!(tile & 1)) {
            result = pg_load_sprite(tile, COLOR_EYES, 0, &pg_sprite_base[tile][COLOR_EYES]);
            if (result) return result;
        }
    }
    for (int tile = 28; tile <= 29; tile++) {
        for (int color = COLOR_FRIGHT; color <= COLOR_FRIGHT_BLINK; color++) {
            result = pg_load_sprite(tile, color, 0, &pg_sprite_base[tile][color]);
            if (result) return result;
        }
    }
    for (int tile = 40; tile <= 43; tile++) {
        result = pg_load_sprite(tile, COLOR_GHOST_SCORE, 0, &pg_sprite_base[tile][COLOR_GHOST_SCORE]);
        if (result) return result;
    }
    for (int i = 1; i <= FRUIT_KEY; i++) {
        int tile = fruit_sprite_tile[i], color = fruit_color[i];
        result = pg_load_sprite(tile, color, 0, &pg_sprite_base[tile][color]);
        if (result) return result;
    }
    // Text labels are cached as strips. Scores share the same digit atlas.
    for (int i = 0; i < PG_LABEL_COUNT; i++) {
        unsigned n = 0;
        for (int j = 0; j < 256 * 16; j++) pg_pixels[j] = PG_KEY;
        while (labels[i][n]) {
            pg_glyph(n * 16, 0, 256, conv_char(labels[i][n]), colors[i], PG_KEY);
            n++;
        }
        pg_label_width[i] = n * 16;
        result = pg_asset(&pg_label_base[i], 256 * 16 * 2);
        if (result) return result;
    }
    for (int j = 0; j < 256 * 16; j++) pg_pixels[j] = PG_KEY;
    for (int i = 0; i < 10; i++) pg_glyph(i * 16, 0, 256, '0' + i, COLOR_DEFAULT, PG_KEY);
    result = pg_asset(&pg_digits, 256 * 16 * 2);
    if (result) return result;
    pg_glyph(0, 0, 32, TILE_LIFE + 1, COLOR_PACMAN, PG_KEY);
    pg_glyph(16, 0, 32, TILE_LIFE, COLOR_PACMAN, PG_KEY);
    pg_glyph(0, 16, 32, TILE_LIFE + 3, COLOR_PACMAN, PG_KEY);
    pg_glyph(16, 16, 32, TILE_LIFE + 2, COLOR_PACMAN, PG_KEY);
    result = pg_asset(&pg_life, 32 * 32 * 2);
    if (result) return result;
    pg_glyph(0, 0, 16, TILE_PILL, COLOR_DOT, PG_KEY);
    return pg_asset(&pg_pill, 16 * 16 * 2);
}

#define PG_POINT(x, y) NARM_GPU_POINT((x) * 16, (y) * 16)

// Clipped to the screen and clip_right; only called for visible sprites.
static void pg_sprite_record(const PgDraw *d, int clip_right) {
    int x0 = clamp_i(d->x, 0, clip_right), y0 = clamp_i(d->y, 0, NARM_GPU_HEIGHT);
    int x1 = clamp_i(d->x + d->w, 0, clip_right), y1 = clamp_i(d->y + d->h, 0, NARM_GPU_HEIGHT);
    pg_record[0] = NARM_GPU_KIND_SPRITE | NARM_GPU_RECORD_TEXTURE | NARM_GPU_RECORD_KEY | 0xffffff;
    pg_record[1] = NARM_GPU_TEXTURE(d->base, __builtin_ctz(d->texture_w), __builtin_ctz(d->texture_h));
    pg_record[2] = PG_KEY | ((unsigned)d->texture_w << 15); // Pitch / 4 = width / 2.
    pg_record[3] = PG_POINT(d->source_x + x0 - d->x, y0 - d->y) | NARM_GPU_COLOR_WRITE | NARM_GPU_COLOR_KEY;
    pg_record[4] = PG_POINT(x0, y0);
    pg_record[5] = PG_POINT(x1, y1);
}

static int pg_original_tile(int x, int y) {
    if (y < MAZE_TOP_Y || y > MAZE_BOTTOM_Y) return TILE_SPACE;
    if (y == 15 && (x == 13 || x == 14)) return TILE_DOOR;
    return namco_tile_from_map[playfield_src[(y - MAZE_TOP_Y) * DISPLAY_TILES_X + x] & 127];
}

// A solid wall/black backing image serves both scroll positions and contains
// no consumables. Pellet records are immutable and enabled through tile lists.
static int pg_load_map(void) {
    for (int y = 0; y < DISPLAY_TILES_Y; y++) {
        for (unsigned i = 0; i < 16 * NARM_GPU_WIDTH; i++) pg_pixels[i] = 0;
        for (int x = 0; x < DISPLAY_TILES_X; x++) {
            int tile = pg_original_tile(x, y);
            if (tile != TILE_SPACE && tile != TILE_DOT && tile != TILE_PILL) {
                pg_glyph(x * 16, 0, NARM_GPU_WIDTH, tile,
                         tile == TILE_DOOR ? COLOR_GHOST_SCORE : COLOR_DOT, 0);
            }
        }
        int result = pg_upload(PG_MAP + y * 16 * NARM_GPU_COLOR_PITCH,
                               pg_pixels, 16 * NARM_GPU_COLOR_PITCH);
        if (result) return result;
    }
    return 0;
}

static unsigned pg_pellet_base(int view, int idx) {
    return PG_PELLETS + ((view - VIEW_MIN_Y) * AI_NODE_COUNT + idx) * PG_RECORD_BYTES;
}

static int pg_load_pellet_records(void) {
    for (int view = VIEW_MIN_Y; view <= VIEW_MAX_Y; view++) {
        for (int y = view; y < view + VISIBLE_TILES_Y; y++) {
            for (int x = 0; x < DISPLAY_TILES_X; x++) {
                int tile = pg_original_tile(x, y);
                int sx = x * 16, sy = (y - view) * 16, words;
                if (tile == TILE_PILL) {
                    PgDraw pill = {pg_pill, sx, sy, 16, 16, 0, 16, 16};
                    pg_sprite_record(&pill, UI_X * 2);
                    words = PG_SPRITE_WORDS;
                } else if (tile == TILE_DOT) {
                    pg_record[0] = NARM_GPU_KIND_RECTANGLE | pg_rgb888(pg_color(pal_rgb332[COLOR_DOT * 4 + 1]));
                    pg_record[1] = PG_POINT(sx + 6, sy + 6) | NARM_GPU_COLOR_WRITE;
                    pg_record[2] = PG_POINT(sx + 10, sy + 10);
                    words = PG_DOT_WORDS;
                } else {
                    continue;
                }
                int result = pg_upload(pg_pellet_base(view, tile_index(x, y)), pg_record, words * 4);
                if (result) return result;
            }
        }
    }
    return 0;
}

static void pg_invalidate(void) {
    pg_ready = 0;
    pg_pending = -1;
    pg_buffers[0].layout = pg_buffers[1].layout = 0;
    for (int i = 0; i < PG_DRAW_COUNT; i++) pg_record_cache[i].base = 0;
    full_redraw_needed = 1;
}

static int pg_result(int result) {
    if (!result) return 1;
    // A focus change can interrupt a batch. A device error exits to the shell.
    pg_invalidate();
    if (result == -4) pg_focused = 0;
    else narm_exit(result);
    return 0;
}

static int pg_open(void) {
    if (!pg_result(pg_load_assets()) || !pg_result(pg_load_map()) ||
        !pg_result(pg_load_pellet_records())) return 0;
    if (!pg_result(narm_gpu_fence(++pg_token))) return 0;
    pg_ready = 1;
    return 1;
}

static int pg_service(unsigned now) {
    int event;
    while ((event = narm_poll_system_event()) > 0) {
        if (event == NARM_EVENT_FOCUS_LOST) {
            pg_focused = 0;
            pg_invalidate();
        } else if (event == NARM_EVENT_FOCUS_GAINED && !pg_focused) {
            pg_invalidate();
            pg_focused = 1;
        } else if (event == NARM_EVENT_CLOSE_REQUESTED) {
            narm_exit(0);
        }
    }
    if (!pg_focused) {
        if (narm_has_focus() <= 0) return 0;
        pg_focused = 1;
    }
    if (pg_pending >= 0 && (int)(now - pg_poll_at) >= 0) {
        pg_poll_at = now + 2;
        int ready = narm_gpu_frame_ready();
        if (ready < 0) return pg_result(ready);
        if (ready > 0) {
            // The board uses blocking vblank presentation after render completion.
            if (!pg_result(narm_gpu_present(pg_pending, ++pg_token))) return 0;
            pg_pending = -1;
        }
    }
    return 1;
}

static void pg_put(int slot, unsigned base, int x, int y, int w, int h,
                   int source_x, int tw, int th) {
    PgDraw d = {base, x, y, w, h, source_x, tw, th};
    pg_scene[slot] = d;
}

static void pg_sprite(int slot, int x, int y, int tile, int color, int flip) {
    unsigned base = flip ? pg_pac_flip[tile - 44][flip] : pg_sprite_base[tile][color];
    pg_put(slot, base, x * 2, y * 2, 32, 32, 0, 32, 32);
}

static void draw_game_sprite(int x, int y, int tile, int color, int flipx, int flipy) {
    pg_sprite(pg_sprite_slot, x + ORIGIN_X, y + render_origin_y,
              tile, color, flipx | (flipy << 1));
}

static void pg_label(int slot, int x, int y, int label) {
    pg_put(slot, pg_label_base[label], x * 2, y * 2,
           pg_label_width[label], 16, 0, 256, 16);
}

static void pg_number(int slot, int x, int y, int value) {
    int started = 0;
    for (int div = 100000; div; div /= 10) {
        int digit = value / div;
        if (digit || started || div == 1) {
            pg_put(slot++, pg_digits, x * 2, y * 2, 16, 16, (digit % 10) * 16, 256, 16);
            x += 8;
            started = 1;
        }
        value -= digit * div;
    }
}

static int pg_same(const PgDraw *a, const PgDraw *b) {
    return a->base == b->base &&
           (!a->base || (a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h &&
                         a->source_x == b->source_x && a->texture_w == b->texture_w &&
                         a->texture_h == b->texture_h));
}

static void pg_mark(unsigned char *dirty, const PgDraw *d, int clip_right) {
    if (!d->base) return;
    int x0 = clamp_i(d->x, 0, clip_right);
    int y0 = clamp_i(d->y, 0, NARM_GPU_HEIGHT);
    int x1 = clamp_i(d->x + d->w, 0, clip_right);
    int y1 = clamp_i(d->y + d->h, 0, NARM_GPU_HEIGHT);
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0 / 32; y <= (y1 - 1) / 32; y++) {
        for (int x = x0 / 32; x <= (x1 - 1) / 32; x++) dirty[y * PG_COLS + x] = 1;
    }
}

static int pg_restore(int target, int view, unsigned char *dirty) {
    for (int ty = 0; ty < NARM_GPU_HEIGHT / 32; ty++) {
        for (int tx = 0; tx < PG_COLS; tx++) {
            if (dirty[ty * PG_COLS + tx] != 1) continue;
            int right = tx + 1;
            while (right < PG_COLS && dirty[ty * PG_COLS + right] == 1) right++;
            int bottom = ty + 1;
            while (bottom < NARM_GPU_HEIGHT / 32) {
                int x = tx;
                while (x < right && dirty[bottom * PG_COLS + x] == 1) x++;
                if (x != right) break;
                bottom++;
            }
            for (int y = ty; y < bottom; y++) {
                for (int x = tx; x < right; x++) dirty[y * PG_COLS + x] = 2;
            }
            unsigned copy[14] = {
                NARM_GPU_COPY_HEAP, 0, target,
                tx * 32, ty * 32 + view * 16, tx * 32, ty * 32,
                (right - tx) * 32, (bottom - ty) * 32,
                PG_MAP, NARM_GPU_WIDTH, PG_MAP_HEIGHT, NARM_GPU_COLOR_PITCH, 0
            };
            int result = narm_gpu_submit(NARM_GPU_COPY_RECT, copy, 14);
            if (result) return result;
        }
    }
    return 0;
}

static int pg_submit_frame(int target, int layout, int view) {
    PgBuffer *buffer = &pg_buffers[target];
    unsigned char dirty[PG_TILES];
    unsigned char used[PG_DRAW_COUNT];
    int maze = layout == 1;
    int rebuild = !maze || buffer->layout != layout || buffer->view != view;
    for (unsigned i = 0; i < PG_TILES; i++) dirty[i] = rebuild;
    for (int i = 0; i < PG_DRAW_COUNT; i++) {
        used[i] = 0;
        if (!rebuild && !pg_same(&buffer->scene[i], &pg_scene[i])) {
            int clip = i < PG_LABELS ? UI_X * 2 : NARM_GPU_WIDTH;
            pg_mark(dirty, &buffer->scene[i], clip);
            pg_mark(dirty, &pg_scene[i], clip);
        }
    }
    if (maze) {
        for (int y = 0; y < VISIBLE_TILES_Y; y++) {
            for (int x = 0; x < DISPLAY_TILES_X; x++) {
                int idx = tile_index(x, y + view);
                int tile = video_ram[idx];
                // The length of the visible pellet's record, or 0.
                unsigned char visible = tile == TILE_DOT ? PG_DOT_WORDS :
                                        tile == TILE_PILL && color_ram[idx] != 0 ? PG_SPRITE_WORDS : 0;
                if (!rebuild && buffer->pellets[idx] != visible) dirty[(y / 2) * PG_COLS + x / 2] = 1;
                buffer->pellets[idx] = visible;
            }
        }
        int result = pg_restore(target, view, dirty);
        if (result) return result;
    }

    unsigned end = 8 + PG_TILES * 2;
    for (int i = 0; i < PG_TILES; i++) {
        unsigned first = end;
        if (dirty[i]) {
            int tx = i % PG_COLS, ty = i / PG_COLS;
            int x = tx * 32, y = ty * 32;
            if (maze && x < UI_X * 2) {
                int idx = tile_index(tx * 2, view + ty * 2);
                for (int row = 0; row < 2; row++, idx += DISPLAY_TILES_X) {
                    for (int i = idx; i < idx + 2; i++)
                        if (buffer->pellets[i])
                            pg_pass[end++] = NARM_GPU_REFERENCE(pg_pellet_base(view, i), buffer->pellets[i]);
                }
            }
            for (int slot = 0; slot < PG_DRAW_COUNT; slot++) {
                const PgDraw *d = &pg_scene[slot];
                if (maze && slot < PG_LABELS && x >= UI_X * 2) continue;
                int limit = maze && slot < PG_LABELS && x + 32 > UI_X * 2 ? UI_X * 2 : x + 32;
                if (d->base && d->x < limit && d->x + d->w > x &&
                    d->y < y + 32 && d->y + d->h > y) {
                    used[slot] = 1;
                    pg_pass[end++] = NARM_GPU_REFERENCE(PG_RECORDS + slot * PG_RECORD_BYTES, PG_SPRITE_WORDS);
                }
            }
        }
        pg_pass[8 + 2 * i] = end == first ? 0 : PG_PASS + 4 * first;
        pg_pass[9 + 2 * i] = end - first;
    }
    for (int slot = 0; slot < PG_DRAW_COUNT; slot++) {
        int clip = maze && slot < PG_LABELS ? UI_X * 2 : NARM_GPU_WIDTH;
        if (used[slot] && (pg_record_clip[slot] != clip ||
                          !pg_same(&pg_record_cache[slot], &pg_scene[slot]))) {
            pg_sprite_record(&pg_scene[slot], clip);
            int result = pg_upload(PG_RECORDS + slot * PG_RECORD_BYTES, pg_record, PG_RECORD_BYTES);
            if (result) return result;
            pg_record_cache[slot] = pg_scene[slot];
            pg_record_clip[slot] = clip;
        }
    }
    if (end > 8 + PG_TILES * 2 || !maze) {
        pg_pass[0] = 0x3153504e;
        pg_pass[1] = target;
        pg_pass[2] = NARM_GPU_DEPTH_CLEAR | NARM_GPU_DEPTH_DISCARD | (maze ? 0 : NARM_GPU_COLOR_CLEAR);
        pg_pass[3] = 0;
        pg_pass[4] = 0;
        pg_pass[5] = PG_PASS + 32;
        pg_pass[6] = PG_TILES;
        pg_pass[7] = 0;
        int result = pg_upload(PG_PASS, pg_pass, end * 4);
        if (result) return result;
        unsigned address = PG_PASS;
        result = narm_gpu_submit(NARM_GPU_SUBMIT_PASS, &address, 1);
        if (result) return result;
    }
    for (int i = 0; i < PG_DRAW_COUNT; i++) buffer->scene[i] = pg_scene[i];
    buffer->layout = layout;
    buffer->view = view;
    pg_pending = target;
    return 0;
}
