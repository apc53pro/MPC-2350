// test_grazing MAP FRAMES: eyes 1/32 unit above floors and ledges. The GPU faults if a covered pixel's q is outside
// [1/256, 1], so every textured pixel of every triangle is checked.
#include "check.h"
#include "../../src/core/brushes.h"
#include "../../src/core/trace.h"
#include "../../src/render/draw.h"
#include "../../src/render/records.h"
#include "../../src/render/surfcache.h"
#include "rec_view.h"
#include <string.h>

static HlMap map;
static uint32_t seed = 1;
static uint32_t next(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static float between(float a, float b) { return a + (b - a) * (float)(next() >> 8) / 16777216.0f; }

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CHECK_EQ(map_load(argv[1], &map), PKG_OK);
    brushes_load(&map);
    CHECK(world_init(&map) && surf_init(&map));
    trace_init(&map);
    int bad_frames = 0;
    for (int frame = 0; frame < atoi(argv[2]);) {
        const HlFace *f = &map.faces[next() % map.count[SEC_FACES]];
        if (f->flags || f->side || map.planes[f->plane].normal[2] < 0.99f) continue;
        const float *a = map.verts[map.face_verts[f->first_vert]].p;
        const float *b = map.verts[map.face_verts[f->first_vert + f->nverts / 2]].p;
        float eye[3] = {(a[0] + b[0]) / 2 + between(-150, 150), (a[1] + b[1]) / 2 + between(-150, 150), a[2] + 0.03125f};
        float angles[3] = {between(-20, 20), between(0, 360), 0};
        if (map.leafs[trace_leaf(eye)].contents == -2) continue;
        ++frame;
        rec_begin(0);
        surf_begin_frame(96 * 1024);
        draw_map(&map, eye, angles, 90);
        int bad = 0;
        uint32_t words;
        const uint32_t *r = rec_records(&words);
        for (uint32_t i = 0; i < words;) {
            RecView view = rec_view(r + i);
            i += view.words;
            for (int n = 0; n < view.triangles && view.t[0].textured; ++n) {
                const RecTriangle *t = &view.t[n];
                for (int y = t->top; y < t->bottom; ++y) for (int x = t->left; x < t->right; ++x) {
                    double q = rec_at(t, t->q, x * 16 + 8, y * 16 + 8);
                    bad |= rec_covers_pixel(t, x, y) && (q < 1.0 / 256 || q > 1);
                }
            }
        }
        bad_frames += bad;
        CHECK_EQ(surf_flush(), 0);
    }
    if (bad_frames) printf("%d frames would fault the GPU\n", bad_frames);
    return bad_frames != 0;
}
