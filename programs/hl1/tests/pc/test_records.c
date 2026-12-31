// test_records CASE: records against the MPC-2350 draw SDK and a brute-force tile check.
#include "check.h"
#include "../../src/render/records.h"
#include <math.h>
#include <string.h>

int narm_gpu_submit(unsigned command, const unsigned *args, unsigned words) { (void)command; (void)args; (void)words; abort(); }
int narm_gpu_frame_ready(void) { abort(); }
int narm_gpu_try_present(unsigned target, unsigned token) { (void)target; (void)token; abort(); }
#include "rec_view.h"
#include "sdk_host.h"

static uint32_t seed = 7;
static float random_between(float a, float b) {
    seed = seed * 1664525u + 1013904223u;
    return a + (b - a) * (float)(seed >> 8) / 16777216.0f;
}

static void random_triangle(ScreenVert v[3], float size) {
    float x = random_between(0, 640), y = random_between(0, 480);
    for (int i = 0; i < 3; ++i) {
        v[i].x = fminf(640, fmaxf(0, x + random_between(-size, size)));
        v[i].y = fminf(480, fmaxf(0, y + random_between(-size, size)));
        // Powers of two: the SDK multiplies by the weight and divides again, which is then exact.
        v[i].inv_w = ldexpf(1, -5 - (int)random_between(0, 5));
        v[i].z = 1 - 4 * v[i].inv_w;
        v[i].s = random_between(1, 250);
        v[i].t = random_between(1, 120);
    }
}

static void same_bytes(int blended) {
    static const float sizes[] = {3, 30, 300, 700};
    int compared = 0, slivers = 0;
    for (int i = 0; i < 40000; ++i) {
        ScreenVert v[3];
        random_triangle(v, sizes[i & 3]);
        uint32_t colors[3] = {seed & 0xffffff, seed * 31 & 0xffffff, seed * 77 & 0xffffff};
        int textured = i % 3 != 0, gouraud = i % 5 == 0, repeat = i % 7 == 0 ? 3 : 0;
        GpuTexture tex = {.base = 0x300000, .width = 256, .height = 128, .pitch = 512, .repeat = (uint8_t)repeat,
                          .keyed = i % 11 == 0, .s_scale = 1, .t_scale = 1, .s_max = 256, .t_max = 128};
        if (blended) {
            static const uint32_t blends[] = {0, BLEND_OVER | 7 << 24, BLEND_ADD | 16 << 24, BLEND_DARKEN, BLEND_OVER | 3 << 24 | BLEND_KEEPS_DEPTH};
            sdk_blend = blends[i % 5 ? (i >> 3) % 5 : 3];
            // Amounts of the added color are for textures with corner colors.
            if (textured && gouraud && sdk_blend == blends[3]) for (int k = (sdk_blend |= 0xffffff, 0); k < 3; ++k) colors[k] |= (seed >> k * 3 & 255) << 24;
        }
        rec_begin(0);
        rec_blend(blended ? sdk_blend : 0);
        int mine = rec_polygon(v, 3, textured ? &tex : NULL, gouraud ? 0xffffff : 0x123456, gouraud ? colors : NULL);
        uint32_t fallbacks = gdExactFallbacks, words;
        const uint32_t *theirs = sdk_triangle(v, textured ? &tex : NULL, gouraud ? 0xffffff : 0x123456, gouraud ? colors : NULL), *r = rec_records(&words);
        if (mine && theirs && !frame_stats.triangles) {     // the SDK also keeps triangles between pixel centers
            RecView view = rec_view(theirs);
            for (int y = view.t[0].top; y < view.t[0].bottom; ++y) for (int x = view.t[0].left; x < view.t[0].right; ++x)
                CHECK(!rec_covers_pixel(&view.t[0], x, y));
            continue;
        }
        CHECK_EQ(mine && frame_stats.triangles, theirs != NULL);
        if (!theirs) continue;
        if (gouraud && colors[0] == colors[1] && colors[1] == colors[2]) continue;
        slivers += gdExactFallbacks != fallbacks;
        CHECK_EQ(words, gdRecordAt[0] >> 24);
        for (uint32_t w = 0; w < words; ++w) if (r[w] != theirs[w]) {
            printf("triangle %d word %d: %08x, the SDK has %08x\n", i, w, r[w], theirs[w]);
            exit(1);
        }
        ++compared;
    }
    rec_blend(0);
    CHECK(compared > 30000 && slivers);
}

// Boxes, pictures and letters, against the GPU's description of their records.
static void flat_ones(void) {
    uint32_t words;
    for (int on = 0; on < 2; ++on) {
        rec_begin(0);
        rec_blend(on ? BLEND_OVER | 9 << 24 : 0);
        rec_box(10, 20, 30, 40, 0x123456);
        const uint32_t *r = rec_records(&words);
        CHECK_EQ(words, 3 + (uint32_t)on);
        CHECK_EQ(r[2], (40 << 4 | 60 << 20 | (on ? 0x80000000u : 0)));
        if (on) CHECK_EQ(r[3], 0x29000000);
        rec_begin(0);
        rec_blend(on ? BLEND_OVER | 9 << 24 : 0);
        rec_image(10, 20, 30, 40, 5, 6, 0x8090a0);
        r = rec_records(&words);
        CHECK_EQ(words, 6 + (uint32_t)on);
        CHECK_EQ(r[0] & 0xffffff, 0x8090a0);
        CHECK_EQ(r[4], (10 << 4 | 20 << 20 | (on ? 0x80000000u : 0)));  // the second point, after the place in the picture
        CHECK_EQ(r[5], (40 << 4 | 60 << 20));
        if (on) CHECK_EQ(r[6], 0x29000000);
        uint32_t refs[8];
        CHECK_EQ(rec_tile_refs(0, refs, 8), 1);
    }
    rec_blend(0);
}

// Triangles and four-sided polygons: every tile with a covered pixel lists the record, and the record covers what the
// polygon's own triangles do.
static void tiles(void) {
    static uint8_t want[480][640], got[480][640];
    int strips = 0;
    for (int i = 0; i < 4000; ++i) {
        ScreenVert v[4];
        uint8_t needed[300] = {0};
        int corners = 3 + (i >> 1 & 1);
        random_triangle(v, i & 1 ? 500 : 60);
        if (corners == 4) {                             // across from corner 0, often enough outside it
            float along = random_between(0.1f, 1.5f), turn = random_between(0.1f, 0.9f);
            v[3] = v[2];
            v[3].x = fminf(640, fmaxf(0, v[0].x + ((v[2].x - v[1].x) * turn + v[2].x - v[0].x) * along));
            v[3].y = fminf(480, fmaxf(0, v[0].y + ((v[2].y - v[1].y) * turn + v[2].y - v[0].y) * along));
        }
        static const uint32_t shades[4] = {0xff, 0xff00, 0xff0000, 0xffff};
        const uint32_t *colors = i % 3 ? shades : NULL;
        uint32_t words;
        memset(want, 0, sizeof want); memset(got, 0, sizeof got);
        for (int k = 1; k + 1 < corners; ++k) {
            ScreenVert one[3] = {v[0], v[k], v[k + 1]};
            rec_begin(0);
            rec_polygon(one, 3, NULL, 0xffffff, colors);
            const uint32_t *r = rec_records(&words);
            if (!words) continue;
            RecView view = rec_view(r);
            for (int y = view.t[0].top; y < view.t[0].bottom; ++y) for (int x = view.t[0].left; x < view.t[0].right; ++x)
                want[y][x] = (uint8_t)(want[y][x] + rec_covers_pixel(&view.t[0], x, y));
        }
        rec_begin(0);
        rec_polygon(v, corners, NULL, 0xffffff, colors);
        const uint32_t *r = rec_records(&words);
        for (uint32_t at = 0; at < words;) {
            RecView view = rec_view(r + at);
            memset(needed, 0, sizeof needed);
            strips += view.triangles == 2;
            for (int n = 0; n < view.triangles; ++n) {
                const RecTriangle *t = &view.t[n];
                for (int y = t->top; y < t->bottom; ++y) for (int x = t->left; x < t->right; ++x) if (rec_covers_pixel(t, x, y)) {
                    needed[y / 32 * 20 + x / 32] = 1;
                    ++got[y][x];
                }
            }
            uint32_t refs[8];
            for (int t = 0; t < 300; ++t) {
                int listed = 0, count = rec_tile_refs(t, refs, 8);
                for (int k = 0; k < count; ++k) listed += refs[k] == at;
                CHECK(listed <= 1);
                CHECK(listed >= needed[t]);
            }
            at += view.words;
        }
        CHECK(!memcmp(want, got, sizeof want));
    }
    CHECK(strips > 500);
}

static float across(float x, float y, float gx, float gy) {
    return (100 + (x - 320) * 0.2f) * 0.05f / (0.05f + (x - 320) * gx + (y - 240) * gy);
}

// A polygon's triangles must agree where they meet, and match its corners.
static void polygon(void) {
    for (int n = 0; n < 2000; ++n) {
        ScreenVert v[8];
        float gx = random_between(-1e-4f, 1e-4f), gy = random_between(-1e-4f, 1e-4f);
        for (int i = 0; i < 8; ++i) {
            float a = i * 0.785398f;
            v[i].x = 320 + 250 * cosf(a); v[i].y = 240 + 200 * sinf(a);
            v[i].inv_w = 0.05f + (v[i].x - 320) * gx + (v[i].y - 240) * gy;
            v[i].z = 1 - 4 * v[i].inv_w;
            v[i].s = across(v[i].x, v[i].y, gx, gy);
            v[i].t = (60 + (v[i].y - 240) * 0.2f) * 0.05f / v[i].inv_w;
        }
        GpuTexture tex = {.base = 0x300000, .width = 1024, .height = 1024, .pitch = 2048, .s_scale = 1, .t_scale = 1,
                          .s_max = 1024, .t_max = 1024};
        rec_begin(0);
        CHECK(rec_polygon(v, 8, &tex, 0xffffff, NULL));
        CHECK_EQ(frame_stats.triangles, 6);
        uint32_t words;
        for (int t = 0; t < 6; ++t) {
            RecView view = rec_view(rec_records(&words) + t / 2 * 18);
            CHECK_EQ(words, 3 * 18);                    // two triangles each
            const RecTriangle *r = &view.t[t & 1];
            for (int c = 0; c < 3; ++c) {
                double s = rec_at(r, r->u, r->x[c], r->y[c]) / rec_at(r, r->q, r->x[c], r->y[c]), best = 1e9;
                for (int i = 0; i < 8; ++i) if (fabs(v[i].x * 16 - r->x[c]) <= 0.51 && fabs(v[i].y * 16 - r->y[c]) <= 0.51)
{
                    // Corners snap to 1/16 pixel, so allow what the texture moves in that distance.
                    float x = v[i].x, y = v[i].y, h = 1 / 16.0f;
                    best = fabs(s - v[i].s) - fabsf(across(x + h, y, gx, gy) - across(x - h, y, gx, gy)) -
                           fabsf(across(x, y + h, gx, gy) - across(x, y - h, gx, gy));
                }
                CHECK(best < 0.02);
            }
        }
    }
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    if (!strcmp(argv[1], "same-bytes")) same_bytes(0);
    else if (!strcmp(argv[1], "blended")) { same_bytes(1); flat_ones(); }
    else if (!strcmp(argv[1], "tiles")) tiles();
    else if (!strcmp(argv[1], "polygon")) polygon();
    else if (!strcmp(argv[1], "full")) {
        ScreenVert v[3] = {{.x = 1, .y = 1, .inv_w = 1}, {.x = 20, .y = 1, .inv_w = 1}, {.x = 1, .y = 20, .inv_w = 1}};
        rec_begin(0);
        static const uint32_t shades[3] = {0xff, 0xff00, 0xff0000};
        uint32_t fit = 0, words;
        while (rec_polygon(v, 3, NULL, 0, shades)) ++fit;
        CHECK_EQ(frame_stats.triangles, fit);
        CHECK_EQ(frame_stats.dropped, 1);
        rec_records(&words);
        CHECK(words <= POOL_WORDS - MAX_SPRITES * SPRITE_WORDS && words + 16 > POOL_WORDS - MAX_SPRITES * SPRITE_WORDS);
        ScreenVert big[3] = {{.x = 0, .y = 0, .inv_w = 1}, {.x = 640, .y = 0, .inv_w = 1}, {.x = 0, .y = 480, .inv_w = 1}};
        rec_begin(0);
        for (int i = 0; i < 400; ++i) rec_polygon(big, 3, NULL, 0, NULL);
        CHECK(frame_stats.dropped > 0 && frame_stats.triangles + frame_stats.dropped == 400);
        rec_prepare();
        CHECK(frame_stats.refs <= MAX_REFS);
    } else return 2;
    return 0;
}
