// test_blend MAP PACK OUT: draws one place with see-through things added, as described in tools/tests/test_pc_blend.py.
// OUT<n> gets graphics memory and the address of the pass, for tools/picture.py.
#include "check.h"
#include "../../src/core/assets.h"
#include "../../src/core/brushes.h"
#include "../../src/core/mix.h"
#include "../../src/core/trace.h"
#include "../../src/platform/plat.h"
#include "../../src/platform/plat_pc.h"
#include "../../src/render/draw.h"
#include "../../src/render/records.h"
#include "../../src/render/sprite.h"
#include "../../src/render/surfcache.h"
#include <math.h>
#include <string.h>

static HlMap map;
static const char *out;
static int shots;
static float eye[3], angles[3], ahead[3];

static void shot(void) {
    for (int again = 0; again < 40; ++again) {      // until every surface is there
        surf_begin_frame(1 << 20);
        rec_begin(0);
        draw_map(&map, eye, angles, 90);
        CHECK_EQ(frame_stats.dropped, 0);
        CHECK_EQ(surf_flush(), 0);
        if (!surf_stats.made && !surf_stats.late && !surf_stats.waiting) break;
    }
    rec_prepare();
    CHECK_EQ(rec_upload(0), 0);
    CHECK_EQ(rec_submit(), 0);
    char name[300];
    snprintf(name, sizeof name, "%s%d", out, shots++);
    FILE *f = fopen(name, "wb");
    CHECK(f);
    fwrite(pc_vram, 1, sizeof pc_vram, f);
    fwrite(&pc_pass, 1, 4, f);
    fclose(f);
}

static void with_sprite(const char *name, int mix, int amount, uint32_t rgb, float far) {
    Sprite *s = &sprites_shown[sprite_count++];
    *s = (Sprite){.sprite = sprite_find(name), .scale = 1, .mix = (uint8_t)mix, .amount = (uint8_t)amount, .rgb = rgb};
    CHECK(s->sprite >= 0);
    for (int k = 0; k < 3; ++k) s->origin[k] = eye[k] + ahead[k] * far;
}
static void sprite_shot(const char *name, int mix, int amount, uint32_t rgb) {
    with_sprite(name, mix, amount, rgb, 60);
    shot();
    sprite_count = 0;
}

// Before a wide face of a brush model, looking at it, with nothing between.
static int find_brush(float before) {
    for (int i = 0; i < brush_count; ++i) {
        const HlSubmodel *m = &map.submodels[brushes[i].model];
        if (!(brushes[i].flags & BRUSH_DRAWN)) continue;
        for (int n = 0; n < m->faces; ++n) {
            const HlFace *f = &map.faces[m->first_face + n];
            const HlPlane *plane = &map.planes[f->plane];
            float middle[3] = {0, 0, 0}, way = f->side ? -1 : 1, size = 0;
            if (f->light_ofs == NO_LIGHT || f->flags || fabsf(plane->normal[2]) > 0.1f) continue;
            for (int k = 0; k < f->nverts; ++k) for (int a = 0; a < 3; ++a) middle[a] += map.verts[map.face_verts[f->first_vert + k]].p[a] / (float)f->nverts;
            for (int a = 0; a < 3; ++a) size += fabsf(map.verts[map.face_verts[f->first_vert]].p[a] - middle[a]);
            if (size < 60) continue;
            for (int a = 0; a < 3; ++a) { ahead[a] = -plane->normal[a] * way; middle[a] += brushes[i].origin[a]; eye[a] = middle[a] - ahead[a] * before; }
            angles[0] = angles[2] = 0;
            angles[1] = atan2f(ahead[1], ahead[0]) * 57.29578f;
            float past[3] = {middle[0] + ahead[0] * 80, middle[1] + ahead[1] * 80, middle[2] + ahead[2] * 80};
            if (map.leafs[trace_leaf(eye)].contents != -1 || map.leafs[trace_leaf(past)].contents != -1) continue;
            Trace t;
            trace_move(eye, past, HULL_POINT, -2, &t);          // brushes may stand between, the world must not
            float gone = 0;
            for (int a = 0; a < 3; ++a) gone += (t.end[a] - eye[a]) * ahead[a];
            if (gone < before - 2) continue;
            return i;
        }
    }
    return -1;
}

int main(int argc, char **argv) {
    CHECK(argc == 4);
    out = argv[3];
    CHECK_EQ(map_load(argv[1], &map), PKG_OK);
    uint32_t bytes;
    CHECK_EQ(plat_file_size(argv[2], &bytes), 0);
    uint8_t *pack = malloc(bytes);
    CHECK_EQ(plat_file_read(argv[2], pack, 0, bytes), 0);
    asset_pack = pack;
    brushes_load(&map);
    CHECK(world_init(&map) && surf_init(&map));
    trace_init(&map);
    int glass = find_brush(80);
    CHECK(glass >= 0);
    HlBrush kept = brushes[glass];
    int count = brush_count;
    brushes[0] = kept;                              // it alone
    brush_count = 0;
    sprites_new_map();
    shot();                                                         // 0: the place alone
    sprite_shot("sprites/holes.spr", MIX_SOLID, 255, 0xffffff);     // 1
    sprite_shot("sprites/holes.spr", MIX_OVER, 128, 0xffffff);      // 2
    sprite_shot("sprites/alpha.spr", MIX_OVER, 255, 0x204060);      // 3
    sprite_shot("sprites/alpha.spr", MIX_OVER, 100, 0xffffff);      // 4
    sprite_shot("sprites/alpha.spr", MIX_ADD, 255, 0x204060);       // 5
    sprite_shot("sprites/added.spr", MIX_ADD, 255, 0xffffff);       // 6
    sprite_shot("sprites/added.spr", MIX_ADD, 90, 0x60c0ff);        // 7
    // 8: a beam across, that gets weaker towards its end.
    float right[3], up[3], f[3];
    world_axes(angles, f, right, up);
    Streak *s = &streaks[streak_count++];
    *s = (Streak){.width = 12, .tb = 1, .sprite = sprite_find("sprites/added.spr"), .mix = MIX_ADD, .amount = {255, 0}, .rgb = 0xffffff};
    for (int k = 0; k < 3; ++k) { s->a[k] = eye[k] + f[k] * 60 - right[k] * 40; s->b[k] = eye[k] + f[k] * 60 + right[k] * 40; }
    shot();
    streak_count = 0;
    brush_count = 1;
    brushes[0].flags |= BRUSH_DRAWN;
    brushes[0].mix = MIX_OVER; brushes[0].amount = 255;
    shot();                                                         // 9: a brush at full strength
    brushes[0].amount = 128;
    shot();                                                         // 10
    brushes[0].mix = MIX_ADD; brushes[0].amount = 100;
    shot();                                                         // 11
    brushes[0].mix = MIX_OVER; brushes[0].amount = 128;
    with_sprite("sprites/added.spr", MIX_ADD, 255, 0xffffff, 130);  // 12: light behind it
    shot();
    brush_count = 0;
    shot();                                                         // 13: that light alone
    sprite_count = 0;
    brush_count = 1;
    brushes[0].flags |= BRUSH_FLAT;
    brushes[0].color = 0x2040c0;
    brushes[0].mix = MIX_OVER; brushes[0].amount = 80;
    shot();                                                         // 14: one color
    (void)count;
    return 0;
}
