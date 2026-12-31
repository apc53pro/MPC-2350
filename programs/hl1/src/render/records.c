// The plane arithmetic follows sdk/narm_gpu_draw.tch, and test_records.c
// compares the records with that SDK's word for word. One difference: a flat
// polygon's texture and depth gradients are worked out once, not per triangle.
#include "records.h"
#include "text.h"
#include "../platform/plat.h"
#include <string.h>

// A frame's area: the tile table, the pass, the tile lists, then the records exactly as rec_pool holds them.
// The GPU reads one area while the next frame goes to the other.
enum { ROWS = SCREEN_H / 4, ROW_WORDS = SCREEN_W / 4 / 32 };        // of cells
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
enum { PART = 4096 };
HL_FAST uint32_t rec_lists[PART];                       // the tiles' lists on their way to the GPU, a part at a time
HL_FAST uint32_t rec_table[TILES * 2], rec_next[TILES];
HL_FAST uint16_t rec_tile_count[TILES];
HL_FAST uint32_t rec_covered[ROWS][ROW_WORDS];          // cells of 4x4 pixels that are filled, a bit each
HL_FAST uint8_t rec_full[ROWS];                         // the row has no open cell left
HL_FAST uint8_t rec_covering[ROWS][2];                  // the first and last cell that the polygon rec_visible looked at fills
HL_FAST uint16_t rec_hidden[TILES];                     // == look: that polygon is hidden in this tile
static uint16_t look;
static int look_first, look_last;                       // rows of rec_covering
static uint32_t pool_used, ref_count, clear_color, blend;
static int frame;

int rec_in_fast_memory(void) { return (uintptr_t)rec_pool >> 24 == 0x20; }

void rec_begin(uint32_t color) {
    pool_used = ref_count = 0;
    clear_color = color;
    memset(rec_tile_count, 0, sizeof rec_tile_count);
    memset(rec_covered, 0, sizeof rec_covered);
    memset(rec_full, 0, sizeof rec_full);
    memset(rec_hidden, 0, sizeof rec_hidden);
    look = 1;
    blend = 0;
    memset(&frame_stats, 0, sizeof frame_stats);
}

void rec_blend(uint32_t how) { blend = how; }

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

void rec_all_visible(void) { ++look; look_last = -1; look_first = 0; }

// One side of a polygon across the rows of cells: x = at + step * row.
typedef struct { float at, step; } Side;
typedef struct { Side low[MAX_POLY], high[MAX_POLY]; int lows, highs, first, last; } Outline;

// Adds the side where a * x + b * y + from is not negative, with x and y counted in cells. `more`: the outline may grow by
// rounding, else shrink. Both are safe: what may show then takes in more cells, what surely hides others fewer.
static inline void add_side(Outline *o, int a, int b, int from, int more) {
    if (!a) {                                           // level: whole rows are in or out
        if (!b) { if (from < 0) o->last = -1; return; }
        int row = b > 0 ? -from / b : from / -b;        // rounded toward 0, so look at the neighbors
        if (b > 0) {
            while (from + b * row < 0) ++row;
            while (row > 0 && from + b * (row - 1) >= 0) --row;
            if (row > o->first) o->first = row;
        } else {
            while (row >= 0 && from + b * row < 0) --row;
            while (from + b * (row + 1) >= 0) ++row;
            if (row < o->last) o->last = row;
        }
        return;
    }
    float by = -1.0f / (float)a, at = (float)from * by, step = (float)b * by;
    float loose = (__builtin_fabsf(at) + __builtin_fabsf(step) * ROWS) * (1.0f / 2097152) + 1.0f / 512;
    if ((a > 0) == more) loose = -loose;
    if (a > 0) o->low[o->lows++] = (Side){at + loose, step};
    else o->high[o->highs++] = (Side){at + loose, step};
}

// The cells of a row between the sides, within left and right. 0 if there are none.
static inline int span(const Outline *o, int row, float left, float right, int *first, int *last) {
    float y = (float)row;
    for (int i = 0; i < o->lows; ++i) { float x = o->low[i].at + o->low[i].step * y; if (x > left) left = x; }
    for (int i = 0; i < o->highs; ++i) { float x = o->high[i].at + o->high[i].step * y; if (x < right) right = x; }
    if (!(left <= right)) return 0;
    int from = (int)left;
    if ((float)from < left) ++from;
    *first = from;
    *last = (int)right;
    return from <= *last;
}

HL_HOT int rec_visible(const ScreenVert *v, int count) {
    Point p[MAX_POLY];
    int a[MAX_POLY], b[MAX_POLY], c[MAX_POLY], area = 0, seen = 0;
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
    ++look;
    look_first = 0; look_last = -1;                     // hides nothing yet
    left = (left + 7) >> 4; top = (top + 7) >> 4;       // pixels whose centers can be inside
    right = (right + 8) >> 4; bottom = (bottom + 8) >> 4;
    if (right > SCREEN_W) right = SCREEN_W;
    if (bottom > SCREEN_H) bottom = SCREEN_H;
    if (left >= right || top >= bottom || !area) return 0;
    int may_fill = right - left >= 8 && bottom - top >= 8;      // else it cannot fill a cell
    int row0 = top >> 2, row1 = (bottom - 1) >> 2;
    Outline may, sure;
    may.lows = may.highs = sure.lows = sure.highs = 0;
    may.first = sure.first = row0;
    may.last = sure.last = row1;
    for (int i = 0; i < count; ++i) {
        if (area < 0) { a[i] = -a[i]; b[i] = -b[i]; c[i] = -c[i]; }
        // Rounded corners can bend the outline inward a little. What the polygon may touch is then more than what is
        // inside every edge, so for that each edge moves out until no corner is beyond it.
        int slack = 0;
        for (int k = 0; k < count; ++k) {
            int beyond = -(a[i] * p[k].x + b[i] * p[k].y + c[i]);
            if (beyond > slack) slack = beyond;
        }
        // The edge at the first pixel center of cell 0, and how much it can rise and fall from there within a cell.
        int first = (a[i] + b[i]) * 8 + c[i];
        int up = (a[i] > 0 ? a[i] : 0) + (b[i] > 0 ? b[i] : 0), down = (a[i] < 0 ? a[i] : 0) + (b[i] < 0 ? b[i] : 0);
        add_side(&may, a[i] * 64, b[i] * 64, first + up * 48 + slack, 1);
        if (may_fill) add_side(&sure, a[i] * 64, b[i] * 64, first + down * 48 - 1, 0);
    }
    float cell0 = (float)(left >> 2), cell1 = (float)((right - 1) >> 2);
    int tx0 = left >> 5, tx1 = (right - 1) >> 5;
    for (int ty = row0 >> 3; ty <= row1 >> 3; ++ty) {
        uint32_t open[ROW_WORDS] = {0};                 // a byte for each tile: columns of it where something may show
        int row = ty * 8 < may.first ? may.first : ty * 8, end = ty * 8 + 7 > may.last ? may.last : ty * 8 + 7, first, last;
        for (; row <= end; ++row) {
            if (rec_full[row] || !span(&may, row, cell0, cell1, &first, &last)) continue;
            const uint32_t *covered = rec_covered[row];
            uint32_t mask = ~0u << (first & 31);
            for (int w = first >> 5, to = last >> 5; w <= to; ++w, mask = ~0u) {
                if (w == to) mask &= ~0u >> (31 - (last & 31));
                open[w] |= mask & ~covered[w];
            }
        }
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (open[tx >> 2] >> (tx & 3) * 8 & 255) seen = 1;
            else rec_hidden[ty * COLUMNS + tx] = look;
        }
    }
    if (seen && may_fill) {
        look_first = sure.first; look_last = sure.last;
        for (int row = look_first; row <= look_last; ++row) {
            int first, last;
            if (rec_full[row] || !span(&sure, row, cell0, cell1, &first, &last)) { first = 1; last = 0; }
            rec_covering[row][0] = (uint8_t)first;
            rec_covering[row][1] = (uint8_t)last;
        }
    }
    return seen;
}

HL_HOT void rec_covers(void) {
    for (int row = look_first; row <= look_last; ++row) {
        int first = rec_covering[row][0], last = rec_covering[row][1];
        if (first > last) continue;
        uint32_t mask = ~0u << (first & 31);
        for (int w = first >> 5, to = last >> 5; w <= to; ++w, mask = ~0u)
            rec_covered[row][w] |= w == to ? mask & ~0u >> (31 - (last & 31)) : mask;
        const uint32_t *c = rec_covered[row];
        rec_full[row] = (c[0] & c[1] & c[2] & c[3] & c[4]) == ~0u;
    }
}

// Writes the fan p[0], p[i], p[i + 1] as records. Two neighbors make one record with four corners when their outline is
// convex: the GPU then draws corners 0, 1, 2 and 1, 2, 3, so p[0], where the planes start, comes third.
// Exactly one of the two depths is given. texture: base, size and pitch words, planes: of q, u and v.
typedef struct {
    uint32_t head, texture, key, state, effects;
    const uint32_t *corner_depth, *colors;
    uint32_t color_bits;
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
        if (how->effects) ++words;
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
        if (how->effects) r[1] |= POINT_EFFECTS;
        r += corners;
        if (how->effects) *r++ = how->effects;
        if (how->depth) r = put_plane(r, how->depth);
        else for (int n = 0; n < corners; ++n) *r++ = how->corner_depth[order[n]];
        if (how->colors) for (int n = 0; n < corners; ++n) *r++ = how->colors[order[n]] & how->color_bits;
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
    uint32_t largest = (tex ? 18 + tex->keyed : 9) + (colors ? 4 : 0) + (blend != 0);  // words for two triangles
    if (pool_used + (uint32_t)(count - 1) / 2 * largest > POOL_WORDS - TEXT_WORDS) {
        frame_stats.dropped += (uint32_t)count - 2;
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        p[i].x = round_even(v[i].x * 16.0f);
        p[i].y = round_even(v[i].y * 16.0f);
        depth[i] = (uint32_t)(v[i].z * 4294966784.0f);
    }
    Look how = {.head = (colors ? COLORED : rgb & 0xffffff) | DEEP, .colors = colors, .effects = blend & ~BLEND_KEEPS_DEPTH, .color_bits = blend ? ~0u : 0xffffff,
                .state = COLOR_WRITE | DEPTH_TEST | (!blend || blend & BLEND_KEEPS_DEPTH ? DEPTH_WRITE : 0)};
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

static inline uint32_t pixel(int x, int y) { return (uint32_t)x << 4 | (uint32_t)y << 20; }

// Pictures and boxes: a rectangle of pixels on top. Returns where the two words of its corners go; `before` words come first.
static uint32_t *area_record(int x, int y, int width, int height, uint32_t before) {
    uint32_t words = before + 2 + (blend != 0);
    if (width <= 0 || height <= 0 || x < 0 || y < 0 || x + width > SCREEN_W || y + height > SCREEN_H) return 0;
    int tx0 = x >> 5, ty0 = y >> 5, tx1 = (x + width - 1) >> 5, ty1 = (y + height - 1) >> 5;
    if (ref_count + (uint32_t)((tx1 - tx0 + 1) * (ty1 - ty0 + 1)) > MAX_REFS || pool_used + words > POOL_WORDS) return 0;
    for (int ty = ty0; ty <= ty1; ++ty) for (int tx = tx0; tx <= tx1; ++tx) add_ref(ty * COLUMNS + tx, pool_used, words);
    uint32_t *r = &rec_pool[pool_used + before];
    pool_used += words;
    r[0] = pixel(x, y);
    r[1] = pixel(x + width, y + height);
    if (blend) r[2] = blend & ~BLEND_KEEPS_DEPTH;
    return r;
}

// Pixels of a texture times a color, black left out.
static void sprite(int x, int y, int width, int height, uint32_t texture, uint32_t pitch, int u, int v, uint32_t rgb) {
    uint32_t *r = area_record(x, y, width, height, 4);
    if (!r) return;
    r[-4] = PICTURE | TEXTURED | KEYED | (rgb & 0xffffff);
    r[-3] = texture;
    r[-2] = pitch << 14;                                // key 0
    r[-1] = pixel(u, v) | COLOR_WRITE | LEAVE_KEY;
    if (blend) r[0] |= POINT_EFFECTS;
}

void rec_text(int column, int row, const char *text) {
    for (; *text && column < TEXT_COLUMNS; ++text, ++column) {
        unsigned c = (unsigned char)*text;
        if (c <= 32 || c > 126) continue;
        sprite(column * 16, row * 16, 16, 16, texture_word(TEXT_FONT + (c - 32) * 512, 16, 16), 32, 0, 0, 0xffffff);
    }
}

static uint32_t sheet_base = VRAM_IMAGES;
void rec_sheet(uint32_t base) { sheet_base = base; }

void rec_image(int x, int y, int width, int height, int sheet_x, int sheet_y, uint32_t rgb) {
    sprite(x, y, width, height, texture_word(sheet_base, IMAGES_WIDE, 512), IMAGES_WIDE * 2, sheet_x, sheet_y, rgb);
}
void rec_letter(int x, int y, int width, int height, uint32_t address, uint32_t rgb) {
    uint32_t side = (uint32_t)rec_letter_side(width);
    sprite(x, y, width, height, texture_word(address, side, 32), side * 2, 0, 0, rgb);
}
void rec_box(int x, int y, int width, int height, uint32_t rgb) {
    uint32_t *r = area_record(x, y, width, height, 1);
    if (!r) return;
    r[-1] = BOX | (rgb & 0xffffff);
    r[0] |= COLOR_WRITE;
    if (blend) r[1] |= POINT_EFFECTS;
}

HL_HOT void rec_prepare(void) {
    uint32_t base = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES, used = 0;
    for (int i = 0; i < TILES; ++i) {
        uint32_t count = rec_tile_count[i];
        rec_table[i * 2] = count ? base + LISTS_AT + used * 4 : 0;
        rec_table[i * 2 + 1] = count;
        used += count;
    }
    frame_stats.refs = ref_count;
    frame_stats.bytes = sizeof rec_table + ref_count * 4 + pool_used * 4;
}

// Sorts the references by tile, those of a tile in the order they came, and sends them. Most frames are one part.
HL_HOT static int upload_lists(uint32_t base) {
    for (uint32_t first = 0; first < ref_count; first += PART) {
        uint32_t count = ref_count - first < PART ? ref_count - first : PART;
        for (uint32_t i = 0, used = 0; i < TILES; ++i) { rec_next[i] = used - first; used += rec_tile_count[i]; }
        for (uint32_t i = 0; i < ref_count; ++i) {
            uint32_t ref = rec_refs[i], at = rec_next[ref >> 22]++;
            if (at < count) rec_lists[at] = (base + RECORDS_AT + (ref & 0x1ffff) * 4) | (ref >> 17 & 31) << 24;
        }
        if (plat_upload_during_pass(base + LISTS_AT + first * 4, rec_lists, count * 4)) return -1;
    }
    return 0;
}

int rec_upload(int target) {
    uint32_t base = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES;
    // Clear color and depth; depth is not needed after the pass.
    uint32_t pass[8] = {0x3153504e, (uint32_t)target, 7, clear_color, 0xffffff, base + TABLE_AT, TILES, 0};
    return plat_upload_during_pass(base + TABLE_AT, rec_table, sizeof rec_table) ||
           plat_upload_during_pass(base + PASS_AT, pass, sizeof pass) ||
           upload_lists(base) ||
           plat_upload_during_pass(base + RECORDS_AT, rec_pool, pool_used * 4) ? -1 : 0;
}

int rec_submit(void) {
    uint32_t at = VRAM_FRAMES + (uint32_t)frame * FRAME_BYTES + PASS_AT;
    frame ^= 1;
    return plat_gpu(GPU_PASS, &at, 1);
}
