// The record format is in the GPU project's GPU_CONTROL.md, section 6. The plane arithmetic follows programs/hl1/src/render/records.c.
#include "gpu.h"
#include "plat.h"

GpuStats gpu_stats;
uint32_t gpu_losses;

// ---- graphics memory: one pass at a time, then textures. Uploads wait for the pass that is being drawn ----

enum { MOST_REFS = 65536, MOST_RECORDS = 16384, RECORD_WORDS = 1 << 17 };
enum { TILES = 300, COLUMNS = 20, MOST_TRIANGLES = GPU_CORNERS - 2 };
enum { V_PASS = 0x280000, V_TABLE = V_PASS + 32, V_LISTS = V_PASS + 4096, V_RECORDS = V_LISTS + MOST_REFS * 4, V_TEXTURES = V_RECORDS + RECORD_WORDS * 4, V_END = 0x800000 };
enum { PART = 956 / 4, SCREEN_BYTES = 0x96000, KEY = 0xf81f };

_Static_assert(V_TABLE + TILES * 8 <= GPU_SPARE && GPU_SPARE + GPU_SPARE_BYTES <= V_LISTS, "the spare part");
static void upload(uint32_t at, const void *from, uint32_t bytes) { if (plat_gpu_write(at, from, bytes) < 0) vm_fatal("the GPU takes no more data"); }
static void command(unsigned number, const uint32_t *args, unsigned words) { if (plat_gpu(number, args, words) < 0) vm_fatal("the GPU refuses command %u", number); }

static uint32_t record_part[PART];                  // records on their way out
static uint32_t record_used, record_count, ref_count;       // record_used: words of this pass
static uint16_t tile_refs[TILES];
static Ref refs, lists;                             // tile << 22 | words << 17 | first word, as they come; then sorted
static bool clear_color, clear_depth;               // when the pass starts
static uint32_t clear_rgb565, clear_d24, pass_number = 1;
static int back = -1;
static bool dropping;                               // the memory was lost, and with it this picture: nothing is drawn or shown until the next one
static bool begun;                                  // the program has given something for this picture
static int stale;                                   // so many of the next pictures start with one that holds something else

static uint16_t to565(uint32_t c) {                 // rounded, as the GPU does it
    return (uint16_t)(((c & 255) * 31 + 127) / 255 << 11 | ((c >> 8 & 255) * 63 + 127) / 255 << 5 | ((c >> 16 & 255) * 31 + 127) / 255);
}
static uint32_t from565(uint32_t p) {
    uint32_t r = p >> 11, g = p >> 5 & 63, b = p & 31;
    return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16;
}

static void emit(const uint32_t *words, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        record_part[record_used++ % PART] = words[i];
        if (record_used % PART == 0) upload(V_RECORDS + (record_used - PART) * 4, record_part, PART * 4);
    }
}
static uint32_t hidden(void) {                      // the picture that is drawn on. It is asked for late, since the pointer may change it (pointer.c)
    if (back < 0 && (back = plat_gpu(GPU_BACK, NULL, 0)) < 0) vm_fatal("there is no GPU");
    return (uint32_t)back;
}
static void ready(void) {
    if (!refs && (!(refs = native_alloc(MOST_REFS * 4)) || !(lists = native_alloc(MOST_REFS * 4)))) vm_fatal("no memory for the drawing lists");
}
static void forget(void) {                          // the records, drawn or not
    record_used = record_count = ref_count = 0;
    memset(tile_refs, 0, sizeof tile_refs);
    clear_color = clear_depth = false;
    ++pass_number;
}
static void start_black(void) {                     // a pass must not go on from what it finds there: the GPU refuses it if another program left it unfinished
    clear_color = clear_depth = true;
    clear_rgb565 = 0;
    clear_d24 = 0xffffff;
    --stale;
}
static bool gone(void) {                            // asked right before all that needs what is in graphics memory
    if (!plat_gpu_lost()) return dropping;
    ++gpu_losses;
    gpu_lost();
    back = -1;
    if (begun) dropping = true; else { stale = 2; start_black(); }
    return true;
}
static void begin(void) { if (!begun) { gone(); begun = true; } }       // what was lost between two pictures costs none
void gpu_flush(void) {
    ready();
    begin();
    if (!record_used && !clear_color && !clear_depth) return;
    if (gone()) { forget(); return; }
    if (record_used % PART) upload(V_RECORDS + (record_used - record_used % PART) * 4, record_part, record_used % PART * 4);
    static uint32_t next[TILES];
    uint32_t part[PART], used = 0;
    for (uint32_t i = 0; i < TILES; ++i) { next[i] = used; used += tile_refs[i]; }
    for (uint32_t i = 0; i < TILES * 2; ++i) {      // the table: address and count of each list
        uint32_t tile = i / 2;
        part[i % PART] = i & 1 ? tile_refs[tile] : tile_refs[tile] ? V_LISTS + next[tile] * 4 : 0;
        if (i % PART == PART - 1 || i == TILES * 2 - 1) upload(V_TABLE + (i - i % PART) * 4, part, (i % PART + 1) * 4);
    }
    for (uint32_t i = 0; i < ref_count; ++i) {
        uint32_t ref = mem_r32(refs + i * 4);
        mem_w32(lists + next[ref >> 22]++ * 4, (V_RECORDS + (ref & 0x1ffff) * 4) | (ref >> 17 & 31) << 24);
    }
    for (uint32_t i = 0; i < ref_count; i += PART) {
        uint32_t n = ref_count - i < PART ? ref_count - i : PART;
        mem_read(lists + i * 4, part, n * 4);
        upload(V_LISTS + i * 4, part, n * 4);
    }
    // Without a clear, the tiles that nothing touches stay as they are.
    uint32_t pass[8] = {0x3153504e, hidden(), clear_color | clear_depth << 1 | (!clear_color && !clear_depth) << 3, clear_rgb565, clear_d24, V_TABLE, TILES, 0}, at = V_PASS;
    upload(V_PASS, pass, sizeof pass);
    if (gone()) { forget(); return; }
    command(GPU_PASS, &at, 1);
    ++gpu_stats.passes;
    gpu_stats.references += ref_count;
    forget();
}
void gpu_open(void) {
    forget();
    gpu_lost();
    dropping = begun = false;
    stale = 2;
    back = -1;
    start_black();
}
void gpu_present(void) {
    gpu_flush();
    uint32_t target = hidden();
    if (!gone()) command(GPU_PRESENT, &target, 1);
    else { dropping = false; stale = 2; }
    back = -1;
    begun = false;
    if (stale) start_black();
}
static void room(uint32_t words, uint32_t references) {
    ready();
    if (record_used + words > RECORD_WORDS || ref_count + references > MOST_REFS || record_count + MOST_TRIANGLES > MOST_RECORDS) gpu_flush();
}

// ---- textures ----

enum { CELLS = 16 };                                // a texture has 16 x 16 cells at most, and each has its mean alpha
typedef struct {
    Ref pixels;                                     // the original: 4 bytes a texel, and behind it a byte for each cell: the mean alpha of its texels that are no holes, 0: all are
    uint32_t at;                                    // in graphics memory; 0: not there
    uint32_t used, pass;                            // when it was last used, and in which pass
    uint8_t log_w, log_h, mean;
    int16_t limit, hole, solid;                     // up to the limit an alpha makes a hole. The highest one that did, or -1, and the lowest that did not, or 256
    bool there, mixed, newer, negative;             // mixed: the cells differ. mean is that of all; newer: graphics memory has texels that the original lacks; negative: and it has inverted colors
} Texture;
static Texture textures[GPU_TEXTURES];
static uint32_t uses;
uint32_t gpu_texture_edits;

static uint32_t pitch_of(const Texture *t) { return t->log_w ? 2u << t->log_w : 4; }
static uint32_t bytes_of(const Texture *t) { return pitch_of(t) << t->log_h; }
uint32_t gpu_texture_width(int n) { return textures[n].there ? 1u << textures[n].log_w : 0; }
uint32_t gpu_texture_height(int n) { return textures[n].there ? 1u << textures[n].log_h : 0; }

static void keep(Texture *t) {                      // the original gets what only graphics memory has
    if (!t->newer) return;
    uint32_t pitch = pitch_of(t), width = 1u << t->log_w;
    for (uint32_t y = 0; y < 1u << t->log_h; ++y) for (uint32_t x = 0; x < width; x += 256) {
        uint16_t part[256];
        uint32_t wide[64], n = width - x < 256 ? width - x : 256;
        if (plat_gpu_read(t->at + y * pitch + x * 2, part, n * 2) < 0) vm_fatal("the GPU gives a texture not back");
        if (gone()) return;                         // the original stays as it is
        for (uint32_t i = 0; i < n; i += 64) {
            uint32_t k = n - i < 64 ? n - i : 64;
            for (uint32_t j = 0; j < k; ++j) wide[j] = part[i + j] == KEY && t->hole >= 0 ? 0 : from565(part[i + j]) | 0xff000000;
            mem_write(t->pixels + ((y << t->log_w) + x + i) * 4, wide, k * 4);
        }
    }
    t->newer = false;
}
static uint32_t across(uint32_t log) { return log < 4 ? 1u << log : CELLS; }
static void measure(Texture *t, uint32_t x, uint32_t y, uint32_t width, uint32_t height) {      // the cells that a part touches
    uint32_t cells_x = across(t->log_w), cells_y = across(t->log_h), wide = (1u << t->log_w) / cells_x, high = (1u << t->log_h) / cells_y;
    Ref means = t->pixels + (4u << t->log_w << t->log_h);
    for (uint32_t cy = y / high; cy <= (y + height - 1) / high; ++cy) for (uint32_t cx = x / wide; cx <= (x + width - 1) / wide; ++cx) {
        uint32_t solid = 0, sum = 0, texels[64];    // a cell is 64 wide at most
        for (uint32_t row = cy * high; row < (cy + 1) * high; ++row) {
            mem_read(t->pixels + ((row << t->log_w) + cx * wide) * 4, texels, wide * 4);
            for (uint32_t i = 0; i < wide; ++i) if ((int)(texels[i] >> 24) > t->limit) { ++solid; sum += texels[i] >> 24; }
        }
        mem_w8(means + cy * CELLS + cx, (uint8_t)(solid ? (sum + solid / 2) / solid : 0));
    }
    uint32_t n = 0, sum = 0, first = 0;
    t->mixed = false;
    for (uint32_t cy = 0; cy < cells_y; ++cy) {
        uint8_t row[CELLS];
        mem_read(means + cy * CELLS, row, cells_x);
        for (uint32_t i = 0; i < cells_x; ++i) if (row[i]) { ++n; sum += row[i]; if (!first) first = row[i]; else if (row[i] != first) t->mixed = true; }
    }
    t->mean = (uint8_t)(n ? (sum + n / 2) / n : 255);
}
static void cells_of(float a, float b, uint32_t cells, bool repeat, int *from, int *to) {
    if (a > b) { float c = a; a = b; b = c; }
    float n = (float)cells;
    *from = 0;
    *to = (int)cells - 1;
    if (repeat) {
        if (!(b - a < 1)) return;
        float turns = __builtin_floorf(a);
        a -= turns; b -= turns;
    } else { a = a > 0 ? a < 1 ? a : 1 : 0; b = b > 0 ? b < 1 ? b : 1 : 0; }
    *from = (int)(a * n + 0.01f);
    int end = (int)__builtin_ceilf(b * n - 0.01f) - 1;
    if (*from >= (int)cells) *from = repeat ? 0 : (int)cells - 1;
    *to = end < *from ? *from : end;
}
uint32_t gpu_texture_mean(int n, float s0, float t0, float s1, float t1, bool repeat_s, bool repeat_t) {
    const Texture *t = &textures[n];
    if (!t->there || !t->mixed) return t->there ? t->mean : 255;
    uint32_t cells_x = across(t->log_w), cells_y = across(t->log_h), count = 0, sum = 0;
    int x0, x1, y0, y1;
    cells_of(s0, s1, cells_x, repeat_s, &x0, &x1);
    cells_of(t0, t1, cells_y, repeat_t, &y0, &y1);
    for (int y = y0; y <= y1; ++y) {
        uint8_t row[CELLS];
        mem_read(t->pixels + (4u << t->log_w << t->log_h) + ((uint32_t)y & (cells_y - 1)) * CELLS, row, cells_x);
        for (int x = x0; x <= x1; ++x) { uint32_t v = row[(uint32_t)x & (cells_x - 1)]; if (v) { ++count; sum += v; } }
    }
    return count ? (sum + count / 2) / count : 255;
}
static void send(Texture *t, uint32_t x, uint32_t y, uint32_t width, uint32_t height) {       // a part of the original
    measure(t, x, y, width, height);
    uint32_t pitch = pitch_of(t), x0 = x & ~1u, used = 0, from = 0;
    uint16_t part[PART * 2];
    width = (x + width + 1) & ~1u;                  // whole words
    if (width > pitch / 2) width = pitch / 2;
    for (uint32_t row = y; row < y + height; ++row) {
        uint32_t wide[64];
        for (uint32_t i = x0; i < width; i += 64) {
            uint32_t n = width - i < 64 ? width - i : 64, at = t->at + row * pitch + i * 2;
            uint32_t real = (i + n) > 1u << t->log_w ? (1u << t->log_w) - i : n;
            mem_read(t->pixels + ((row << t->log_w) + i) * 4, wide, real * 4);
            if (used && (from + used * 2 != at || used + n > PART * 2)) { upload(from, part, used * 2); used = 0; }
            if (!used) from = at;
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t c = k < real ? wide[k] : 0, alpha = c >> 24, p = to565(t->negative ? ~c : c);
                if (k >= real) p = 0;
                else if ((int)alpha <= t->limit) { p = KEY; if ((int)alpha > t->hole) t->hole = (int16_t)alpha; }
                else { if (p == KEY) p = KEY - 1; if ((int)alpha < t->solid) t->solid = (int16_t)alpha; }
                part[used++] = (uint16_t)p;
            }
        }
    }
    if (used) upload(from, part, used * 2);
    ++gpu_stats.uploads;
}
static void evict(Texture *t) {
    if (t->pass == pass_number) gpu_flush();
    keep(t);
    t->at = 0;
}
static uint32_t place(uint32_t bytes) {             // a gap in graphics memory, or 0
    for (uint32_t at = V_TEXTURES; at + bytes <= V_END;) {
        uint32_t next = 0;
        for (int i = 1; i < GPU_TEXTURES; ++i) {
            const Texture *t = &textures[i];
            if (t->at && t->at < at + bytes && at < t->at + ((bytes_of(t) + 3) & ~3u) && t->at + bytes_of(t) > next) next = (t->at + bytes_of(t) + 3) & ~3u;
        }
        if (!next) return at;
        at = next;
    }
    return 0;
}
uint32_t gpu_texture_use(int n, int limit) {
    Texture *t = &textures[n];
    if (!t->there) return 255;
    t->used = ++uses;
    if (t->at && t->limit != limit) {
        if (limit >= t->hole && limit < t->solid) t->limit = (int16_t)limit;          // the same picture
        else { if (t->pass == pass_number) gpu_flush(); keep(t); }
    }
    if (t->at && t->limit == limit) return t->mean;
    while (!t->at && !(t->at = place(bytes_of(t)))) {
        Texture *oldest = NULL;
        for (int i = 1; i < GPU_TEXTURES; ++i) if (textures[i].at && (!oldest || textures[i].used < oldest->used)) oldest = &textures[i];
        if (!oldest) vm_fatal("graphics memory is full");
        evict(oldest);
        ++gpu_stats.evictions;
    }
    t->limit = (int16_t)limit;
    t->hole = -1;
    t->solid = 256;
    send(t, 0, 0, 1u << t->log_w, 1u << t->log_h);
    return t->mean;
}
void gpu_texture_delete(int n) {
    Texture *t = &textures[n];
    ++gpu_texture_edits;
    if (t->pass == pass_number) gpu_flush();
    if (t->there) native_free(t->pixels);
    memset(t, 0, sizeof *t);
}
bool gpu_texture_size(int n, uint32_t width, uint32_t height) {
    Texture *t = &textures[n];
    uint32_t log_w = (uint32_t)__builtin_ctz(width), log_h = (uint32_t)__builtin_ctz(height);
    ++gpu_texture_edits;
    if (t->there && t->log_w == log_w && t->log_h == log_h) {
        if (t->pass == pass_number) gpu_flush();
        t->at = 0;
        t->newer = false;
    } else {
        gpu_texture_delete(n);
        if (!(t->pixels = native_alloc(width * height * 4 + CELLS * CELLS))) return false;
        t->there = true;
        t->log_w = (uint8_t)log_w;
        t->log_h = (uint8_t)log_h;
    }
    mem_clear(t->pixels, width * height * 4);
    return true;
}
void gpu_texture_put(int n, uint32_t x, uint32_t y, uint32_t count, const uint32_t *rgba) {
    Texture *t = &textures[n];
    ++gpu_texture_edits;
    if (t->newer) { if (t->pass == pass_number) gpu_flush(); keep(t); }
    mem_write(t->pixels + ((y << t->log_w) + x) * 4, rgba, count * 4);
}
void gpu_texture_get(int n, uint32_t x, uint32_t y, uint32_t count, uint32_t *rgba) {
    Texture *t = &textures[n];
    keep(t);
    mem_read(t->pixels + ((y << t->log_w) + x) * 4, rgba, count * 4);
}
void gpu_texture_changed(int n, uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    Texture *t = &textures[n];
    if (!t->at || !width || !height) return;        // sent when it is used
    if (t->pass == pass_number) gpu_flush();        // what is waiting must be drawn with the old texels
    if (t->at) send(t, x, y, width, height);
}
void gpu_lost(void) {
    ++gpu_texture_edits;
    for (int i = 1; i < GPU_TEXTURES; ++i) { textures[i].at = 0; textures[i].newer = false; }
}

// ---- the screen back into memory ----

static bool read_row(uint32_t x, uint32_t y, uint16_t *to, uint32_t count) {        // at most 256. False: the picture is lost
    if (plat_gpu_read(hidden() * SCREEN_BYTES + (y * SCREEN_W + x) * 2, to, count * 2) < 0) vm_fatal("the GPU gives the screen not back");
    return !gone();
}
void gpu_read(uint32_t x, uint32_t y, uint32_t width, uint32_t height, Ref to, uint32_t row_bytes) {
    gpu_flush();
    for (uint32_t row = 0; row < height; ++row) for (uint32_t i = 0; i < width; i += 128) {
        uint16_t part[128];
        uint8_t wide[384];
        uint32_t n = width - i < 128 ? width - i : 128;
        if (!read_row(x + i, y - row, part, n)) memset(part, 0, sizeof part);
        for (uint32_t k = 0; k < n; ++k) { uint32_t c = from565(part[k]); wide[3 * k] = (uint8_t)c; wide[3 * k + 1] = (uint8_t)(c >> 8); wide[3 * k + 2] = (uint8_t)(c >> 16); }
        mem_write(to + row * row_bytes + 3 * i, wide, 3 * n);
    }
}
void gpu_texture_from_screen(int n, uint32_t x, uint32_t y, uint32_t sx, uint32_t sy, uint32_t width, uint32_t height) {
    Texture *t = &textures[n];
    gpu_flush();
    bool whole = width == 1u << t->log_w && height == 1u << t->log_h, words = whole && !(width & 1);        // else through the original, whose other texels stay
    ++gpu_texture_edits;
    if (words) { t->negative = false; gpu_texture_use(n, t->at ? t->limit : -1); }
    for (uint32_t row = 0; row < height; ++row) for (uint32_t i = 0; i < width; i += 256) {
        uint16_t part[256];
        uint32_t count = width - i < 256 ? width - i : 256;
        if (!read_row(sx + i, sy - row, part, count)) return;          // the texture is sent again, as it was before
        if (words) {
            for (uint32_t k = 0; k < count; ++k) if (part[k] == KEY) part[k] = KEY - 1;
            upload(t->at + (y + row) * pitch_of(t) + (x + i) * 2, part, count * 2);
        } else {
            uint32_t wide[256];
            for (uint32_t k = 0; k < count; ++k) wide[k] = from565(part[k]) | 0xff000000;
            gpu_texture_put(n, x + i, y + row, count, wide);
        }
    }
    if (words) {
        uint8_t solid[CELLS * CELLS];
        memset(solid, 255, sizeof solid);
        mem_write(t->pixels + (4u << t->log_w << t->log_h), solid, sizeof solid);
        t->newer = true;
        t->hole = -1;
        t->solid = t->mean = 255;
        t->mixed = false;
    }
    else gpu_texture_changed(n, x, y, width, height);
}

// ---- records ----

enum { DEEP = 1u << 31, COLORED = 1u << 30, SCISSOR = 1u << 29, KEYED = 1u << 28, TEXTURED = 1u << 27, STRIP = 1u << 26, BOX = 1u << 24 };
enum { COLOR_WRITE = 1u << 14, DEPTH_TEST = 1u << 15, DEPTH_WRITE = 1u << 30, LEAVE_KEY = 1u << 31, POINT_EFFECTS = 1u << 31 };
enum { TOO_LARGE = 15 };
typedef struct { int x, y; } Point;                 // sixteenths of a pixel
typedef struct { uint32_t value, dx, dy; } Plane;   // words m << 4 | k for m * 16 * 2^k
typedef struct { int left, top, right, bottom; } Box;       // pixels whose centers can be inside

static int area_of(Point a, Point b, Point c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
static uint32_t scaled_ratio(int64_t n, int by) {
    bool negative = (n < 0) != (by < 0);
    uint32_t below = (uint32_t)__builtin_abs(by), shift = 0;
    uint64_t whole = ((uint64_t)(n < 0 ? -n : n) + below / 2) / below;
    while (whole >= 1u << 27) { whole = (whole + 1) >> 1; if (++shift > 11) return TOO_LARGE; }
    uint32_t m = (uint32_t)whole;
    return (negative ? 0u - m : m) << 4 | shift;
}
// a, b, c: the values at three corners in units of 2^-16; e1, e2: from the first corner to the others.
static bool plane_through(Plane *p, int64_t a, int64_t b, int64_t c, Point e1, Point e2, int area) {
    int64_t d1 = b - a, d2 = c - a;
    p->value = scaled_ratio(a, 16);
    p->dx = scaled_ratio(d1 * e2.y - d2 * e1.y, area);
    p->dy = scaled_ratio(d2 * e1.x - d1 * e2.x, area);
    return (p->value & 15) != TOO_LARGE && (p->dx & 15) != TOO_LARGE && (p->dy & 15) != TOO_LARGE;
}
static float step_of(uint32_t word) { return (float)((int32_t)word >> 4) * (float)(1 << (word & 15)) * (1.0f / 4096.0f); }
static int64_t q16(float v) { int whole = (int)v; return (int64_t)whole * 65536 + (int)((v - (float)whole) * 65536.0f); }
static uint32_t *put_plane(uint32_t *r, const Plane *p) { r[0] = p->value; r[1] = p->dx; r[2] = p->dy; return r + 3; }

static Box bounds(const Point *p, uint32_t count) {
    Box b = {p[0].x, p[0].y, p[0].x, p[0].y};
    for (uint32_t n = 1; n < count; ++n) {
        if (p[n].x < b.left) b.left = p[n].x;
        if (p[n].x > b.right) b.right = p[n].x;
        if (p[n].y < b.top) b.top = p[n].y;
        if (p[n].y > b.bottom) b.bottom = p[n].y;
    }
    return (Box){(b.left + 7) >> 4, (b.top + 7) >> 4, (b.right + 8) >> 4, (b.bottom + 8) >> 4};
}
static Box inside(Box b, const int16_t clip[4]) {
    if (b.left < clip[0]) b.left = clip[0];
    if (b.top < clip[1]) b.top = clip[1];
    if (b.right > clip[2]) b.right = clip[2];
    if (b.bottom > clip[3]) b.bottom = clip[3];
    return b;
}
// Lists the tiles that a convex outline can touch within the box. False: none. There is room for 300.
static bool list(uint32_t words, const Point *p, uint32_t count, bool positive, Box b) {
    int a[4], d[4], c[4], tx0 = b.left >> 5, tx1 = (b.right - 1) >> 5, ty0 = b.top >> 5, ty1 = (b.bottom - 1) >> 5;
    if (b.left >= b.right || b.top >= b.bottom) return false;
    uint32_t edges = tx0 == tx1 && ty0 == ty1 ? 0 : count, before = ref_count;
    for (uint32_t i = 0; i < edges; ++i) {
        Point s = p[i], e = p[i + 1 == count ? 0 : i + 1];
        a[i] = positive ? s.y - e.y : e.y - s.y;
        d[i] = positive ? e.x - s.x : s.x - e.x;
        c[i] = -(a[i] * s.x + d[i] * s.y);
    }
    for (int ty = ty0; ty <= ty1; ++ty) {
        int y0 = ty * 32 < b.top ? b.top : ty * 32, y1 = ty * 32 + 31 >= b.bottom ? b.bottom - 1 : ty * 32 + 31;
        for (int tx = tx0; tx <= tx1; ++tx) {
            int x0 = tx * 32 < b.left ? b.left : tx * 32, x1 = tx * 32 + 31 >= b.right ? b.right - 1 : tx * 32 + 31;
            bool in = true;
            for (uint32_t i = 0; in && i < edges; ++i)      // each edge at the pixel center where it is largest
                in = a[i] * ((a[i] > 0 ? x1 : x0) * 16 + 8) + d[i] * ((d[i] > 0 ? y1 : y0) * 16 + 8) + c[i] >= 0;
            if (!in) continue;
            uint32_t tile = (uint32_t)(ty * COLUMNS + tx);
            mem_w32(refs + ref_count++ * 4, tile << 22 | words << 17 | record_used);
            ++tile_refs[tile];
        }
    }
    return ref_count != before;
}

static bool everything(const int16_t clip[4]) { return clip[0] <= 0 && clip[1] <= 0 && clip[2] >= SCREEN_W && clip[3] >= SCREEN_H; }

void gpu_clear(bool color, bool depth, uint32_t rgb, float z, const int16_t clip[4]) {
    ready();
    if (!color && !depth) return;
    begin();
    uint32_t d24 = z >= 1 ? 0xffffff : z <= 0 ? 0 : (uint32_t)(z * 16777215.0f);
    if (!record_used && everything(clip)) {
        if (color) { clear_color = true; clear_rgb565 = to565(rgb); }
        if (depth) { clear_depth = true; clear_d24 = d24; }
        return;
    }
    if (clip[0] >= clip[2] || clip[1] >= clip[3]) return;
    room(8, TILES);
    uint32_t r[4] = {BOX | (rgb & 0xffffff) | (depth ? DEEP : 0), (uint32_t)clip[0] << 4 | (uint32_t)clip[1] << 20 | (color ? COLOR_WRITE : 0) | (depth ? DEPTH_WRITE | DEPTH_TEST : 0),
                     (uint32_t)clip[2] << 4 | (uint32_t)clip[3] << 20 | 2u << 14, d24 << 8};
    list(depth ? 4 : 3, NULL, 0, true, (Box){clip[0], clip[1], clip[2], clip[3]});
    emit(r, depth ? 4 : 3);
    ++record_count;
}

typedef struct { uint32_t head, texture, key, state, function, effects, scissor[2]; const uint32_t *depths, *colors; Plane depth, planes[3]; } Look;

// The fan p[0], p[i], p[i + 1]. Two neighbors make one record of four corners if their outline is convex: the GPU draws the
// corners 0, 1, 2 and 1, 2, 3, so p[0], where the planes start, comes third.
static void fan(const Point *p, uint32_t count, bool positive, const Look *how, const int16_t clip[4]) {
    for (uint32_t i = 1; i + 1 < count; ++i) {
        int area = area_of(p[0], p[i], p[i + 1]);
        bool up = area > 0, four = false, textured = how->head & TEXTURED;
        if (!area || (textured && up != positive)) continue;
        if (i + 2 < count) {
            int next = area_of(p[0], p[i + 1], p[i + 2]), at0 = area_of(p[0], p[i], p[i + 2]), at2 = area_of(p[i + 1], p[i + 2], p[i]);
            four = next && (next > 0) == up && (up ? at0 >= 0 && at2 >= 0 : at0 <= 0 && at2 <= 0);
        }
        uint32_t corners = 3 + four, order[4] = {i, i + 1, 0, i + 2}, r[30], *w = r;
        Point outline[4] = {p[0], p[i], p[i + 1], p[four ? i + 2 : 0]};
        *w++ = how->head | (four ? STRIP : 0);
        if (how->head & SCISSOR) { *w++ = how->scissor[0]; *w++ = how->scissor[1]; }
        if (textured) *w++ = how->texture;
        if (how->head & KEYED) *w++ = how->key;
        for (uint32_t n = 0; n < corners; ++n) w[n] = (uint32_t)p[order[n]].x | (uint32_t)p[order[n]].y << 16;
        w[0] |= how->state;
        w[1] |= how->function << 14 | (how->effects ? POINT_EFFECTS : 0);
        w += corners;
        if (how->effects) *w++ = how->effects;
        if (how->head & DEEP) { if (textured) w = put_plane(w, &how->depth); else for (uint32_t n = 0; n < corners; ++n) *w++ = how->depths[order[n]]; }
        if (how->head & COLORED) for (uint32_t n = 0; n < corners; ++n) *w++ = how->colors[order[n]];
        if (textured) for (int n = 0; n < 3; ++n) w = put_plane(w, &how->planes[n]);
        uint32_t words = (uint32_t)(w - r);
        if (list(words, outline, corners, up, inside(bounds(outline, corners), clip))) { emit(r, words); ++record_count; }
        i += four;
    }
}

static int nearest(float v) { return (int)(v * 16.0f + 0.5f); }     // v is not negative

static bool try_polygon(const GpuState *s, const GpuCorner *c, uint32_t count) {        // false: too steep or too deep for one record
    Point p[GPU_CORNERS];
    uint32_t depths[GPU_CORNERS], colors[GPU_CORNERS];
    Look how = {.head = c[0].rgb & 0xffffff, .function = s->depth_function, .depths = depths, .colors = colors};
    for (uint32_t i = 0; i < count; ++i) {
        p[i] = (Point){nearest(c[i].x), nearest(c[i].y)};
        depths[i] = c[i].z >= 1 ? 0xffffff00 : c[i].z <= 0 ? 0 : (uint32_t)(c[i].z * 4294966784.0f);
        colors[i] = s->fog ? c[i].rgb : c[i].rgb & 0xffffff;
        if (colors[i] != colors[0] || colors[i] >> 24) how.head |= COLORED;
    }
    how.state = (s->color_write ? COLOR_WRITE : 0) | (s->depth_test ? DEPTH_TEST : 0) | (s->depth_test && s->depth_write ? DEPTH_WRITE : 0);
    if (s->depth_test) how.head |= DEEP;
    if (s->blend) how.effects = (uint32_t)s->opacity << 24 | (uint32_t)s->blend << 29;
    if (s->fog && how.head & COLORED) how.effects = (how.effects ? how.effects : 16u << 24) | (s->fog & 0xffffff);
    if (!everything(s->clip)) {
        if (s->clip[0] >= s->clip[2] || s->clip[1] >= s->clip[3]) return true;
        how.head |= SCISSOR;
        how.scissor[0] = (uint32_t)s->clip[0] | (uint32_t)s->clip[1] << 16;
        how.scissor[1] = (uint32_t)s->clip[2] | (uint32_t)s->clip[3] << 16;
    }
    if (!s->texture) { fan(p, count, true, &how, s->clip); return true; }

    // The planes come from the largest triangle of the fan, the best conditioned one.
    uint32_t best = 0;
    int area = 0;
    for (uint32_t i = 1; i + 1 < count; ++i) {
        int size = area_of(p[0], p[i], p[i + 1]);
        if (__builtin_abs(size) > __builtin_abs(area)) { area = size; best = i; }
    }
    if (!area) return true;
    Texture *t = &textures[s->texture];
    float width = (float)(1 << t->log_w), height = (float)(1 << t->log_h), peak = 0, u[GPU_CORNERS], v[GPU_CORNERS], q[GPU_CORNERS];
    float low_u = 1e30f, high_u = -1e30f, low_v = 1e30f, high_v = -1e30f;
    for (uint32_t i = 0; i < count; ++i) {
        u[i] = c[i].s * width + 1.0f / 128;         // a pixel's center often lies on a texel's edge
        v[i] = c[i].t * height + 1.0f / 128;
        if (c[i].w_inverse > peak) peak = c[i].w_inverse;
        if (u[i] < low_u) low_u = u[i];
        if (u[i] > high_u) high_u = u[i];
        if (v[i] < low_v) low_v = v[i];
        if (v[i] > high_v) high_v = v[i];
    }
    float shift_u = 0, shift_v = 0;                 // whole repeats
    if (s->repeat_s) shift_u = __builtin_floorf((low_u + high_u) * 0.5f / width) * width;
    if (s->repeat_t) shift_v = __builtin_floorf((low_v + high_v) * 0.5f / height) * height;
    if (!(low_u - shift_u >= -8192 && high_u - shift_u <= 8192 && low_v - shift_v >= -8192 && high_v - shift_v <= 8192)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        float weight = c[i].w_inverse * (0.5f / peak);
        if (!(weight >= 0.0078125f)) return false;
        q[i] = weight * 2097152.0f;
        u[i] = (u[i] - shift_u) * weight * 2048.0f;
        v[i] = (v[i] - shift_v) * weight * 2048.0f;
    }
    uint32_t k = best + 1;
    Point e1 = {p[best].x - p[0].x, p[best].y - p[0].y}, e2 = {p[k].x - p[0].x, p[k].y - p[0].y};
    if (!plane_through(&how.planes[0], q16(q[0]), q16(q[best]), q16(q[k]), e1, e2, area) || !plane_through(&how.planes[1], q16(u[0]), q16(u[best]), q16(u[k]), e1, e2, area) ||
        !plane_through(&how.planes[2], q16(v[0]), q16(v[best]), q16(v[k]), e1, e2, area) ||
        !plane_through(&how.depth, (int64_t)depths[0] * 256, (int64_t)depths[best] * 256, (int64_t)depths[k] * 256, e1, e2, area)) return false;
    how.depth.value = depths[0];
    // Seen almost edge-on, the plane can be far off at the other corners. The GPU faults where q is outside 1/256 to 1.
    float along = step_of(how.planes[0].dx) * 0.0625f, down = step_of(how.planes[0].dy) * 0.0625f;
    for (uint32_t i = 1; i < count; ++i) {
        float at = q[0] + along * (float)(p[i].x - p[0].x) + down * (float)(p[i].y - p[0].y);
        if (at < 8200.0f || at > 2097000.0f) return false;
    }
    how.head |= TEXTURED;
    how.texture = t->at >> 2 | (uint32_t)t->log_w << 21 | (uint32_t)t->log_h << 25 | (uint32_t)s->repeat_s << 29 | (uint32_t)s->repeat_t << 30;
    if (t->hole >= 0 || !t->log_w) { how.head |= KEYED; how.key = KEY | pitch_of(t) / 4 << 16; }
    if (t->hole >= 0) how.state |= LEAVE_KEY;
    t->pass = pass_number;
    fan(p, count, area > 0, &how, s->clip);
    return true;
}

// The corner at the part `at` of the way from a to b. On the screen 1/w and what is divided by w change evenly.
static GpuCorner between(const GpuCorner *a, const GpuCorner *b, float at) {
    GpuCorner c = {a->x + (b->x - a->x) * at, a->y + (b->y - a->y) * at, a->z + (b->z - a->z) * at, a->w_inverse + (b->w_inverse - a->w_inverse) * at, 0, 0, 0};
    c.s = (a->s * a->w_inverse + (b->s * b->w_inverse - a->s * a->w_inverse) * at) / c.w_inverse;
    c.t = (a->t * a->w_inverse + (b->t * b->w_inverse - a->t * a->w_inverse) * at) / c.w_inverse;
    for (int k = 0; k < 32; k += 8) {
        float x = (float)(a->rgb >> k & 255), y = (float)(b->rgb >> k & 255);
        c.rgb |= (uint32_t)(x + (y - x) * at + 0.5f) << k;
    }
    return c;
}
static void draw(const GpuState *s, const GpuCorner *c, uint32_t count, int depth) {
    Texture *t = &textures[s->texture];
    if (s->texture && t->negative != s->negative) { // it is sent again, and what waits is drawn with it as it was
        if (t->pass == pass_number) gpu_flush();
        keep(t);
        t->at = 0;
        t->negative = s->negative;
    }
    room(MOST_TRIANGLES * 30, MOST_TRIANGLES * TILES);
    if (s->texture) gpu_texture_use(s->texture, t->limit);            // still there after a flush
    if (try_polygon(s, c, count)) return;
    if (depth == 4 || count > GPU_CORNERS - 2) {    // a sliver: each triangle alone
        bool all = count > 3;
        for (uint32_t i = 1; all && i + 1 < count; ++i) { GpuCorner part[3] = {c[0], c[i], c[i + 1]}; room(MOST_TRIANGLES * 30, MOST_TRIANGLES * TILES); if (!try_polygon(s, part, 3)) ++gpu_stats.dropped; }
        if (!all) ++gpu_stats.dropped;
        return;
    }
    // Two halves: near and far, or if all is equally far, across the longest side of the texture.
    float low = c[0].w_inverse, high = low, value[GPU_CORNERS], middle;
    for (uint32_t i = 1; i < count; ++i) { if (c[i].w_inverse < low) low = c[i].w_inverse; if (c[i].w_inverse > high) high = c[i].w_inverse; }
    if (high > low * 1.5f) { for (uint32_t i = 0; i < count; ++i) value[i] = c[i].w_inverse; middle = __builtin_sqrtf(low * high); }
    else {
        float s0 = c[0].s, s1 = s0, t0 = c[0].t, t1 = t0;
        for (uint32_t i = 1; i < count; ++i) { if (c[i].s < s0) s0 = c[i].s; if (c[i].s > s1) s1 = c[i].s; if (c[i].t < t0) t0 = c[i].t; if (c[i].t > t1) t1 = c[i].t; }
        bool wide = s1 - s0 > t1 - t0;
        for (uint32_t i = 0; i < count; ++i) value[i] = (wide ? c[i].s : c[i].t) * c[i].w_inverse;
        middle = 0;                                 // the line where s is the middle: s/w - middle/w is 0
        for (uint32_t i = 0; i < count; ++i) value[i] -= (wide ? s0 + s1 : t0 + t1) * 0.5f * c[i].w_inverse;
    }
    GpuCorner half[2][GPU_CORNERS];
    uint32_t n[2] = {0, 0};
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t next = i + 1 == count ? 0 : i + 1;
        bool a = value[i] >= middle, b = value[next] >= middle;
        half[a][n[a]++] = c[i];
        if (a != b) {
            GpuCorner x = between(&c[i], &c[next], (middle - value[i]) / (value[next] - value[i]));
            half[0][n[0]++] = x;
            half[1][n[1]++] = x;
        }
    }
    for (int k = 0; k < 2; ++k) if (n[k] >= 3) draw(s, half[k], n[k], depth + 1);
}
void gpu_polygon(const GpuState *s, const GpuCorner *c, uint32_t count) {
    if (count < 3 || (!s->color_write && !(s->depth_test && s->depth_write)) || (s->blend && s->blend != BLEND_DARKEN && !s->opacity)) return;
    for (uint32_t i = 0; i < count; ++i) {          // numbers that are none, or that no record can hold
        const GpuCorner *k = &c[i];
        if (!(k->x > -1000 && k->x < 1000 && k->y > -1000 && k->y < 1000 && k->z > -1e9f && k->z < 1e9f && k->w_inverse > -1e30f && k->w_inverse < 1e30f && k->s > -1e9f && k->s < 1e9f && k->t > -1e9f && k->t < 1e9f)) return;
    }
    begin();
    ++gpu_stats.polygons;
    draw(s, c, count, 0);
}
