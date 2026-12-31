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
    int16_t kind, form, frames, step, width, height, left, top;
    struct { uint16_t color, cover; } entry[16];
} SpriteFile;
enum { WHOLE, LIGHT, COVERED };                 // form. Covered: one color, and how much of it there is at each point
// A covered sprite has two pictures. One is its color times its cover, as for light: that is added. The other is what the
// cover leaves of what is behind: that darkens it first. Together they are color * cover + behind * (1 - cover).
enum { COLOR, REST };
enum { FILES = 96, SIZES = 3, KINDS = 2 * SIZES, LARGEST = 128 * 128, LARGEST_SIDE = 128, FRAME_TEXELS = 32768 };       // sizes: 1, 2 and 4 times
enum { UPRIGHT, FACING, PARALLEL, ORIENTED, PARALLEL_ORIENTED };       // kind

Sprite sprites_shown[MAX_SPRITES_SHOWN];
Streak streaks[MAX_STREAKS];
int sprite_count, streak_count;
static struct { char name[32]; const SpriteFile *file; int owner; } files[FILES];     // owner: its first number in the surface cache
static int file_count, owners;
static float eye[3], ahead[3], right[3], up[3];
static int made;                                // texels in this frame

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

static inline uint16_t texel(uint32_t red, uint32_t green, uint32_t blue) {
    uint32_t color = red << 11 | green << 5 | blue;
    return (uint16_t)(color == KEY_COLOR ? KEY_COLOR ^ 0x20 : color);
}

HL_HOT static void fill(const SpriteFile *f, int frame, int picture, int width, uint16_t *to) {
    const uint8_t *from = (const uint8_t *)(f + 1) + frame * (f->width * f->height >> 1);
    uint16_t colors[16];
    for (int i = 0; i < 16; ++i) {
        uint32_t c = f->entry[i].color, cover = f->entry[i].cover, rest = 255 - cover;
        if (picture == REST) colors[i] = texel((rest * 31 + 127) / 255, (rest * 63 + 127) / 255, (rest * 31 + 127) / 255);
        else if (f->form == WHOLE) colors[i] = texel(c >> 11, c >> 5 & 63, c & 31);
        else colors[i] = texel(((c >> 11) * cover + 127) / 255, ((c >> 5 & 63) * cover + 127) / 255, ((c & 31) * cover + 127) / 255);
        if (cover < (f->form == WHOLE ? 128 : 4)) colors[i] = KEY_COLOR;
    }
    for (int y = 0; y < f->height; ++y, from += f->width >> 1)
        for (int x = 0; x < width; ++x) *to++ = x < f->width ? colors[from[x >> 1] >> (x & 1) * 4 & 15] : KEY_COLOR;
}

// The same, larger and smooth.
HL_HOT static void fill_large(const SpriteFile *f, int frame, int picture, int shift, int width, uint16_t *to) {
    const uint8_t *from = (const uint8_t *)(f + 1) + frame * (f->width * f->height >> 1);
    uint32_t rb[16], gc[16];                        // red and blue, green and cover, each color times its cover: up to 248, 252 and 255
    uint32_t row_rb[LARGEST_SIDE], row_gc[LARGEST_SIDE];
    uint8_t row_any[LARGEST_SIDE];
    int half = 1 << shift >> 1, one = 2 << shift, w = f->width, h = f->height;
    uint32_t all = 2 * (uint32_t)shift + 2, middle = 1u << all >> 1, least = f->form == WHOLE ? 128 : 4;
    for (int i = 0; i < 16; ++i) {
        uint32_t c = f->entry[i].color, cover = f->entry[i].cover;
        rb[i] = ((c >> 11) * 8 * cover / 255) << 16 | (c & 31) * 8 * cover / 255;
        gc[i] = ((c >> 5 & 63) * 4 * cover / 255) << 16 | cover;
    }
    for (int y = 0; y < h << shift; ++y, to += width) {
        // Between four texels, in units of half an output pixel.
        int v = 2 * y + 1 - 2 * half, y0 = v >> (shift + 1), wy = v & (one - 1), y1 = y0 + 1 < h ? y0 + 1 : h - 1;
        if (y0 < 0) y0 = 0;
        const uint8_t *a = from + y0 * (w >> 1), *b = from + y1 * (w >> 1);
        for (int x = 0; x < w; ++x) {               // the two rows mixed, once for all pixels that need them
            int up = a[x >> 1] >> (x & 1) * 4 & 15, down = b[x >> 1] >> (x & 1) * 4 & 15;
            row_any[x] = (uint8_t)(up | down);
            row_rb[x] = rb[up] * (uint32_t)(one - wy) + rb[down] * (uint32_t)wy;
            row_gc[x] = gc[up] * (uint32_t)(one - wy) + gc[down] * (uint32_t)wy;
        }
        for (int x = w << shift; x < width; ++x) to[x] = KEY_COLOR;
        for (int x = 0; x < w << shift; ++x) {
            int u = 2 * x + 1 - 2 * half, x0 = u >> (shift + 1), wx = u & (one - 1), x1 = x0 + 1 < w ? x0 + 1 : w - 1;
            if (x0 < 0) x0 = 0;
            to[x] = KEY_COLOR;
            if (!(row_any[x0] | row_any[x1])) continue;
            uint32_t g = row_gc[x0] * (uint32_t)(one - wx) + row_gc[x1] * (uint32_t)wx, much = g & 0xffff, cover = (much + middle) >> all;
            if (cover < least) continue;
            if (picture == REST) { to[x] = texel(((255 - cover) * 31 + 127) / 255, ((255 - cover) * 63 + 127) / 255, ((255 - cover) * 31 + 127) / 255); continue; }
            uint32_t r = row_rb[x0] * (uint32_t)(one - wx) + row_rb[x1] * (uint32_t)wx;
            if (f->form == WHOLE) {                 // its own color up to the edge
                uint32_t red = (r >> 16) * 32 / much, green = (g >> 16) * 64 / much, blue = (r & 0xffff) * 32 / much;
                to[x] = texel(red > 31 ? 31 : red, green > 63 ? 63 : green, blue > 31 ? 31 : blue);
            } else to[x] = texel(((r >> 16) + 8 * middle) >> (all + 3), ((g >> 16) + 4 * middle) >> (all + 2), ((r & 0xffff) + 8 * middle) >> (all + 3));
        }
    }
}

static inline uint32_t dimmed(uint32_t rgb, int amount) {      // amount: 0 to 255
    uint32_t by = (uint32_t)(amount + (amount >> 7));
    return ((rgb & 0xff00ff) * by >> 8 & 0xff00ff) | ((rgb & 0xff00) * by >> 8 & 0xff00);
}

// amount: at its left and right edge, or start and end. rest: the second picture of a covered sprite, or NULL.
static void quad(const float at[4][3], const float st[4][2], const GpuTexture *tex, const GpuTexture *rest, uint32_t rgb, int mix, const uint8_t amount[2], int over) {
    ViewVert view[4];
    ScreenVert screen[MAX_POLY];
    int all = ~0, any = 0, count = 4, even = amount[0] == amount[1];
    uint32_t colors[MAX_POLY];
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
    // How much there is at each corner, by how far along it is.
    int much[MAX_POLY];
    float from = st ? st[0][1] : 0, length = st ? st[1][1] - from : 0;
    for (int i = 0; i < count; ++i) {
        float way = even || length == 0 ? 0 : (screen[i].t - from) / length;
        much[i] = amount[0] + (int)((float)(amount[1] - amount[0]) * (way < 0 ? 0 : way > 1 ? 1 : way));
    }
    if (rest && mix == MIX_OVER) {
        if (even && amount[0] == 255) { rec_blend(BLEND_DARKEN); rec_polygon(screen, count, rest, 0xffffff, 0); }
        else {                                      // rest * amount + white * (1 - amount)
            for (int i = 0; i < count; ++i) colors[i] = gray_of(much[i]) | (uint32_t)(255 - much[i]) << 24;
            rec_blend(BLEND_DARKEN | 0xffffff);
            rec_polygon(screen, count, rest, 0, colors);
        }
        mix = MIX_ADD;
    }
    if (mix == MIX_ADD) {
        rec_blend(BLEND_ADD);
        for (int i = 0; i < count; ++i) colors[i] = dimmed(rgb, much[i]);
        if (colors[0] || !even) rec_polygon(screen, count, tex, colors[0], even ? 0 : colors);
    } else {
        rec_blend(mix == MIX_OVER ? blend_over(amount[0]) : 0);
        rec_polygon(screen, count, tex, rgb, 0);
    }
    rec_blend(0);
}

// The frame's texture. pixels: how many one of its texels covers. 0: nothing to draw, or no room for it now.
static int texture(int sprite, int frame, int picture, float pixels, GpuTexture *tex) {
    const SpriteFile *f = files[sprite].file;
    uint16_t *texels;
    int wide = 2, high = 1;
    frame = (frame < 0 ? 0 : frame) % f->frames / f->step;
    while (wide < f->width) wide <<= 1;
    while (high < f->height) high <<= 1;
    int owner = files[sprite].owner + frame * KINDS + picture * SIZES, shift = pixels > 5 ? 2 : pixels > 1.7f ? 1 : 0, have = 0;
    while (shift && (wide * f->height) << (2 * shift) > LARGEST) --shift;
    if (made > FRAME_TEXELS && !surf_holds(owner + shift)) shift = 0;       // enough work for one frame: it is made in a later one
    for (; !have && shift >= 0; --shift) {          // a smaller one if there is no room
        have = surf_sprite(owner + shift, wide << shift, f->height << shift, tex, &texels);
        if (!have) continue;
        if (have == 2) made += (wide * f->height) << (2 * shift);
        if (have == 2 && shift) fill_large(f, frame, picture, shift, wide << shift, texels);
        else if (have == 2) fill(f, frame, picture, wide, texels);
        tex->s_scale = tex->t_scale = (float)(1 << shift);
        tex->s_max = (uint16_t)(f->width << shift);
        tex->height = (uint16_t)(high << shift);
    }
    return have;
}
// What covers and what adds follows from the picture as well: one made of light always adds.
static int textures(int sprite, int frame, int *mix, float pixels, GpuTexture *tex, GpuTexture *rest, const GpuTexture **with) {
    int form = files[sprite].file->form;
    if (form == LIGHT) *mix = MIX_ADD;
    if (form == COVERED && *mix == MIX_SOLID) *mix = MIX_OVER;
    *with = form == COVERED && *mix == MIX_OVER ? rest : 0;
    return texture(sprite, frame, COLOR, pixels, tex) && (!*with || texture(sprite, frame, REST, pixels, rest));
}

void sprite_draw(const Sprite *s) {
    const SpriteFile *f = files[s->sprite].file;
    float r[3], u[3], at[4][3], roll = s->angles[2] * 0.0174532925f, c = cosf(roll), n = sinf(roll), away[3], far = 0, middle = 0;
    GpuTexture tex, rest;
    const GpuTexture *with;
    int mix = s->mix;
    if (!s->amount) return;
    for (int k = 0; k < 3; ++k) { away[k] = s->origin[k] - eye[k]; far += away[k] * away[k]; middle += away[k] * ahead[k]; }
    far = sqrtf(far);
    float reach = (float)(f->width > f->height ? f->width : f->height) * s->scale;
    if (middle + reach < NEAR_W) return;
    if (!textures(s->sprite, s->frame, &mix, 320 * s->scale / (middle > NEAR_W ? middle : NEAR_W), &tex, &rest, &with)) return;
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
    quad(at, st, &tex, with, s->rgb, mix, (const uint8_t[2]){s->amount, s->amount}, s->over);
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
    GpuTexture tex, rest;
    const GpuTexture *with;
    int mix = s->mix;
    if (s->sprite < 0) { quad(at, 0, 0, 0, s->rgb, mix, s->amount, 0); return; }
    const SpriteFile *f = files[s->sprite].file;
    if (!textures(s->sprite, s->frame, &mix, 320 * s->width / ((depth > NEAR_W ? depth : NEAR_W) * (float)f->width), &tex, &rest, &with)) return;
    float w = (float)f->width, h = (float)f->height;
    if (!(f->height & (f->height - 1))) tex.repeat = rest.repeat = 2;
    const float st[4][2] = {{0.02f, s->ta * h}, {0.02f, s->tb * h}, {w - 0.02f, s->tb * h}, {w - 0.02f, s->ta * h}};
    quad(at, st, &tex, with, s->rgb, mix, s->amount, 0);
}

void sprites_begin(const float from[3], const float angles[3]) {
    memcpy(eye, from, sizeof eye);
    world_axes(angles, ahead, right, up);
    made = 0;
}

void streaks_draw(void) { for (int i = 0; i < streak_count; ++i) draw_streak(&streaks[i]); }
