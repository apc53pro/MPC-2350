// The plane arithmetic follows sdk/narm_gpu_draw.tch, and test_records.c
// compares the records with that SDK's word for word. One difference: a flat
// polygon's texture and depth gradients are worked out once, not per triangle.
#include "records.h"
#include "text.h"
#include "../platform/plat.h"
#include <string.h>

// A frame's area: the tile table, the pass, the tile lists, then the records exactly as rec_pool holds them.
// The GPU reads one area while the next frame goes to the other.
enum { TILES = 300, COLUMNS = 20, TABLE_AT = 0, PASS_AT = 2400, LISTS_AT = 4096, RECORDS_AT = LISTS_AT + MAX_REFS * 4 };
enum { TEXT_WORDS = MAX_SPRITES * SPRITE_WORDS };
_Static_assert(RECORDS_AT + POOL_WORDS * 4 <= FRAME_BYTES, "a frame fits its area");
_Static_assert(VRAM_FRAMES + 2 * FRAME_BYTES <= 0x7f3000, "frames end below the text area");
_Static_assert(POOL_WORDS <= 1 << 17, "a record's place fits a reference");

typedef struct { uint32_t value, dx, dy; } Plane;       // scaled words: m * 16 * 2^k with m in 31:4, k in 3:0
typedef struct { int x, y; } Point;                     // sixteenths of a pixel

FrameStats frame_stats;
HL_FAST uint32_t rec_pool[POOL_WORDS];
HL_FAST uint32_t rec_refs[MAX_REFS];                    // tile << 22 | words << 17 | first word in rec_pool
HL_FAST uint32_t rec_lists[MAX_REFS];
HL_FAST uint32_t rec_table[TILES * 2], rec_next[TILES];
HL_FAST uint16_t rec_tile_count[TILES];
HL_FAST uint64_t rec_covered[TILES];                    // by tile: 8x8 cells of 4x4 pixels that are filled
HL_FAST uint64_t rec_covering[TILES];                   // the same for the polygon rec_visible looked at
HL_FAST uint16_t rec_hidden[TILES];                     // == look: that polygon is hidden in this tile
static uint16_t look;
static int look_tx0, look_ty0, look_tx1, look_ty1;
static uint32_t pool_used, ref_count, clear_color;
static int frame;

int rec_in_fast_memory(void) { return (uintptr_t)rec_pool >> 24 == 0x20; }

void rec_begin(uint32_t color) {
    pool_used = ref_count = 0;
    clear_color = color;
    memset(rec_tile_count, 0, sizeof rec_tile_count);
    memset(rec_covered, 0, sizeof rec_covered);
    memset(rec_hidden, 0, sizeof rec_hidden);
    look = 1;
    memset(&frame_stats, 0, sizeof frame_stats);
}

const uint32_t *rec_records(uint32_t *words) { *words = pool_used; return rec_pool; }
int rec_tile_refs(int tile, uint32_t *out, int max) {
    int n = 0;
    for (uint32_t i = 0; i < ref_count && n < max; ++i) if (rec_refs[i] >> 22 == (uint32_t)tile) out[n++] = rec_refs[i] & 0x1ffff;
    return n;
}

static inline int round_even(float value) {
    int whole = (int)value;
    float rest = value - (float)whole;
    if (rest > 0.5f || (rest == 0.5f && whole & 1)) ++whole;
    if (rest < -0.5f || (rest == -0.5f && whole & 1)) --whole;
    return whole;
}

// Corner values and gradients are in units of 2^16 of a plane's own: one D24 depth code, 2^-21 of q, 2^-11 of a texel
// times q. NO_WORD: too large for the GPU.
enum { NO_WORD = 15 };
static inline uint32_t scaled(float value) {
    value *= 4096.0f;
    uint32_t bits;
    memcpy(&bits, &value, 4);
    int shift = (int)(bits >> 23 & 255) - (127 + 26);   // brings it below 2^27
    if (shift > 11) return NO_WORD;
    if (shift > 0) {
        bits -= (uint32_t)shift << 23;
        memcpy(&value, &bits, 4);
    } else shift = 0;
    return (uint32_t)round_even(value) << 4 | (uint32_t)shift;
}

// Slivers lose too much in single precision, so they take whole-number division.
static uint32_t scaled_ratio(int64_t n, int area) {
    int negative = (n < 0) != (area < 0);
    uint32_t by = (uint32_t)__builtin_abs(area), shift = 0;
    uint64_t whole = ((uint64_t)(n < 0 ? -n : n) + by / 2) / by;
    while (whole >= 1u << 27) {
        whole = (whole + 1) >> 1;
        if (++shift > 11) return NO_WORD;
    }
    uint32_t m = (uint32_t)whole;
    return (negative ? 0u - m : m) << 4 | shift;
}
static int64_t q16(float value) {                       // |value| below 2^31
    int whole = (int)value;
    return (int64_t)whole * 65536 + round_even((value - (float)whole) * 65536.0f);
}
static int slopes_exact(Plane *p, int64_t d1, int64_t d2, Point e1, Point e2, int area) {
    p->dx = scaled_ratio(d1 * e2.y - d2 * e1.y, area);
    p->dy = scaled_ratio(d2 * e1.x - d1 * e2.x, area);
    return (p->dx & 15) != NO_WORD && (p->dy & 15) != NO_WORD;
}

// Steps from the differences d1 and d2 between corners 1 and 2 and corner 0. 1: done, 0: out of range, -1: a sliver.
static inline int slopes(Plane *p, float d1, float d2, Point e1, Point e2, float inverse) {
    float x1 = (float)e1.x, y1 = (float)e1.y, x2 = (float)e2.x, y2 = (float)e2.y;
    float gx = (d1 * y2 - d2 * y1) * inverse, gy = (d2 * x1 - d1 * x2) * inverse;
    float far_x = __builtin_fabsf(x1) > __builtin_fabsf(x2) ? __builtin_fabsf(x1) : __builtin_fabsf(x2);
    float far_y = __builtin_fabsf(y1) > __builtin_fabsf(y2) ? __builtin_fabsf(y1) : __builtin_fabsf(y2);
    float span = __builtin_fabsf(d1) > __builtin_fabsf(d2) ? __builtin_fabsf(d1) : __builtin_fabsf(d2);
    if (__builtin_fabsf(gx) * far_x + __builtin_fabsf(gy) * far_y > span * 8.0f + 1048576.0f) return -1;
    p->dx = scaled(gx * 16.0f);
    p->dy = scaled(gy * 16.0f);
    return (p->dx & 15) != NO_WORD && (p->dy & 15) != NO_WORD;
}
static inline int plane_through(Plane *p, float a, float b, float c, Point e1, Point e2, float inverse, int area) {
    p->value = scaled(a);
    if ((p->value & 15) == NO_WORD) return 0;
    int done = slopes(p, b - a, c - a, e1, e2, inverse);
    if (done >= 0) return done;
    int64_t base = q16(a);
    return slopes_exact(p, q16(b) - base, q16(c) - base, e1, e2, area);
}
// The same for depths, 256 to a D24 code. The value word is the depth itself.
static inline int depth_plane(Plane *p, uint32_t a, uint32_t b, uint32_t c, Point e1, Point e2, float inverse, int area) {
    float d1 = b >= a ? (float)(b - a) : -(float)(a - b), d2 = c >= a ? (float)(c - a) : -(float)(a - c);
    p->value = a;
    int done = slopes(p, d1 * 0.00390625f, d2 * 0.00390625f, e1, e2, inverse);
    if (done >= 0) return done;
    return slopes_exact(p, ((int64_t)b - a) * 256, ((int64_t)c - a) * 256, e1, e2, area);
}
static inline uint32_t *put_plane(uint32_t *r, const Plane *p) { r[0] = p->value; r[1] = p->dx; r[2] = p->dy; return r + 3; }
static inline float step_of(uint32_t word) { return (float)((int32_t)word >> 4) * (float)(1 << (word & 15)) * (1.0f / 4096.0f); }

static inline uint32_t point_word(Point p) { return (uint32_t)p.x | (uint32_t)p.y << 16; }
static inline int area_of(Point a, Point b, Point c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

typedef struct { int left, top, right, bottom; } Box;   // pixels whose centers can be inside

static inline Box bounds(const Point *p, int count) {
    Box b = {p[0].x, p[0].y, p[0].x, p[0].y};
    for (int n = 1; n < count; ++n) {
        if (p[n].x < b.left) b.left = p[n].x;
        if (p[n].x > b.right) b.right = p[n].x;
        if (p[n].y < b.top) b.top = p[n].y;
        if (p[n].y > b.bottom) b.bottom = p[n].y;
    }
    b.left = (b.left + 7) >> 4; b.top = (b.top + 7) >> 4;
    b.right = (b.right + 8) >> 4; b.bottom = (b.bottom + 8) >> 4;
    if (b.right > SCREEN_W) b.right = SCREEN_W;
    if (b.bottom > SCREEN_H) b.bottom = SCREEN_H;
    return b;
}

static inline void add_ref(int tile, uint32_t at, uint32_t words) {
    rec_refs[ref_count++] = (uint32_t)tile << 22 | words << 17 | at;
    ++rec_tile_count[tile];
}

// Lists the tiles that a convex outline of 3 or 4 corners can touch. 0 if the reference table is full.
HL_HOT static int bin(uint32_t at, uint32_t words, const Point *p, int count, int positive, Box b) {
    int a[4], d[4], c[4], tx0 = b.left >> 5, tx1 = (b.right - 1) >> 5, ty0 = b.top >> 5, ty1 = (b.bottom - 1) >> 5;
    if (ref_count + (uint32_t)((tx1 - tx0 + 1) * (ty1 - ty0 + 1)) > MAX_REFS) return 0;
    int edges = tx0 == tx1 && ty0 == ty1 ? 0 : count;
    for (int i = 0; i < edges; ++i) {
        Point s = p[i], e = p[i + 1 == count ? 0 : i + 1];
        a[i] = positive ? s.y - e.y : e.y - s.y;
        d[i] = positive ? e.x - s.x : s.x - e.x;
        c[i] = -(a[i] * s.x + d[i] * s.y);
    }
    for (int ty = ty0; ty <= ty1; ++ty) {
        int y0 = ty * 32 < b.top ? b.top : ty * 32, y1 = ty * 32 + 31 >= b.bottom ? b.bottom - 1 : ty * 32 + 31;
        for (int tx = tx0; tx <= tx1; ++tx) {
            int tile = ty * COLUMNS + tx, in = 1;
            if (rec_hidden[tile] == look) continue;
            int x0 = tx * 32 < b.left ? b.left : tx * 32, x1 = tx * 32 + 31 >= b.right ? b.right - 1 : tx * 32 + 31;
            // Each edge at the pixel center where it is largest.
            for (int i = 0; i < edges; ++i)
                if (a[i] * ((a[i] > 0 ? x1 : x0) * 16 + 8) + d[i] * ((d[i] > 0 ? y1 : y0) * 16 + 8) + c[i] < 0) { in = 0; break; }
            if (in) add_ref(tile, at, words);
        }
    }
    return 1;
}

void rec_all_visible(void) { ++look; look_tx1 = -1; look_tx0 = 0; }

// The 8x8 cells where a value that starts at `at` and grows by right and down is not negative.
static inline uint64_t cells(int at, int right, int down) {
    uint32_t half[2];
    for (int h = 0; h < 2; ++h) {
        uint32_t bits = 0;                              // sign bits, shifted in from the last cell to the first
        for (int y = 3; y >= 0; --y) {
            int v = at + (h * 4 + y) * down + 7 * right;
            for (int x = 0; x < 8; ++x, v -= right) bits = bits << 1 | (uint32_t)v >> 31;
        }
        half[h] = ~bits;
    }
    return half[0] | (uint64_t)half[1] << 32;
}

HL_HOT int rec_visible(const ScreenVert *v, int count) {
    Point p[MAX_POLY];
    int a[MAX_POLY], b[MAX_POLY], c[MAX_POLY], slack[MAX_POLY], area = 0, seen = 0;
    int left = 1 << 20, right = 0, top = 1 << 20, bottom = 0;
    for (int i = 0; i < count; ++i) {
        p[i].x = round_even(v[i].x * 16.0f);
        p[i].y = round_even(v[i].y * 16.0f);
        if (p[i].x < left) left = p[i].x;
        if (p[i].x > right) right = p[i].x;
        if (p[i].y < top) top = p[i].y;
        if (p[i].y > bottom) bottom = p[i].y;
    }
    for (int i = 0; i < count; ++i) {
        Point s = p[i], e = p[i + 1 == count ? 0 : i + 1];
        area += s.x * e.y - s.y * e.x;
        a[i] = s.y - e.y; b[i] = e.x - s.x; c[i] = -(a[i] * s.x + b[i] * s.y);
    }
    if (area < 0) for (int i = 0; i < count; ++i) { a[i] = -a[i]; b[i] = -b[i]; c[i] = -c[i]; }
    // Rounded corners can bend the outline inward a little. What the polygon may touch is then more than what is
    // inside every edge, so for that each edge moves out until no corner is beyond it.
    for (int i = 0; i < count; ++i) {
        slack[i] = 0;
        for (int k = 0; k < count; ++k) {
            int beyond = -(a[i] * p[k].x + b[i] * p[k].y + c[i]);
            if (beyond > slack[i]) slack[i] = beyond;
        }
    }
    ++look;
    left = (left + 7) >> 4; top = (top + 7) >> 4;       // pixels whose centers can be inside
    right = (right + 8) >> 4; bottom = (bottom + 8) >> 4;
    if (right > SCREEN_W) right = SCREEN_W;
    if (bottom > SCREEN_H) bottom = SCREEN_H;
    look_tx0 = left >> 5; look_ty0 = top >> 5; look_tx1 = (right - 1) >> 5; look_ty1 = (bottom - 1) >> 5;
    if (left >= right || top >= bottom || !area) { look_tx1 = look_tx0 - 1; return 0; }
    int may_fill = right - left >= 8 && bottom - top >= 8;
    for (int ty = look_ty0; ty <= look_ty1; ++ty) for (int tx = look_tx0; tx <= look_tx1; ++tx) {
        int tile = ty * COLUMNS + tx;
        uint64_t open = ~rec_covered[tile], touched = ~0ull, filled = ~0ull;
        rec_covering[tile] = 0;
        if (!open) { rec_hidden[tile] = look; continue; }
        // Nothing covered yet: it cannot be hidden here. Too small to fill a cell: it cannot hide others.
        int may_hide = open != ~0ull;
        if (!may_hide && !may_fill) { seen = 1; continue; }
        for (int i = 0; i < count; ++i) {
            // The edge at the tile's first pixel center, and how much it can rise and fall from there.
            int first = a[i] * (tx * 512 + 8) + b[i] * (ty * 512 + 8) + c[i];
            int up = (a[i] > 0 ? a[i] : 0) + (b[i] > 0 ? b[i] : 0), down = (a[i] < 0 ? a[i] : 0) + (b[i] < 0 ? b[i] : 0);
            if (first + down * 496 > 0) continue;       // all of the tile is inside
            if (first + up * 496 + slack[i] < 0) { touched = filled = 0; break; }
            int step = a[i] * 64, down_step = b[i] * 64;
            if (may_hide) touched &= cells(first + up * 48 + slack[i], step, down_step);
            if (may_fill) filled &= cells(first + down * 48 - 1, step, down_step);
            if (!(touched & open)) break;               // hidden, whatever the other edges say
        }
        if (touched & open) { seen = 1; rec_covering[tile] = may_fill ? filled : 0; }
        else rec_hidden[tile] = look;
    }
    return seen;
}

HL_HOT void rec_covers(void) {
    for (int ty = look_ty0; ty <= look_ty1; ++ty) for (int tx = look_tx0; tx <= look_tx1; ++tx)
        rec_covered[ty * COLUMNS + tx] |= rec_covering[ty * COLUMNS + tx];
}

// Writes the fan p[0], p[i], p[i + 1] as records. Two neighbors make one record with four corners when their outline is
// convex: the GPU then draws corners 0, 1, 2 and 1, 2, 3, so p[0], where the planes start, comes third.
// Exactly one of the two depths is given. texture: base, size and pitch words, planes: of q, u and v.
typedef struct {
    uint32_t head, texture, key, state;
    const uint32_t *corner_depth, *colors;
    const Plane *depth, *planes;
} Look;
HL_HOT static void fan(const Point *p, int count, int positive, const Look *how) {
    uint32_t room = POOL_WORDS - TEXT_WORDS;
    int usable[MAX_POLY];
    for (int i = 1; i + 1 < count; ++i) {
        int area = area_of(p[0], p[i], p[i + 1]);
        Point t[3] = {p[0], p[i], p[i + 1]};
        usable[i] = 0;
        if (!area || (how->planes && (area > 0) != positive)) continue;
        Box b = bounds(t, 3);
        usable[i] = b.left >= b.right || b.top >= b.bottom ? 0 : area > 0 ? 1 : -1;
    }
    usable[count - 1] = 0;
    for (int i = 1; i + 1 < count; ++i) {
        if (!usable[i]) continue;
        int four = 0, up = usable[i] > 0;
        if (usable[i + 1] == usable[i]) {
            int at0 = area_of(p[0], p[i], p[i + 2]), at2 = area_of(p[i + 1], p[i + 2], p[i]);
            four = up ? at0 >= 0 && at2 >= 0 : at0 <= 0 && at2 <= 0;
        }
        int corners = 3 + four, order[4] = {i, i + 1, 0, i + 2};
        uint32_t at = pool_used, *r = &rec_pool[at], words = 1 + (uint32_t)corners;
        if (how->head & TEXTURED) words += 10;
        if (how->head & KEYED) ++words;
        words += how->depth ? 3 : (uint32_t)corners;
        if (how->colors) words += (uint32_t)corners;
        Point outline[4] = {p[0], p[i], p[i + 1], p[four ? i + 2 : 0]};
        uint32_t refs = ref_count;
        if (at + words > room || !bin(at, words, outline, corners, up, bounds(outline, corners))) {
            frame_stats.dropped += 1 + (uint32_t)four;
            i += four;
            continue;
        }
        i += four;
        if (refs == ref_count) continue;                // hidden, or between pixel centers
        *r++ = how->head | (four ? STRIP : 0);
        if (how->head & TEXTURED) *r++ = how->texture;
        if (how->head & KEYED) *r++ = how->key;
        r[0] = point_word(p[order[0]]) | how->state;
        for (int n = 1; n < corners; ++n) r[n] = point_word(p[order[n]]);
        r += corners;
        if (how->depth) r = put_plane(r, how->depth);
        else for (int n = 0; n < corners; ++n) *r++ = how->corner_depth[order[n]];
        if (how->colors) for (int n = 0; n < corners; ++n) *r++ = how->colors[order[n]] & 0xffffff;
        if (how->planes) for (int n = 0; n < 3; ++n) r = put_plane(r, &how->planes[n]);
        pool_used = at + words;
        frame_stats.triangles += 1 + (uint32_t)four;
    }
}

static inline uint32_t log_of(uint32_t side) { return 31 - (uint32_t)__builtin_clz(side); }
static inline uint32_t texture_word(uint32_t base, uint32_t width, uint32_t height) {
    return base >> 2 | log_of(width) << 21 | log_of(height) << 25;
}

HL_HOT int rec_polygon(const ScreenVert *v, int count, const GpuTexture *tex, uint32_t rgb, const uint32_t *colors) {
    Point p[MAX_POLY];
    uint32_t depth[MAX_POLY];
    float q[MAX_POLY], uq[MAX_POLY], vq[MAX_POLY], u[MAX_POLY], w[MAX_POLY];
    if (count < 3) return 1;
    uint32_t largest = (tex ? 18 + tex->keyed : 9) + (colors ? 4 : 0);  // words for two triangles
    if (pool_used + (uint32_t)(count - 1) / 2 * largest > POOL_WORDS - TEXT_WORDS) {
        frame_stats.dropped += (uint32_t)count - 2;
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        p[i].x = round_even(v[i].x * 16.0f);
        p[i].y = round_even(v[i].y * 16.0f);
        depth[i] = (uint32_t)(v[i].z * 4294966784.0f);
    }
    Look how = {.head = (colors ? COLORED : rgb & 0xffffff) | DEEP, .state = COLOR_WRITE | DEPTH_TEST | DEPTH_WRITE, .colors = colors};
    if (!tex) {                                         // the GPU works out the rest
        how.corner_depth = depth;
        fan(p, count, 0, &how);
        return 1;
    }
    float peak = 0, low_u = 1e9f, high_u = -1e9f, low_v = 1e9f, high_v = -1e9f;
    for (int i = 0; i < count; ++i) {
        u[i] = v[i].s * tex->s_scale - tex->s0;
        w[i] = v[i].t * tex->t_scale - tex->t0;
        if (!tex->repeat) {                             // keep nearest sampling off the neighbors' texels
            const float in = 1.0f / 64.0f;
            u[i] = u[i] < in ? in : u[i] > tex->s_max - in ? tex->s_max - in : u[i];
            w[i] = w[i] < in ? in : w[i] > tex->t_max - in ? tex->t_max - in : w[i];
        }
        if (v[i].inv_w > peak) peak = v[i].inv_w;
        if (u[i] < low_u) low_u = u[i];
        if (u[i] > high_u) high_u = u[i];
        if (w[i] < low_v) low_v = w[i];
        if (w[i] > high_v) high_v = w[i];
    }
    if (tex->repeat) {                                  // whole repeats, so the range centers on the first one
        float width = tex->width, height = tex->height;
        float shift_u = __builtin_floorf((low_u + high_u) * 0.5f / width) * width;
        float shift_v = __builtin_floorf((low_v + high_v) * 0.5f / height) * height;
        for (int i = 0; i < count; ++i) { u[i] -= shift_u; w[i] -= shift_v; }
        low_u -= shift_u; high_u -= shift_u; low_v -= shift_v; high_v -= shift_v;
    }
    if (!(low_u >= -1024.0f && high_u <= 1024.0f && low_v >= -1024.0f && high_v <= 1024.0f)) return 0;
    for (int i = 0; i < count; ++i) {
        float weight = v[i].inv_w * (0.5f / peak);
        if (!(weight >= 0.0078125f)) return 0;
        q[i] = weight * 2097152.0f;
        uq[i] = u[i] * weight * 2048.0f;
        vq[i] = w[i] * weight * 2048.0f;
    }

    // Gradients come from the largest triangle of the fan, the best conditioned one.
    int best = 0, area = 0;
    for (int i = 1; i + 1 < count; ++i) {
        int size = area_of(p[0], p[i], p[i + 1]);
        if (__builtin_abs(size) > __builtin_abs(area)) { area = size; best = i; }
    }
    if (!area) return 1;                                // covers no pixels
    int k = best + 1;
    Point e1 = {p[best].x - p[0].x, p[best].y - p[0].y}, e2 = {p[k].x - p[0].x, p[k].y - p[0].y};
    float inverse = 1.0f / (float)area;
    Plane planes[3], pd;
    if (!(depth_plane(&pd, depth[0], depth[best], depth[k], e1, e2, inverse, area) &&
          plane_through(&planes[0], q[0], q[best], q[k], e1, e2, inverse, area) &&
          plane_through(&planes[1], uq[0], uq[best], uq[k], e1, e2, inverse, area) &&
          plane_through(&planes[2], vq[0], vq[best], vq[k], e1, e2, inverse, area))) return 0;
    // Seen almost edge-on, the shared plane can be far off at the other corners. The GPU faults on a pixel whose
    // q is outside [1/256, 1]; the plane is flat, so checking the corners covers every pixel.
    float along = step_of(planes[0].dx) * 0.0625f, down = step_of(planes[0].dy) * 0.0625f;
    for (int i = 1; i < count; ++i) {
        float at = q[0] + along * (float)(p[i].x - p[0].x) + down * (float)(p[i].y - p[0].y);
        if (at < 8200.0f || at > 2097000.0f) return 0;
    }
    how.head |= TEXTURED;
    how.texture = texture_word(tex->base, tex->width, tex->height) | (uint32_t)tex->repeat << 29;
    if (tex->keyed || tex->pitch != tex->width * 2) {
        how.head |= KEYED;
        how.key = (tex->keyed ? KEY_COLOR : 0) | (uint32_t)tex->pitch << 14;
    }
    if (tex->keyed) how.state |= LEAVE_KEY;
    how.depth = &pd;
    how.planes = planes;
    fan(p, count, area > 0, &how);
    return 1;
}

// Pictures and boxes: a rectangle of pixels on top.
static uint32_t *area_record(int x, int y, int width, int height, uint32_t words) {
    if (width <= 0 || height <= 0 || x < 0 || y < 0 || x + width > SCREEN_W || y + height > SCREEN_H) return 0;
    int tx0 = x >> 5, ty0 = y >> 5, tx1 = (x + width - 1) >> 5, ty1 = (y + height - 1) >> 5;
    if (ref_count + (uint32_t)((tx1 - tx0 + 1) * (ty1 - ty0 + 1)) > MAX_REFS || pool_used + words > POOL_WORDS) return 0;
    for (int ty = ty0; ty <= ty1; ++ty) for (int tx = tx0; tx <= tx1; ++tx) add_ref(ty * COLUMNS + tx, pool_used, words);
    uint32_t *r = &rec_pool[pool_used];
    pool_used += words;
    return r;
}
static inline uint32_t pixel(int x, int y) { return (uint32_t)x << 4 | (uint32_t)y << 20; }

// Pixels of a texture, black left out.
static void sprite(int x, int y, int width, int height, uint32_t texture, uint32_t pitch, int u, int v) {
    uint32_t *r = area_record(x, y, width, height, SPRITE_WORDS);
    if (!r) return;
    r[0] = PICTURE | TEXTURED | KEYED | 0xffffff;
    r[1] = texture;
    r[2] = pitch << 14;                                 // key 0
    r[3] = pixel(u, v) | COLOR_WRITE | LEAVE_KEY;
    r[4] = pixel(x, y);
    r[5] = pixel(x + width, y + height);
}

void rec_text(int column, int row, const char *text) {
    for (; *text && column < TEXT_COLUMNS; ++text, ++column) {
        unsigned c = (unsigned char)*text;
        if (c <= 32 || c > 126) continue;
        sprite(column * 16, row * 16, 16, 16, texture_word(TEXT_FONT + (c - 32) * 512, 16, 16), 32, 0, 0);
    }
}

static uint32_t sheet_base = VRAM_IMAGES;
void rec_sheet(uint32_t base) { sheet_base = base; }

void rec_image(int x, int y, int width, int height, int sheet_x, int sheet_y) {
    sprite(x, y, width, height, texture_word(sheet_base, IMAGES_WIDE, 512), IMAGES_WIDE * 2, sheet_x, sheet_y);
}
void rec_letter(int x, int y, int width, int height, uint32_t address) {
    uint32_t side = (uint32_t)rec_letter_side(width);
    sprite(x, y, width, height, texture_word(address, side, 32), side * 2, 0, 0);
}
void rec_box(int x, int y, int width, int height, uint32_t rgb) {
    uint32_t *r = area_record(x, y, width, height, 3);
    if (!r) return;
    r[0] = BOX | (rgb & 0xffffff);
    r[1] = pixel(x, y) | COLOR_WRITE;
    r[2] = pixel(x + width, y + height);
}

HL_HOT void rec_prepare(void) {
    uint32_t base = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES, used = 0;
    for (int i = 0; i < TILES; ++i) {
        uint32_t count = rec_tile_count[i];
        rec_table[i * 2] = count ? base + LISTS_AT + used * 4 : 0;
        rec_table[i * 2 + 1] = count;
        rec_next[i] = used;
        used += count;
    }
    for (uint32_t i = 0; i < ref_count; ++i) {
        uint32_t ref = rec_refs[i];
        rec_lists[rec_next[ref >> 22]++] = (base + RECORDS_AT + (ref & 0x1ffff) * 4) | (ref >> 17 & 31) << 24;
    }
    frame_stats.refs = ref_count;
    frame_stats.bytes = sizeof rec_table + ref_count * 4 + pool_used * 4;
}

int rec_upload(int target) {
    uint32_t base = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES;
    // Clear color and depth; depth is not needed after the pass.
    uint32_t pass[8] = {0x3153504e, (uint32_t)target, 7, clear_color, 0xffffff, base + TABLE_AT, TILES, 0};
    return plat_upload_during_pass(base + TABLE_AT, rec_table, sizeof rec_table) ||
           plat_upload_during_pass(base + PASS_AT, pass, sizeof pass) ||
           plat_upload_during_pass(base + LISTS_AT, rec_lists, ref_count * 4) ||
           plat_upload_during_pass(base + RECORDS_AT, rec_pool, pool_used * 4) ? -1 : 0;
}

int rec_submit(void) {
    uint32_t at = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES + PASS_AT;
    frame ^= 1;
    return plat_gpu(GPU_PASS, &at, 1);
}
