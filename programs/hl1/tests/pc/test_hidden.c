// test_hidden MAP VIEWS: skipping hidden surfaces must not change the picture. Draws every view both ways with the
// GPU's edge and depth rules and compares the depth of each pixel.
#include "check.h"
#include "../../src/core/brushes.h"
#include "../../src/core/trace.h"
#include "../../src/render/draw.h"
#include "../../src/render/records.h"
#include "../../src/render/surfcache.h"
#include "rec_view.h"

static HlMap map;
static uint32_t seed = 5;
static uint32_t next(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float between(float a, float b) { return a + (b - a) * (float)(next() >> 8) / 16777216.0f; }
static float depth[2][480][640];
static RecView views[POOL_WORDS / 8];
static int view_at[POOL_WORDS];                 // the record that starts at each word

static void rasterize(float out[480][640]) {
    static uint32_t refs[MAX_REFS];
    for (int y = 0; y < 480; ++y) for (int x = 0; x < 640; ++x) out[y][x] = 1e9f;
    uint32_t words;
    const uint32_t *r = rec_records(&words);
    int count = 0;
    for (uint32_t at = 0; at < words; at += views[count++].words) {
        views[count] = rec_view(r + at);
        view_at[at] = count;
    }
    for (int tile = 0; tile < 300; ++tile) {
        int n = rec_tile_refs(tile, refs, MAX_REFS), tx = tile % 20 * 32, ty = tile / 20 * 32;
        for (int k = 0; k < n; ++k) for (int m = 0; m < views[view_at[refs[k]]].triangles; ++m) {
            const RecTriangle *t = &views[view_at[refs[k]]].t[m];
            for (int y = t->top > ty ? t->top : ty; y < t->bottom && y < ty + 32; ++y)
                for (int x = t->left > tx ? t->left : tx; x < t->right && x < tx + 32; ++x) {
                    float z = (float)rec_at(t, t->depth, x * 16 + 8, y * 16 + 8);
                    if (rec_covers_pixel(t, x, y) && z < out[y][x]) out[y][x] = z;
                }
        }
    }
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CHECK_EQ(map_load(argv[1], &map), PKG_OK);
    brushes_load(&map);
    CHECK(world_init(&map) && surf_init(&map));
    trace_init(&map);
    int full[2] = {0, 0};
    long all = 0, drawn = 0, holes = 0, farther = 0;
    for (int view = 0; view < atoi(argv[2]);) {
        const HlFace *f = &map.faces[next() % map.count[SEC_FACES]];
        const float *a = map.verts[map.face_verts[f->first_vert]].p;
        float eye[3] = {a[0] + between(-100, 100), a[1] + between(-100, 100), a[2] + between(-60, 60)};
        float angles[3] = {between(-20, 20), between(0, 360), 0};
        if (map.leafs[trace_leaf(eye)].contents == -2) continue;
        ++view;
        int before = full[0] + full[1];
        for (int way = 0; way < 2; ++way) {
            draw_hidden = way;
            rec_begin(0);
            surf_begin_frame(48 * 1024);
            draw_map(&map, eye, angles, 90);
            full[way] += frame_stats.dropped != 0;
            *(way ? &all : &drawn) += frame_stats.triangles;
            rasterize(depth[way]);
            CHECK_EQ(surf_flush(), 0);
        }
        if (full[0] + full[1] != before) continue;      // too much for one frame: nothing to compare
        for (int y = 0; y < 480; ++y) for (int x = 0; x < 640; ++x) {
            if (depth[0][y][x] > 1e8f && depth[1][y][x] < 1e8f) ++holes;
            // Distance is 4 / (1 - depth). Rounding may let a touching surface win by a hair.
            else if (depth[1][y][x] < 1e8f && 1 - depth[1][y][x] > (1 - depth[0][y][x]) * 1.02f) ++farther;
        }
    }
    if (getenv("SHOW")) printf("triangles %ld of %ld, holes %ld, farther %ld, views too full %d of %d\n", drawn, all, holes, farther, full[0], full[1]);
    CHECK_EQ(holes, 0);
    CHECK_EQ(farther, 0);
    CHECK(drawn < all);
    CHECK(full[0] <= full[1] && full[1] * 20 <= atoi(argv[2]));
    return 0;
}
