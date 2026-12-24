#include "sheet.h"
#include "records.h"
#include "../core/assets.h"
#include "../platform/plat.h"
#include <string.h>

enum { PICTURES = 160, SHELVES = 24, LETTERS = 512, MOST_LETTERS = 400, FIRST = 32, GLYPHS = 95, LARGE_HIGH = 512 };

typedef struct { char name[20]; int16_t x, y, width, height, left, top, color, zero; } Picture;
typedef struct { int16_t x, y, width, height, left, top, advance, zero; } Glyph;
typedef struct { int16_t line, zero; Glyph glyph[GLYPHS]; } Font;

static const Picture *pictures;
static const Font *fonts;
static const uint8_t *picture_bits, *letter_bits;       // 4 bits a pixel
static int picture_count, picture_row, letter_row;      // bytes of a row
static struct { int16_t x, y; uint8_t placed, sent, red; } at[PICTURES];
static struct { int16_t x, y, high; } shelf[SHELVES];   // rows of pictures of about the same height
static struct { uint16_t key, sent; uint32_t address, color, behind; } letters[LETTERS];    // by font, letter and ink. key 0: free
static struct { uint32_t color, behind; } inks[INKS];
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
        to[k] = pack(c);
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

static int picture(const char *name, int x, int y, float part, int red) {
    int i = find(name);
    if (i < 0 || !place(i)) return 0;
    const Picture *p = &pictures[i];
    int skip = (int)((1 - part) * (float)p->height);
    if (at[i].red != red) { at[i].red = (uint8_t)red; at[i].sent = 0; }
    if (!at[i].sent) news = 1;
    rec_image(x + p->left, y + p->top + skip, p->width, p->height - skip, at[i].x, at[i].y + skip);
    return p->left + p->width;
}
int picture_draw(const char *name, int x, int y) { return picture(name, x, y, 1, 0); }
int picture_part(const char *name, int x, int y, float part) { return picture(name, x, y, part, 0); }
int picture_red(const char *name, int x, int y) { return picture(name, x, y, 1, 1); }

static int send_pictures(void) {
    static const uint32_t color[] = {RGB(255, 160, 0), RGB(255, 24, 0), RGB(255, 255, 255), RGB(255, 178, 67), RGB(44, 44, 44)};
    uint16_t row[IMAGES_WIDE], shade[16];
    for (int i = 0; i < picture_count; ++i) {
        const Picture *p = &pictures[i];
        if (!at[i].placed || at[i].sent) continue;
        shades(shade, color[at[i].red ? 1 : (unsigned)p->color < sizeof color / sizeof *color ? p->color : 0], 0);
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
    unsigned key = (unsigned)((font * GLYPHS + c) * INKS + ink) + 1, i = key * 40503u >> 4 & (LETTERS - 1);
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
        int ink = (letters[i].key - 1) % INKS, which = (letters[i].key - 1) / INKS;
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

int type_draw(int font, int ink, int x, int y, const char *text) {
    if (!ready()) return x;
    for (; *text && *text != '\n'; ++text) {
        int c = glyph_of(*text), i;
        const Glyph *g = &fonts[font].glyph[c];
        if (*text != ' ' && (i = letter(font, c, ink)) >= 0) rec_letter(x + g->left, y + g->top, g->width, g->height, letters[i].address);
        x += g->advance;
    }
    return x;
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
