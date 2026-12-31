#include "sheet.h"
#include "records.h"
#include "../core/assets.h"
#include "../platform/plat.h"
#include <string.h>

enum { PICTURES = 160, SHELVES = 24, LETTERS = 512, MOST_LETTERS = 400, FIRST = 32, GLYPHS = 95, LARGE_HIGH = 512 };

typedef struct { char name[20]; int16_t x, y, width, height, left, top; } Picture;
typedef struct { int16_t x, y, width, height, left, top, advance, zero; } Glyph;
typedef struct { int16_t line, zero; Glyph glyph[GLYPHS]; } Font;

static const Picture *pictures;
static const Font *fonts;
static const uint8_t *picture_bits, *letter_bits;       // 4 bits a pixel
static int picture_count, picture_row, letter_row;      // bytes of a row
static struct { int16_t x, y; uint8_t placed, sent; } at[PICTURES];
static struct { int16_t x, y, high; } shelf[SHELVES];   // rows of pictures of about the same height
static struct { uint16_t key, sent; uint32_t address, color, behind; } letters[LETTERS];    // by font, letter and ink. key 0: free
enum { INK_LIGHT = INKS, INK_REST, ALL_INKS };           // how much a letter covers, and how much it leaves
static struct { uint32_t color, behind; } inks[ALL_INKS] = {[INK_LIGHT] = {0xffffff, 0}, [INK_REST] = {0, 0xffffff}};
static uint32_t base = VRAM_IMAGES, letter_end;
static int high = IMAGES_HIGH, shelves, full, letter_count, news;

static int ready(void) {
    if (fonts) return 1;
    const uint8_t *file = asset_find("hud.bin", NULL), *type = asset_find("fonts.bin", NULL);
    if (!file || memcmp(file, "HLHD", 4) || ((const uint32_t *)file)[1] > PICTURES) return 0;
    if (!type || memcmp(type, "HLFN", 4) || ((const uint32_t *)type)[1] != FONTS) return 0;
    picture_count = (int)((const uint32_t *)file)[1];
    picture_row = (int)((const uint32_t *)file)[2] / 2;
    pictures = (const Picture *)(file + 16);
    picture_bits = (const uint8_t *)(pictures + picture_count);
    letter_row = (int)((const uint32_t *)type)[2] / 2;
    fonts = (const Font *)(type + 16);
    letter_bits = (const uint8_t *)(fonts + FONTS);
    return 1;
}

void sheet_forget(void) {
    memset(at, 0, sizeof at);
    memset(letters, 0, sizeof letters);
    shelves = full = letter_count = 0;
    letter_end = VRAM_LETTERS;
}
void sheet_large(int large) {
    base = large ? VRAM_SURFACES : VRAM_IMAGES;
    high = large ? LARGE_HIGH : IMAGES_HIGH;
    sheet_forget();
}
void sheet_begin(void) {
    if (full || !letter_end) sheet_forget();
    rec_sheet(base);
}

static uint16_t pack(uint32_t c) { return (uint16_t)((c & 0xf8) << 8 | (c >> 5 & 0x7e0) | (c >> 19 & 31)); }

// The 16 shades between two colors. 0 is left out.
static void shades(uint16_t *to, uint32_t color, uint32_t behind) {
    to[0] = 0;
    for (uint32_t k = 1; k < 16; ++k) {
        uint32_t c = 0;
        for (int i = 0; i < 24; i += 8) c |= ((color >> i & 255) * k + (behind >> i & 255) * (15 - k)) / 15 << i;
        to[k] = pack(c) ? pack(c) : 1 << 5;                // black is not drawn, so the darkest green for it
    }
}

static void unpack_row(uint16_t *to, const uint8_t *from, int x, int width, const uint16_t *shade) {
    for (int i = 0; i < width; ++i, ++x) to[i] = shade[from[x >> 1] >> (x & 1) * 4 & 15];
}

// ---- Pictures.

static int find(const char *wanted) {              // the names are stored in small letters
    char name[sizeof pictures->name];
    unsigned n = 0;
    for (; wanted[n] && n < sizeof name - 1; ++n) name[n] = (char)(wanted[n] >= 'A' && wanted[n] <= 'Z' ? wanted[n] + 32 : wanted[n]);
    name[n] = 0;
    int low = 0, top = ready() ? picture_count - 1 : -1;
    while (low <= top) {
        int middle = (low + top) / 2, order = strcmp(name, pictures[middle].name);
        if (!order) return middle;
        if (order < 0) top = middle - 1; else low = middle + 1;
    }
    return -1;
}

static int place(int i) {
    int w = (pictures[i].width + 1) & ~1, h = pictures[i].height, s = 0;
    if (at[i].placed) return 1;
    while (s < shelves && !(h <= shelf[s].high && (h * 4 >= shelf[s].high * 3 || shelf[s].high == 24) && shelf[s].x + w <= IMAGES_WIDE)) ++s;
    if (s == shelves) {
        int y = s ? shelf[s - 1].y + shelf[s - 1].high : 0, tall = h <= 24 ? 24 : h;
        if (s == SHELVES || y + tall > high) { full = 1; return 0; }        // everything is placed anew in the next frame
        shelf[shelves++] = (typeof(*shelf)){0, (int16_t)y, (int16_t)tall};
    }
    at[i].x = shelf[s].x;
    at[i].y = shelf[s].y;
    at[i].placed = 1;
    at[i].sent = 0;
    shelf[s].x = (int16_t)(shelf[s].x + w);
    return 1;
}

// Where it is in the sheet: its number, or -1.
static int picture(const char *name) {
    int i = find(name);
    if (i < 0 || !place(i)) return -1;
    if (!at[i].sent) news = 1;
    return i;
}
static int part(const char *name, int x, int y, uint32_t rgb, int left, int top) {
    int i = picture(name);
    if (i < 0) return 0;
    const Picture *p = &pictures[i];
    left = left > p->left ? left - p->left : 0;         // the empty edges are not kept
    top = top > p->top ? top - p->top : 0;
    rec_image(x + p->left + left, y + p->top + top, p->width - left, p->height - top, at[i].x + left, at[i].y + top, rgb);
    return p->left + p->width;
}
int picture_solid(const char *name, int x, int y, uint32_t rgb) { return part(name, x, y, rgb, 0, 0); }
int picture_cut(const char *name, int x, int y, uint32_t rgb, int left, int top) {
    rec_blend(BLEND_ADD);
    int width = part(name, x, y, rgb, left, top);
    rec_blend(0);
    return width;
}
int picture_draw(const char *name, int x, int y, uint32_t rgb) { return picture_cut(name, x, y, rgb, 0, 0); }

int picture_turned(const char *name, int x, int y, uint32_t rgb) {
    int i = picture(name);
    if (i < 0) return 0;
    const Picture *p = &pictures[i];
    float left = (float)(x + p->top), top = (float)(y + p->left), right = left + p->height, bottom = top + p->width, s = p->width, t = p->height;
    GpuTexture sheet = {.base = base, .width = IMAGES_WIDE, .height = 512, .pitch = IMAGES_WIDE * 2, .s_scale = 1, .t_scale = 1,
                        .s0 = -(float)at[i].x, .t0 = -(float)at[i].y, .s_max = (float)at[i].x + s, .t_max = (float)at[i].y + t};
    ScreenVert corner[4] = {{left, top, 0, 1, 0, 0}, {right, top, 0, 1, 0, t}, {right, bottom, 0, 1, s, t}, {left, bottom, 0, 1, s, 0}};
    rec_all_visible();
    rec_blend(BLEND_ADD);
    rec_polygon(corner, 4, &sheet, rgb, NULL);
    rec_blend(0);
    return p->top + p->height;
}
void light_box(int x, int y, int width, int height, uint32_t rgb) {
    rec_blend(BLEND_ADD);
    rec_box(x, y, width, height, rgb);
    rec_blend(0);
}

static int send_pictures(void) {
    uint16_t row[IMAGES_WIDE], shade[16];
    shades(shade, 0xffffff, 0);
    for (int i = 0; i < picture_count; ++i) {
        const Picture *p = &pictures[i];
        if (!at[i].placed || at[i].sent) continue;
        row[p->width] = 0;
        for (int y = 0; y < p->height; ++y) {
            unpack_row(row, picture_bits + (p->y + y) * picture_row, p->x, p->width, shade);
            if (plat_upload(base + (uint32_t)((at[i].y + y) * IMAGES_WIDE + at[i].x) * 2, row, (uint32_t)((p->width + 1) & ~1) * 2)) return -1;
        }
        at[i].sent = 1;
    }
    return 0;
}

// ---- Letters. Each is a small texture of its own, so that it goes in one upload when its color changes.

void ink_set(int ink, uint32_t color, uint32_t behind) {
    if (inks[ink].color == color && inks[ink].behind == behind) return;
    inks[ink].color = color;
    inks[ink].behind = behind;
    news = 1;
}

static int letter(int font, int c, int ink) {
    unsigned key = (unsigned)((font * GLYPHS + c) * ALL_INKS + ink) + 1, i = key * 40503u >> 4 & (LETTERS - 1);
    while (letters[i].key && letters[i].key != key) i = (i + 1) & (LETTERS - 1);
    if (letters[i].key) return (int)i;
    const Glyph *g = &fonts[font].glyph[c];
    uint32_t bytes = (uint32_t)(rec_letter_side(g->width) * 2 * g->height);
    if (letter_count == MOST_LETTERS || letter_end + bytes > VRAM_LETTERS_END) { full = 1; return -1; }
    ++letter_count;
    letters[i].key = (uint16_t)key;
    letters[i].sent = 0;
    letters[i].address = letter_end;
    letter_end += bytes;
    news = 1;
    return (int)i;
}

static int send_letters(void) {
    uint16_t pixels[32 * 32], shade[16];
    for (int i = 0; i < LETTERS; ++i) {
        if (!letters[i].key) continue;
        int ink = (letters[i].key - 1) % ALL_INKS, which = (letters[i].key - 1) / ALL_INKS;
        if (letters[i].sent && letters[i].color == inks[ink].color && letters[i].behind == inks[ink].behind) continue;
        const Glyph *g = &fonts[which / GLYPHS].glyph[which % GLYPHS];
        int side = rec_letter_side(g->width);
        shades(shade, inks[ink].color, inks[ink].behind);
        memset(pixels, 0, sizeof pixels);
        for (int y = 0; y < g->height; ++y) unpack_row(pixels + y * side, letter_bits + (g->y + y) * letter_row, g->x, g->width, shade);
        if (plat_upload(letters[i].address, pixels, (uint32_t)(side * 2 * g->height))) return -1;
        letters[i].color = inks[ink].color;
        letters[i].behind = inks[ink].behind;
        letters[i].sent = 1;
    }
    return 0;
}

static int glyph_of(char c) { return c >= FIRST && c < FIRST + GLYPHS ? c - FIRST : '?' - FIRST; }

static int line(int font, int ink, int x, int y, const char *text, uint32_t rgb) {
    if (!ready()) return x;
    for (; *text && *text != '\n'; ++text) {
        int c = glyph_of(*text), i;
        const Glyph *g = &fonts[font].glyph[c];
        if (*text != ' ' && (i = letter(font, c, ink)) >= 0) rec_letter(x + g->left, y + g->top, g->width, g->height, letters[i].address, rgb);
        x += g->advance;
    }
    return x;
}
int type_draw(int font, int ink, int x, int y, const char *text) { return line(font, ink, x, y, text, 0xffffff); }
int type_light(int font, int x, int y, const char *text, uint32_t rgb) {
    rec_blend(BLEND_ADD);
    x = line(font, INK_LIGHT, x, y, text, rgb);
    rec_blend(0);
    return x;
}
int type_over(int font, int x, int y, const char *text, uint32_t rgb) {
    rec_blend(BLEND_DARKEN);
    line(font, INK_REST, x, y, text, 0xffffff);
    return type_light(font, x, y, text, rgb);
}
int type_width(int font, const char *text) {
    int width = 0;
    if (ready()) for (; *text && *text != '\n'; ++text) width += fonts[font].glyph[glyph_of(*text)].advance;
    return width;
}
int type_height(int font) { return ready() ? fonts[font].line : 16; }

int sheet_flush(void) {
    if (!news) return 0;
    if (send_pictures() || send_letters()) return -1;
    news = 0;
    return 0;
}

// ---- All of the screen.

static void layer(uint32_t how, uint32_t rgb) {
    static const ScreenVert corner[4] = {{0, 0, 0, 1, 0, 0}, {SCREEN_W, 0, 0, 1, 0, 0}, {SCREEN_W, SCREEN_H, 0, 1, 0, 0}, {0, SCREEN_H, 0, 1, 0, 0}};
    rec_all_visible();
    rec_blend(how);
    rec_polygon(corner, 4, NULL, rgb, NULL);
    rec_blend(0);
}
void shade_screen(uint32_t rgb, int amount) {
    if (amount > 0) layer(BLEND_DARKEN, 0xffffff - dimmed(0xffffff - (rgb & 0xffffff), amount));
}
void cover_screen(uint32_t rgb, int amount) {
    if (amount >= 255) layer(0, rgb);
    else if (!rgb) shade_screen(0, amount);             // the same in 256 steps, not 16
    else if (amount > 7) layer(blend_over(amount), rgb);
}

// ---- The picture shown while a map loads.

int loading_picture(void) {
    enum { WIDE = 320, HIGH = 200, SIDE = 512 };
    const uint16_t *file = asset_find("loading.bin", NULL);         // 256 colors, then a byte a pixel
    if (!file) return 0;
    const uint8_t *from = (const uint8_t *)(file + 256);
    uint16_t row[WIDE];
    for (int y = 0; y < HIGH; ++y) {
        for (int x = 0; x < WIDE; ++x) row[x] = file[*from++];
        if (plat_upload(VRAM_SURFACES + (uint32_t)(y * SIDE * 2), row, sizeof row)) return 0;
    }
    static const GpuTexture picture = {.base = VRAM_SURFACES, .width = SIDE, .height = 256, .pitch = SIDE * 2, .s_scale = 1, .t_scale = 1, .s_max = WIDE, .t_max = HIGH};
    static const ScreenVert corner[4] = {{0, 0, 0.5f, 1, 0, 0}, {SCREEN_W, 0, 0.5f, 1, WIDE, 0}, {SCREEN_W, SCREEN_H, 0.5f, 1, WIDE, HIGH}, {0, SCREEN_H, 0.5f, 1, 0, HIGH}};
    rec_all_visible();
    return rec_polygon(corner, 4, &picture, 0xffffff, NULL);
}
