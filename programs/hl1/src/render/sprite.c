#include "sprite.h"
#include "records.h"
#include "surfcache.h"
#include "../core/assets.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>
#include <strings.h>

// Written by tools/hlconv/spriteconv.py. Then come the frames, 4 bits a pixel.
typedef struct {
    char magic[4];
    int16_t kind, adds, frames, step, width, height, left, top;
    struct { uint16_t color, cover; } entry[16];
} SpriteFile;
enum { FILES = 96, LEVELS = 4, SIZES = 3, KINDS = LEVELS * SIZES, LARGEST = 128 * 128 };       // sizes: 1, 2 and 4 times
enum { UPRIGHT, FACING, PARALLEL, ORIENTED, PARALLEL_ORIENTED };       // kind

Sprite sprites_shown[MAX_SPRITES_SHOWN];
Streak streaks[MAX_STREAKS];
int sprite_count, streak_count;
static struct { char name[32]; const SpriteFile *file; int owner; } files[FILES];     // owner: its first number in the surface cache
static int file_count, owners;
static float eye[3], ahead[3], right[3], up[3];

void sprites_new_map(void) { file_count = owners = sprite_count = streak_count = 0; }

static int stored(const SpriteFile *f) { return (f->frames + f->step - 1) / f->step; }

int sprite_find(const char *name) {
    for (int i = 0; i < file_count; ++i) if (!strcasecmp(files[i].name, name)) return files[i].file ? i : -1;
    if (file_count == FILES || strlen(name) >= sizeof files[0].name) return -1;
    const SpriteFile *f = asset_find(name, NULL);
    if (f && (memcmp(f->magic, "HLSP", 4) || f->frames < 1 || f->step < 1 || f->width < 1 || f->width > 128 || f->height < 1 || f->height > 128 ||
              owners + stored(f) * KINDS > SPRITE_OWNERS)) f = NULL;
    strcpy(files[file_count].name, name);
    files[file_count].file = f;
    files[file_count].owner = owners;
    if (f) owners += stored(f) * KINDS;
    return f ? file_count++ : (++file_count, -1);
}
int sprite_frames(int i) { return i < 0 ? 1 : files[i].file->frames; }

// Light added to what is behind it soon hides that, so such pictures cover more than their brightness.
static uint32_t cover_of(const SpriteFile *f, int i, int level) {
    uint32_t c = f->entry[i].cover * (uint32_t)(level + 1) * (f->adds ? 3u : 2u) / (2 * LEVELS);
    return c > 255 ? 255 : c;
}

// A pattern of 4 x 4 thresholds, in which any share of drawn pixels is spread evenly.
static const uint8_t threshold[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

HL_HOT static void fill(const SpriteFile *f, int frame, int level, int width, uint16_t *to) {
    const uint8_t *from = (const uint8_t *)(f + 1) + frame * (f->width * f->height >> 1);
    int cover[16];
    for (int i = 0; i < 16; ++i) cover[i] = (int)(cover_of(f, i, level) + 8) >> 4;     // 0 to 16
    for (int y = 0; y < f->height; ++y, from += f->width >> 1) {
        const uint8_t *row = threshold[y & 3];
        for (int x = 0; x < width; ++x) {
            int k = x < f->width ? from[x >> 1] >> (x & 1) * 4 & 15 : 0, color = f->entry[k].color;
            *to++ = (uint16_t)(cover[k] <= row[x & 3] ? KEY_COLOR : color == KEY_COLOR ? KEY_COLOR ^ 0x20 : color);
        }
    }
}

// The same, larger and smooth: with the pattern of a near sprite as fine as that of a far one.
HL_HOT static void fill_large(const SpriteFile *f, int frame, int level, int shift, int width, uint16_t *to) {
    const uint8_t *from = (const uint8_t *)(f + 1) + frame * (f->width * f->height >> 1);
    uint32_t rb[16], gc[16];                        // red and blue, green and cover, each color times its cover
    int half = 1 << shift >> 1, one = 2 << shift, w = f->width, h = f->height;
    for (int i = 0; i < 16; ++i) {
        uint32_t c = f->entry[i].color, cover = cover_of(f, i, level);
        rb[i] = ((c >> 11) * cover >> 5) << 16 | (c & 31) * cover >> 5;
        gc[i] = ((c >> 5 & 63) * cover >> 6) << 16 | cover;
    }
    for (int y = 0; y < h << shift; ++y, to += width) {
        // Between four texels, in units of half an output pixel.
        int v = 2 * y + 1 - 2 * half, y0 = v >> (shift + 1), wy = v & (one - 1), y1 = y0 + 1 < h ? y0 + 1 : h - 1;
        if (y0 < 0) y0 = 0;
        const uint8_t *a = from + y0 * (w >> 1), *b = from + y1 * (w >> 1), *row = threshold[y & 3];
        for (int x = 0; x < width; ++x) {
            if (x >= w << shift) { to[x] = KEY_COLOR; continue; }
            int u = 2 * x + 1 - 2 * half, x0 = u >> (shift + 1), wx = u & (one - 1), x1 = x0 + 1 < w ? x0 + 1 : w - 1;
            if (x0 < 0) x0 = 0;
            int i00 = a[x0 >> 1] >> (x0 & 1) * 4 & 15, i01 = a[x1 >> 1] >> (x1 & 1) * 4 & 15,
                i10 = b[x0 >> 1] >> (x0 & 1) * 4 & 15, i11 = b[x1 >> 1] >> (x1 & 1) * 4 & 15;
            to[x] = KEY_COLOR;
            if (!(i00 | i01 | i10 | i11)) continue;
            uint32_t w11 = (uint32_t)(wx * wy), w10 = (uint32_t)((one - wx) * wy), w01 = (uint32_t)(wx * (one - wy)), w00 = (uint32_t)((one - wx) * (one - wy));
            uint32_t g = gc[i00] * w00 + gc[i01] * w01 + gc[i10] * w10 + gc[i11] * w11, cover = (g & 0xffff) >> (2 * shift + 2);
            if ((int)((cover + 8) >> 4) <= row[x & 3]) continue;
            uint32_t r = rb[i00] * w00 + rb[i01] * w01 + rb[i10] * w10 + rb[i11] * w11, much = g & 0xffff;
            uint32_t red = (r >> 16) * 32 / much, green = (g >> 16) * 64 / much, blue = (r & 0xffff) * 32 / much;
            uint32_t color = (red > 31 ? 31 : red) << 11 | (green > 63 ? 63 : green) << 5 | (blue > 31 ? 31 : blue);
            to[x] = (uint16_t)(color == KEY_COLOR ? KEY_COLOR ^ 0x20 : color);
        }
    }
}

static void quad(const float at[4][3], const float st[4][2], const GpuTexture *tex, uint32_t rgb, int over) {
    ViewVert view[4];
    ScreenVert screen[MAX_POLY];
    int all = ~0, any = 0, count = 4;
    for (int i = 0; i < 4; ++i) {
        int out = world_corner(at[i], &view[i], &screen[i]);
        all &= out;
        any |= out;
        view[i].s = screen[i].s = st ? st[i][0] : 0;
        view[i].t = screen[i].t = st ? st[i][1] : 0;
    }
    if (all) return;
    if (any && !(count = world_cut(view, 4, screen))) return;
    if (over) for (int i = 0; i < count; ++i) screen[i].z *= 0.06f;       // behind the weapon in the hand only
    rec_polygon(screen, count, tex, rgb, 0);
}

// The frame's texture. pixels: how many one of its texels covers. 0: nothing to draw, or no room for it now.
static int texture(int sprite, int frame, int amount, float pixels, GpuTexture *tex) {
    const SpriteFile *f = files[sprite].file;
    uint16_t *texels;
    int wide = 2, high = 1, level = (amount * LEVELS + 128) / 256 - 1;
    if (level < 0) { if (amount < 12) return 0; level = 0; }
    frame = (frame < 0 ? 0 : frame) % f->frames / f->step;
    while (wide < f->width) wide <<= 1;
    while (high < f->height) high <<= 1;
    int owner = files[sprite].owner + frame * KINDS + level, shift = pixels > 5 ? 2 : pixels > 1.7f ? 1 : 0, have = 0;
    while (shift && (wide * f->height) << (2 * shift) > LARGEST) --shift;
    for (; !have && shift >= 0; --shift) {          // a smaller one if there is no room
        have = surf_sprite(owner + shift * LEVELS, wide << shift, f->height << shift, tex, &texels);
        if (!have) continue;
        if (have == 2 && shift) fill_large(f, frame, level, shift, wide << shift, texels);
        else if (have == 2) fill(f, frame, level, wide, texels);
        tex->s_scale = tex->t_scale = (float)(1 << shift);
        tex->s_max = (uint16_t)(f->width << shift);
        tex->height = (uint16_t)(high << shift);
    }
    return have;
}

static void draw_sprite(const Sprite *s) {
    const SpriteFile *f = files[s->sprite].file;
    float r[3], u[3], at[4][3], roll = s->angles[2] * 0.0174532925f, c = cosf(roll), n = sinf(roll), away[3], far = 0, middle = 0;
    GpuTexture tex;
    for (int k = 0; k < 3; ++k) { away[k] = s->origin[k] - eye[k]; far += away[k] * away[k]; middle += away[k] * ahead[k]; }
    far = sqrtf(far);
    float reach = (float)(f->width > f->height ? f->width : f->height) * s->scale;
    if (middle + reach < NEAR_W) return;
    if (!texture(s->sprite, s->frame, s->amount, 320 * s->scale / (middle > NEAR_W ? middle : NEAR_W), &tex)) return;
    if (f->kind == ORIENTED) world_axes(s->angles, away, r, u);
    else if (f->kind == UPRIGHT || f->kind == FACING) {
        float size = sqrtf(right[0] * right[0] + right[1] * right[1]);
        r[0] = right[0] / size; r[1] = right[1] / size; r[2] = 0;
        u[0] = u[1] = 0; u[2] = 1;
    } else for (int k = 0; k < 3; ++k) { r[k] = right[k] * c + up[k] * n; u[k] = up[k] * c - right[k] * n; }
    // Nearer to the eye and smaller by as much, so that the wall it touches does not cut it.
    float nearer = f->kind == ORIENTED || far < 24 ? 0 : reach * 0.4f < far * 0.5f ? reach * 0.4f : far * 0.5f, size = s->scale * (far > 1 ? 1 - nearer / far : 1);
    float left = (float)f->left * size, top = (float)f->top * size, w = (float)f->width * size, h = (float)f->height * size;
    for (int k = 0; k < 3; ++k) {
        float o = s->origin[k] - (far > 1 ? (s->origin[k] - eye[k]) * nearer / far : 0);
        at[0][k] = o + r[k] * left + u[k] * top;
        at[1][k] = at[0][k] + r[k] * w;
        at[2][k] = at[1][k] - u[k] * h;
        at[3][k] = at[0][k] - u[k] * h;
    }
    const float st[4][2] = {{0, 0}, {f->width, 0}, {f->width, f->height}, {0, f->height}};
    quad(at, st, &tex, s->rgb, s->over);
}

static void draw_streak(const Streak *s) {
    float d[3], v[3], side[3], at[4][3], size, depth = 0;
    for (int k = 0; k < 3; ++k) { d[k] = s->b[k] - s->a[k]; v[k] = (s->a[k] + s->b[k]) * 0.5f - eye[k]; }
    for (int k = 0; k < 3; ++k) depth += v[k] * ahead[k];
    side[0] = d[1] * v[2] - d[2] * v[1]; side[1] = d[2] * v[0] - d[0] * v[2]; side[2] = d[0] * v[1] - d[1] * v[0];
    size = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    if (size < 0.001f) return;
    float width = s->width, least = depth * (1.3f / 320);       // never thinner than a pixel
    if (s->sprite < 0 && width > least * 2.5f) width = least * 2.5f;       // sparks stay thin at the eye
    width = (width < least ? least : width) * 0.5f / size;
    for (int k = 0; k < 3; ++k) {
        at[0][k] = s->a[k] + side[k] * width; at[1][k] = s->b[k] + side[k] * width;
        at[2][k] = s->b[k] - side[k] * width; at[3][k] = s->a[k] - side[k] * width;
    }
    GpuTexture tex;
    if (s->sprite < 0) { quad(at, 0, 0, s->rgb, s->over); return; }
    const SpriteFile *f = files[s->sprite].file;
    if (!texture(s->sprite, s->frame, s->amount, 320 * s->width / ((depth > NEAR_W ? depth : NEAR_W) * (float)f->width), &tex)) return;
    float w = (float)f->width, h = (float)f->height;
    if (!(f->height & (f->height - 1))) tex.repeat = 2;
    const float st[4][2] = {{0.02f, s->ta * h}, {0.02f, s->tb * h}, {w - 0.02f, s->tb * h}, {w - 0.02f, s->ta * h}};
    quad(at, st, &tex, s->rgb, s->over);
}

void sprites_draw(const float from[3], const float angles[3]) {
    if (!sprite_count && !streak_count) return;
    memcpy(eye, from, sizeof eye);
    world_axes(angles, ahead, right, up);
    rec_all_visible();
    for (int i = 0; i < streak_count; ++i) draw_streak(&streaks[i]);
    for (int i = 0; i < sprite_count; ++i) draw_sprite(&sprites_shown[i]);
}
