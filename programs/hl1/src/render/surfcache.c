// Graphics memory is used as a ring: new surfaces overwrite the oldest ones.
// Nothing used in the current frame is overwritten, and new texels wait in
// main memory until surf_flush: the GPU is still drawing the frame before, and may read what they replace.
#include "surfcache.h"
#include "decals.h"
#include "../core/arena.h"
#include "../core/brushes.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>

enum { SLOTS = 4096, LARGEST = 128 * 1024, STAGING = 256 * 1024, FAST_STAGING = 48 * 1024, NONE = 0xffff, MAX_SAMPLES = 256 };
enum { CLEAR_INDEX = 255 };         // palette entry that is transparent in masked textures

// spots: a number for the moving lights in it, on rows low to high; touched rows have new decals. Rows are of light samples.
typedef struct { int32_t owner; uint32_t base, bytes : 24, unlit : 8, frame, relit; uint16_t width, height, spots; uint8_t mip, light, low, high, touched_low, touched_high; } Slot;

SurfStats surf_stats;
static const HlMap *map;
static Slot slots[SLOTS];
static uint32_t oldest, newest;     // slots oldest..newest-1 are in use, in ring order
static uint32_t rover, frame, budget;
static uint32_t in_use_until;       // below this address, new room may hold surfaces that the frame before shows
static uint16_t *slot_of;           // by owner: faces, then textures, then small textures
static int unlit;
static uint32_t owners;
HL_FAST uint16_t surf_staging[FAST_STAGING / 2];
static uint16_t staging[STAGING / 2];           // for what does not fit in the fast one
static struct { uint32_t base, bytes; const uint16_t *from; int in_use; } sends[512];     // in_use: the frame before may show it
static uint32_t send_count, staged, staged_fast;
static uint8_t bright[256];
HL_FAST uint16_t surf_bright5[32], surf_bright6[64];    // a color field of a light sample, as light_sample gives it, for one style at 64
static uint8_t style_level[256], style_now[256];        // 64 is normal
static SurfSpot spots[MAX_SPOTS];
static int spot_count;
static float moved[3];
// The moving lights on the face at hand: the middle in texels from its first sample, texels per unit, reach in units.
static struct { float s, t, s_size, t_size, reach, rgb[3]; } near[MAX_SPOTS];
static int near_count;
static uint32_t relit_bytes, waited;

static void forget_slots(void) {
    memset(slot_of, 0xff, owners * 2);
    oldest = newest = 0;
    rover = VRAM_SURFACES;
    send_count = staged = staged_fast = 0;
}

int surf_init(const HlMap *m) {
    uint32_t faces = m->count[SEC_FACES];
    map = m;
    owners = faces + 2 * m->count[SEC_TEXTURES] + SPRITE_OWNERS;
    slot_of = arena_alloc(owners * 2);
    if (!slot_of || !decals_init(m)) return 0;
    // The maps' light was made for a monitor correction this screen does not have.
    for (int i = 0; i < 256; ++i) {
        float root = sqrtf((float)i / 255.0f);
        bright[i] = (uint8_t)(255.0f * root * sqrtf(sqrtf(root)) + 0.5f);       // to the power 0.625
    }
    for (int i = 0; i < 32; ++i) { int v = bright[i * 255 / 31]; surf_bright5[i] = (uint16_t)(v + (v >> 7)); }
    for (int i = 0; i < 64; ++i) { int v = bright[i * 255 / 63]; surf_bright6[i] = (uint16_t)(v + (v >> 7)); }
    memset(style_level, 64, sizeof style_level);
    memset(style_now, 64, sizeof style_now);
    spot_count = near_count = 0;
    surf_moved(NULL);
    surf_unlit(0);
    frame = 1;
    forget_slots();
    return 1;
}

void surf_forget_all(void) { if (map) forget_slots(); }

void surf_begin_frame(uint32_t upload_budget) {
    ++frame;
    budget = upload_budget;
    waited = surf_stats.waiting;
    relit_bytes = 0;
    send_count = staged = staged_fast = in_use_until = 0;
    memset(&surf_stats, 0, sizeof surf_stats);
}

static void drop_oldest(void) {
    Slot *s = &slots[oldest++ % SLOTS];
    if (s->owner >= 0) slot_of[s->owner] = NONE;
    if (s->frame + 1 >= frame && s->base + s->bytes > in_use_until) in_use_until = s->base + s->bytes;
}

// Room in main memory for texels on their way to graphics memory.
static uint16_t *stage(uint32_t base, uint32_t bytes, int in_use) {
    uint16_t *to;
    if (staged_fast + bytes <= FAST_STAGING) {
        to = &surf_staging[staged_fast / 2];
        staged_fast += bytes;
    } else to = &staging[staged / 2];
    sends[send_count].base = base;
    sends[send_count].from = to;
    sends[send_count].in_use = in_use;
    sends[send_count++].bytes = bytes;
    staged += bytes;
    surf_stats.uploaded += bytes;
    return to;
}
static int can_stage(uint32_t bytes) { return staged + bytes <= STAGING && send_count < sizeof sends / sizeof *sends; }

// Room for a texture and its texels, or NULL.
static Slot *reserve(int owner, uint32_t bytes, uint32_t limit, uint16_t **texels) {
    if (bytes > LARGEST || !can_stage(bytes)) return NULL;
    // One surface may exceed the budget if it is the frame's first, or a large one would never load.
    uint32_t others = staged - relit_bytes;
    if (!limit || (others && others + bytes > limit)) return NULL;
    uint32_t start = rover;
    if (start + bytes > VRAM_SURFACES_END) {
        while (oldest != newest && slots[oldest % SLOTS].base >= rover) {
            if (slots[oldest % SLOTS].frame == frame) return NULL;
            drop_oldest();
        }
        start = rover = VRAM_SURFACES;
    }
    while (oldest != newest && (newest - oldest == SLOTS || (slots[oldest % SLOTS].base >= start &&
                                                              slots[oldest % SLOTS].base < start + bytes))) {
        if (slots[oldest % SLOTS].frame == frame) return NULL;
        drop_oldest();
    }
    if (slot_of[owner] != NONE) slots[slot_of[owner]].owner = -1;       // replaced by another mip
    slot_of[owner] = (uint16_t)(newest % SLOTS);
    Slot *s = &slots[newest++ % SLOTS];
    s->owner = owner;
    s->base = start;
    s->bytes = bytes & 0xffffff;
    s->unlit = 0;
    s->spots = 0;
    s->touched_low = 255;
    s->touched_high = 0;
    s->relit = 0;
    rover = start + bytes;
    *texels = stage(start, bytes, start < in_use_until);
    ++surf_stats.made;
    return s;
}

int surf_flush(void) {
    // An upload that waits for the GPU holds up all behind it, so those come last.
    for (uint32_t i = 0; i < send_count; ++i)
        if (!sends[i].in_use && plat_upload_during_pass(sends[i].base, sends[i].from, sends[i].bytes)) return -1;
    for (uint32_t i = 0; i < send_count; ++i)
        if (sends[i].in_use && plat_upload(sends[i].base, sends[i].from, sends[i].bytes)) return -1;
    send_count = staged = staged_fast = 0;
    return 0;
}

static uint8_t level_of(float level) {
    float v = level * 64;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
}
void surf_set_light(const float now[64], const float most[64]) {
    for (int i = 0; i < 64; ++i) {
        style_now[i] = level_of(now[i]);
        style_level[i] = level_of(most[i]);
    }
}

void surf_set_spots(const SurfSpot *from, int count) {
    spot_count = count < MAX_SPOTS ? count : MAX_SPOTS;
    memcpy(spots, from, (size_t)spot_count * sizeof *from);
}
void surf_unlit(int on) { unlit = on; }
void surf_moved(const float origin[3]) { for (int i = 0; i < 3; ++i) moved[i] = origin ? origin[i] : 0; }

uint32_t surf_spots_at(const float p[3]) {
    float sum[3] = {0, 0, 0};
    uint32_t rgb = 0;
    for (int i = 0; i < spot_count; ++i) {
        const SurfSpot *l = &spots[i];
        float d[3] = {p[0] - l->origin[0], p[1] - l->origin[1], p[2] - l->origin[2]}, square = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (square >= l->radius * l->radius) continue;
        float much = (l->radius - sqrtf(square)) * (1.0f / 255);
        for (int c = 0; c < 3; ++c) sum[c] += much * (float)l->rgb[c];
    }
    for (int c = 0; c < 3; ++c) rgb |= (uint32_t)bright[sum[c] > 255 ? 255 : (int)sum[c]] << (c * 8);
    return rgb;
}

// Fills `near` for a face. Returns a number that changes when they move, 0 for none; low, high: the rows of samples they reach.
static uint16_t find_near(const HlFace *f, int *low, int *high) {
    const HlPlane *plane = &map->planes[f->plane];
    const HlTexInfo *info = &map->texinfo[f->texinfo];
    uint32_t key = 0;
    near_count = 0;
    *low = f->light_h;
    *high = 0;
    for (int i = 0; i < spot_count; ++i) {
        const SurfSpot *l = &spots[i];
        float p[3], far = -plane->dist, st[2], size[2];
        for (int k = 0; k < 3; ++k) { p[k] = l->origin[k] - moved[k]; far += p[k] * plane->normal[k]; }
        float front = f->side ? -far : far, reach = l->radius - fabsf(far);
        if (front < -4 || reach < 8) continue;
        for (int k = 0; k < 2; ++k) {
            const float *v = info->vecs[k];
            st[k] = v[3] - (float)(f->light_min[k] * 16);
            for (int a = 0; a < 3; ++a) st[k] += v[a] * (p[a] - plane->normal[a] * far);
            size[k] = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        }
        float wide = reach * size[0], tall = reach * size[1];
        if (st[0] + wide <= 0 || st[1] + tall <= 0 || st[0] - wide >= (float)((f->light_w - 1) * 16) || st[1] - tall >= (float)((f->light_h - 1) * 16)) continue;
        int top = (int)floorf((st[1] - tall) * (1.0f / 16)), bottom = (int)ceilf((st[1] + tall) * (1.0f / 16)) + 1;
        if (top < *low) *low = top < 0 ? 0 : top;
        if (bottom > *high) *high = bottom > f->light_h ? f->light_h : bottom;
        near[near_count].s = st[0]; near[near_count].t = st[1];
        near[near_count].s_size = 1 / (size[0] > 0.01f ? size[0] : 0.01f);
        near[near_count].t_size = 1 / (size[1] > 0.01f ? size[1] : 0.01f);
        near[near_count].reach = reach;
        for (int c = 0; c < 3; ++c) near[near_count].rgb[c] = (float)l->rgb[c] * (1.0f / 255);
        ++near_count;
        key = key * 31 + (uint32_t)(int)(st[0] * 0.5f) * 7919 + (uint32_t)(int)(st[1] * 0.5f) * 104729 + (uint32_t)(int)(reach * 0.5f) * 31 + l->rgb[0] + l->rgb[2];
    }
    if (!near_count) return 0;
    key ^= key >> 16;
    return (uint16_t)(key & 0xffff ? key : 1);
}

void surf_touch(int face, int low, int high) {
    if (!slot_of || slot_of[face] == NONE) return;
    Slot *s = &slots[slot_of[face]];
    int rows = map->faces[face].light_h;
    if (low < 0) low = 0;
    if (high > rows) high = rows;
    if (low < s->touched_low) s->touched_low = (uint8_t)low;
    if (high > s->touched_high) s->touched_high = (uint8_t)high;
}

// A number that changes when the brightness of the face's light does.
static inline uint8_t light_of(const HlFace *f) {
    int sum = 0;
    for (int i = 0; i < 4 && f->styles[i] != 255; ++i) sum = sum * 31 + style_level[f->styles[i]];
    return (uint8_t)(sum ^ sum >> 8);
}

static inline uint16_t power_of_two(int n) {
    int p = 1;
    while (p < n) p <<= 1;
    return (uint16_t)p;
}

// The stored texels of one mip; *mip becomes one that exists.
static const uint8_t *texture_mip(const HlTexture *t, int *mip) {
    int last = t->first_mip + t->mips - 1;
    if (*mip < t->first_mip) *mip = t->first_mip;
    if (*mip > last) *mip = last;
    const uint8_t *p = map->texture_data + t->data_ofs;
    for (int i = t->first_mip; i < *mip; ++i) p += (t->width >> i) * (t->height >> i);
    return p;
}

// One light sample, all styles added, brightened, 0..256.
static inline void light_sample(const HlFace *f, int column, int row, const uint8_t *levels, int with_near, uint16_t out[3]) {
    int w = f->light_w, h = f->light_h, sum[3] = {0, 0, 0};
    const uint16_t *p = map->light + f->light_ofs + row * w + column;
    if (f->styles[1] == 255 && !with_near && f->styles[0] != 255 && levels[f->styles[0]] == 64) {       // most of them
        uint32_t color = *p;
        out[0] = surf_bright5[color >> 11]; out[1] = surf_bright6[color >> 5 & 63]; out[2] = surf_bright5[color & 31];
        return;
    }
    for (int style = 0; style < 4 && f->styles[style] != 255; ++style, p += w * h) {
        int level = levels[f->styles[style]];
        if (level == 64) { sum[0] += (*p >> 11) * 255 / 31; sum[1] += (*p >> 5 & 63) * 255 / 63; sum[2] += (*p & 31) * 255 / 31; }
        else if (level) {
            sum[0] += (*p >> 11) * 255 * level / (31 * 64);
            sum[1] += (*p >> 5 & 63) * 255 * level / (63 * 64);
            sum[2] += (*p & 31) * 255 * level / (31 * 64);
        }
    }
    if (with_near) for (int i = 0; i < near_count; ++i) {
        float s = ((float)(column * 16) - near[i].s) * near[i].s_size, t = ((float)(row * 16) - near[i].t) * near[i].t_size;
        float much = near[i].reach - sqrtf(s * s + t * t);
        if (much > 0) for (int c = 0; c < 3; ++c) sum[c] += (int)(much * near[i].rgb[c]);
    }
    for (int c = 0; c < 3; ++c) {
        int v = bright[sum[c] > 255 ? 255 : sum[c]];
        out[c] = (uint16_t)(v + (v >> 7));
    }
}
static void light_row(const HlFace *f, int row, uint16_t out[][3]) {
    if (unlit) { for (int i = 0; i < f->light_w; ++i) out[i][0] = out[i][1] = out[i][2] = 256; return; }
    if (row >= f->light_h) row = f->light_h - 1;
    for (int i = 0; i < f->light_w; ++i) light_sample(f, i, row, style_level, near_count, out[i]);
}

HL_HOT static uint32_t light_at(const HlFace *f, float s, float t, const uint8_t *levels) {
    if (f->light_ofs == NO_LIGHT) return 0xffffff;
    float x = s * (1.0f / 16) - (float)f->light_min[0], y = t * (1.0f / 16) - (float)f->light_min[1];
    int limit_x = f->light_w - 1, limit_y = f->light_h - 1;
    x = x < 0 ? 0 : x > (float)limit_x ? (float)limit_x : x;
    y = y < 0 ? 0 : y > (float)limit_y ? (float)limit_y : y;
    int ix = (int)x, iy = (int)y, jx = ix < limit_x ? ix + 1 : ix, jy = iy < limit_y ? iy + 1 : iy;
    float fx = x - (float)ix, fy = y - (float)iy;
    uint16_t l[4][3];
    uint32_t rgb = 0;
    light_sample(f, ix, iy, levels, 0, l[0]); light_sample(f, jx, iy, levels, 0, l[1]);
    light_sample(f, ix, jy, levels, 0, l[2]); light_sample(f, jx, jy, levels, 0, l[3]);
    for (int c = 0; c < 3; ++c) {
        float a = (float)l[0][c] + (float)(l[1][c] - l[0][c]) * fx, b = (float)l[2][c] + (float)(l[3][c] - l[2][c]) * fx;
        int v = (int)(a + (b - a) * fy);
        rgb |= (uint32_t)(v > 255 ? 255 : v) << (c * 8);
    }
    return rgb;
}

uint32_t surf_light_at(int face, float s, float t) { return light_at(&map->faces[face], s, t, style_now); }

HL_HOT uint32_t surf_light_near(int face, float s, float t) {
    const HlFace *f = &map->faces[face];
    if (f->light_ofs == NO_LIGHT) return 0xffffff;
    int column = (int)(s * (1.0f / 16) + 0.5f) - f->light_min[0], row = (int)(t * (1.0f / 16) + 0.5f) - f->light_min[1];
    uint16_t light[3];
    column = column < 0 ? 0 : column >= f->light_w ? f->light_w - 1 : column;
    row = row < 0 ? 0 : row >= f->light_h ? f->light_h - 1 : row;
    light_sample(f, column, row, style_now, 0, light);
    for (int c = 0; c < 3; ++c) if (light[c] > 255) light[c] = 255;
    return light[0] | (uint32_t)light[1] << 8 | (uint32_t)light[2] << 16;
}

HL_HOT int surf_tint(int face, const ScreenVert *v, int count, uint32_t *colors) {
    const HlFace *f = &map->faces[face];
    int differs = 0;
    for (int i = 0; i < 4 && f->styles[i] != 255; ++i) differs |= style_now[f->styles[i]] != style_level[f->styles[i]];
    if (!differs || unlit || f->light_ofs == NO_LIGHT) return 0;
    for (int i = 0; i < count; ++i) {
        uint32_t is = light_at(f, v[i].s, v[i].t, style_now), made = light_at(f, v[i].s, v[i].t, style_level);
        colors[i] = 0;
        for (int k = 0; k < 24; k += 8) {
            uint32_t a = is >> k & 255, b = made >> k & 255;
            colors[i] |= (a >= b ? 255 : a * 255 / b) << k;
        }
    }
    return 1;
}

// Texels of a row, palette colors times light, which changes by the same amount at each.
typedef struct { uint32_t red, green, blue; int32_t reds, greens, blues; } Light;
HL_HOT static uint16_t *lit_texels(uint16_t *out, const uint8_t *row, int count, const uint16_t *palette, Light *light) {
    uint32_t red = light->red, green = light->green, blue = light->blue;
    const int32_t reds = light->reds, greens = light->greens, blues = light->blues;
    for (const uint8_t *end = row + count; row < end;) {
        uint32_t color = palette[*row++];
        uint32_t r = (color >> 11) * (red >> 8) + 0x8000, g = (color >> 5 & 63) * (green >> 8) + 0x8000, b = (color & 31) * (blue >> 8) + 0x8000;
        red += (uint32_t)reds; green += (uint32_t)greens; blue += (uint32_t)blues;
        *out++ = (uint16_t)(r >> 16 << 11 | g >> 16 << 5 | b >> 16);
    }
    light->red = red; light->green = green; light->blue = blue;
    return out;
}

// Texture times light. Between light samples, 16 texels apart, the light is interpolated.
HL_HOT static void bake(const HlFace *f, const HlTexture *t, const uint8_t *texels, int mip, int width, int height,
                        uint16_t *out, int pitch, int first, int last, int decals) {
    static uint16_t above[MAX_SAMPLES][3], below[MAX_SAMPLES][3], mixed[1024];
    static int32_t rows[MAX_SAMPLES][3], down[MAX_SAMPLES][3];
    const uint16_t *palette = (const uint16_t *)(map->texture_data + t->palette_ofs);
    int tw = t->width >> mip, th = t->height >> mip, step = 16 >> mip, shift = 4 - mip, masked = f->flags & FACE_MASKED;
    int s0 = (f->light_min[0] * 16 >> mip) % tw, v = (f->light_min[1] * 16 >> mip) % th;
    if (s0 < 0) s0 += tw;
    if (v < 0) v += th;
    v = (v + first) % th;                               // first: at a light sample
    light_row(f, first >> shift, below);
    (void)height;
    for (int y = first; y < last; ++y) {
        int part = y & (step - 1), s = s0;
        if (!part) {
            memcpy(above, below, f->light_w * sizeof *above);
            light_row(f, (y >> shift) + 1, below);
        }
        const uint8_t *row = texels + v * tw;
        int marked = decals && decals_on_row(y);
        if (marked) {
            for (int x = 0, k = s0; x < width; ++x) { mixed[x] = palette[row[k]]; if (++k == tw) k = 0; }
            decals_mix(y, mixed, width);
        }
        // From row to row the light changes by the same amount too, at each sample: the numbers of the loop at the end, by adding.
        int32_t *now = &rows[0][0], *change = &down[0][0];
        const uint16_t *a = &above[0][0], *b = &below[0][0];
        if (y == first || !part) for (int i = 0; i < f->light_w * 3; ++i) {
            change[i] = (b[i] - a[i]) * (1 << (16 - shift));
            now[i] = (a[i] << 16) + change[i] * part;
        }
        if (!marked && !masked) {
            for (int x = 0, i = 0; x < width; x += step, ++i) {
                const int32_t *here = rows[i], *next = i + 1 < f->light_w ? here + 3 : here;
                Light light = {(uint32_t)here[0], (uint32_t)here[1], (uint32_t)here[2],
                               (next[0] - here[0]) >> shift, (next[1] - here[1]) >> shift, (next[2] - here[2]) >> shift};
                for (int left = step; left;) {          // up to where the texture starts again
                    int run = tw - s < left ? tw - s : left;
                    out = lit_texels(out, row + s, run, palette, &light);
                    left -= run;
                    if ((s += run) == tw) s = 0;
                }
            }
        } else for (int x = 0; x < width; x += step) {
            int i = x >> shift, j = i + 1 < f->light_w ? i + 1 : i, light[3], change[3];
            for (int c = 0; c < 3; ++c) {               // 16 fraction bits
                int left = (above[i][c] << 8) + (((below[i][c] - above[i][c]) * part << 8) >> shift);
                int right = (above[j][c] << 8) + (((below[j][c] - above[j][c]) * part << 8) >> shift);
                light[c] = left << 8;
                change[c] = ((right - left) << 8) >> shift;
            }
            for (int k = 0; k < step; ++k) {
                uint32_t index = row[s], color = marked ? mixed[x + k] : palette[index];
                uint32_t r = ((color >> 11) * (uint32_t)(light[0] >> 8) + 0x8000) >> 16;
                uint32_t g = ((color >> 5 & 63) * (uint32_t)(light[1] >> 8) + 0x8000) >> 16;
                uint32_t b = ((color & 31) * (uint32_t)(light[2] >> 8) + 0x8000) >> 16;
                uint32_t lit = r << 11 | g << 5 | b;
                if (lit == KEY_COLOR) lit = KEY_COLOR ^ 0x20;
                if (masked && index == CLEAR_INDEX) lit = KEY_COLOR;
                *out++ = (uint16_t)lit;
                light[0] += change[0]; light[1] += change[1]; light[2] += change[2];
                if (++s == tw) s = 0;
            }
        }
        for (int i = 0; i < f->light_w * 3; ++i) now[i] += change[i];
        for (int x = width; x < pitch; ++x) *out++ = 0;
        if (++v == th) v = 0;
    }
}

HL_HOT int surf_get(int face, int mip, GpuTexture *out) {
    const HlFace *f = &map->faces[face];
    const HlTexture *t = &map->textures[map->texinfo[f->texinfo].texture];
    if (f->light_ofs == NO_LIGHT || !t->mips) return 0;
    const uint8_t *texels = texture_mip(t, &mip);
    int samples_w = f->light_w > 1 ? f->light_w - 1 : 1, samples_h = f->light_h > 1 ? f->light_h - 1 : 1;
    int last = t->first_mip + t->mips - 1;
    while (mip < last && power_of_two(samples_w * 16 >> mip) * (samples_h * 16 >> mip) * 2 > LARGEST) texels = texture_mip(t, (++mip, &mip));
    int width = samples_w * 16 >> mip, height = samples_h * 16 >> mip;
    int pitch = power_of_two(width);                    // the GPU takes no pitch below the declared width
    Slot *s = slot_of[face] == NONE ? NULL : &slots[slot_of[face]];
    uint8_t light = unlit ? 0 : light_of(f);
    int low = 0, high = 0;
    uint16_t lights = spot_count && !unlit ? find_near(f, &low, &high) : 0;
    if (!lights) near_count = 0;
    if (!s || s->mip != mip || s->light != light || s->unlit != unlit) {
        uint16_t *to;
        Slot *made = width <= 1024 && height <= 1024 && (t->width >> mip) && (t->height >> mip)
                         ? reserve(face, (uint32_t)(pitch * height) * 2, budget, &to) : NULL;
        if (made) {
            made->mip = (uint8_t)mip;
            made->light = light;
            made->unlit = (uint8_t)unlit;
            made->width = (uint16_t)width;
            made->height = (uint16_t)height;
            made->spots = lights;
            made->low = (uint8_t)low;
            made->high = (uint8_t)high;
            uint32_t start = plat_micros();
            bake(f, t, texels, mip, width, height, to, pitch, 0, height, decals_begin(face, mip));
            surf_stats.bake_us += plat_micros() - start;
            s = made;
        } else {
            ++surf_stats.late;
            s = slot_of[face] == NONE ? NULL : &slots[slot_of[face]];   // reserve may have dropped it
            if (!s) return 0;
        }
    } else {
        ++surf_stats.reused;
        if (s->spots != lights || s->touched_low < s->touched_high) {
            // The rows that the lights leave, those they reach and those with new decals.
            int from = s->touched_low, to = s->touched_high, shift = 4 - mip;
            if (s->spots != lights) {
                if (s->spots && s->low < from) from = s->low;
                if (s->spots && s->high > to) to = s->high;
                if (lights && low < from) from = low;
                if (lights && high > to) to = high;
            }
            from = from ? (from - 1) << shift : 0;      // light between two rows of samples depends on both
            to = to << shift > height ? height : to << shift;
            uint32_t bytes = to > from ? (uint32_t)(pitch * (to - from)) * 2 : 0;
            // Surfaces that changed in the last frame leave the budget to those that had to wait.
            if (bytes && (!budget || (relit_bytes && relit_bytes + bytes > budget * 4 / 3) || !can_stage(bytes) || (waited && s->relit + 1 == frame))) ++surf_stats.waiting;
            else {
                if (bytes) {
                    uint32_t start = plat_micros();
                    uint16_t *out_at = stage(s->base + (uint32_t)(from * pitch) * 2, bytes, s->frame + 1 >= frame);
                    relit_bytes += bytes;
                    bake(f, t, texels, mip, width, height, out_at, pitch, from, to, decals_begin(face, mip));
                    surf_stats.bake_us += plat_micros() - start;
                    ++surf_stats.relit;
                }
                s->relit = frame;
                s->spots = lights;
                s->low = (uint8_t)low;
                s->high = (uint8_t)high;
                s->touched_low = 255;
                s->touched_high = 0;
            }
        }
    }
    s->frame = frame;
    float scale = 1.0f / (float)(1 << s->mip);
    *out = (GpuTexture){.base = s->base, .width = power_of_two(s->width), .height = power_of_two(s->height),
                        .pitch = (uint16_t)(power_of_two(s->width) * 2), .keyed = (f->flags & FACE_MASKED) != 0,
                        .s_scale = scale, .t_scale = scale, .s0 = (float)(f->light_min[0] * 16) * scale,
                        .t0 = (float)(f->light_min[1] * 16) * scale, .s_max = s->width, .t_max = s->height};
    return 1;
}

HL_HOT int surf_plain(int texture, int small, GpuTexture *out) {
    const HlTexture *t = &map->textures[texture];
    int owner = (int)map->count[SEC_FACES] + texture + (small ? (int)map->count[SEC_TEXTURES] : 0);
    int limit = small ? 32 : 128, mip = 0, masked = t->flags & FACE_MASKED;
    if (!t->mips) return 0;
    while (mip < t->first_mip + t->mips - 1 && (t->width >> mip > limit || t->height >> mip > limit)) ++mip;
    const uint8_t *texels = texture_mip(t, &mip);
    int tw = t->width >> mip, th = t->height >> mip;
    if (!tw || !th) return 0;
    int width = power_of_two(tw), height = power_of_two(th);
    while (width > limit) width >>= 1;
    while (height > limit) height >>= 1;
    if (width < 2) width = 2;
    Slot *s = slot_of[owner] == NONE ? NULL : &slots[slot_of[owner]];
    if (!s) {
        uint16_t *to;
        if (!(s = reserve(owner, (uint32_t)(width * height) * 2, budget * 2, &to))) { ++surf_stats.late; return 0; }
        s->mip = (uint8_t)mip;
        s->width = (uint16_t)width;
        s->height = (uint16_t)height;
        const uint16_t *palette = (const uint16_t *)(map->texture_data + t->palette_ofs);
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            uint32_t index = texels[(y * th / height) * tw + x * tw / width], color = palette[index];
            if (color == KEY_COLOR) color ^= 0x20;
            *to++ = (uint16_t)(masked && index == CLEAR_INDEX ? KEY_COLOR : color);
        }
    } else ++surf_stats.reused;
    s->frame = frame;
    *out = (GpuTexture){.base = s->base, .width = s->width, .height = s->height, .pitch = (uint16_t)(s->width * 2),
                        .repeat = 3, .keyed = masked != 0, .s_scale = (float)s->width / (float)t->width,
                        .t_scale = (float)s->height / (float)t->height};
    return 1;
}

int surf_holds(int owner) { return slot_of[owner + (int)(map->count[SEC_FACES] + 2 * map->count[SEC_TEXTURES])] != NONE; }
int surf_sprite(int owner, int width, int height, GpuTexture *out, uint16_t **texels) {
    owner += (int)(map->count[SEC_FACES] + 2 * map->count[SEC_TEXTURES]);
    Slot *s = slot_of[owner] == NONE ? NULL : &slots[slot_of[owner]];
    int made = !s;
    if (made) {
        if (!(s = reserve(owner, (uint32_t)(width * height) * 2, budget * 2, texels))) return 0;
        s->mip = 0;
        s->width = (uint16_t)width;
        s->height = (uint16_t)height;
    }
    s->frame = frame;
    *out = (GpuTexture){.base = s->base, .width = s->width, .height = s->height, .pitch = (uint16_t)(s->width * 2), .keyed = 1, .s_scale = 1, .t_scale = 1, .s_max = s->width, .t_max = s->height};
    return 1 + made;
}
