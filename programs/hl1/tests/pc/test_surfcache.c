// test_surfcache CASE MAP
#include "check.h"
#include "../../src/core/arena.h"
#include "../../src/core/brushes.h"
#include "../../src/platform/plat_pc.h"
#include "../../src/render/surfcache.h"
#include "../../src/core/assets.h"
#include "../../src/render/decals.h"
#include <string.h>

static HlMap map;

static uint32_t checksum(const GpuTexture *t) {
    uint32_t sum = 0;
    for (int i = 0; i < t->pitch * (int)t->t_max; ++i) sum = sum * 31 + pc_vram[t->base + i];
    return sum;
}

// One decal, 16 x 16, black and fully covering.
static void make_pack(void) {
    static uint32_t pack[128];
    char *text = (char *)&pack[8];
    memcpy(pack, "HLPK", 4);
    pack[1] = 1; pack[2] = 32; pack[3] = 48; pack[4] = 8 + 28 + 128;
    strcpy(text, "decals.bin");
    uint32_t *d = &pack[12];
    memcpy(d, "HLDC", 4);
    d[1] = 1;
    memcpy(&d[2], "{shot1", 7);
    ((uint16_t *)&d[6])[0] = ((uint16_t *)&d[6])[1] = 16;
    d[8] = 36;
    memset(&d[9], 0xff, 128);
    asset_pack = (const uint8_t *)pack;
}

// What the GPU may still be reading: the textures of the frame before.
static GpuTexture drawn[4096];
static int drawn_count, late_started;
static uint64_t early_bytes, late_bytes;
static void check_upload(uint32_t address, uint32_t bytes, int during_pass) {
    if (!during_pass) { late_started = 1; late_bytes += bytes; return; }
    CHECK(!late_started);               // behind one that waits, it would wait too
    early_bytes += bytes;
    for (int i = 0; i < drawn_count; ++i)
        CHECK(address >= drawn[i].base + drawn[i].pitch * (uint32_t)drawn[i].t_max || drawn[i].base >= address + bytes);
}

static uint32_t made(int face, int mip) {
    GpuTexture t;
    surf_begin_frame(1 << 20);
    CHECK(surf_get(face, mip, &t));
    CHECK_EQ(surf_flush(), 0);
    return checksum(&t);
}
// The middle of a face, a little in front of it.
static void before_face(int face, float away, float p[3]) {
    const HlFace *f = &map.faces[face];
    const HlPlane *plane = &map.planes[f->plane];
    p[0] = p[1] = p[2] = 0;
    for (int i = 0; i < f->nverts; ++i) for (int k = 0; k < 3; ++k) p[k] += map.verts[map.face_verts[f->first_vert + i]].p[k] / (float)f->nverts;
    for (int k = 0; k < 3; ++k) p[k] += plane->normal[k] * (f->side ? -away : away);
}

// The rules the GPU checks when a texture is set up.
static void check_texture(const GpuTexture *t) {
    CHECK(t->width >= 1 && t->width <= 1024 && !(t->width & (t->width - 1)));
    CHECK(t->height >= 1 && t->height <= 1024 && !(t->height & (t->height - 1)));
    CHECK(!(t->base & 3) && !(t->pitch & 3) && t->pitch >= t->width * 2);
    CHECK(t->base >= VRAM_SURFACES && t->base + (uint32_t)t->pitch * t->height <= 0x800000);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CHECK_EQ(map_load(argv[2], &map), PKG_OK);
    brushes_load(&map);
    make_pack();
    CHECK(surf_init(&map));
    GpuTexture tex;
    if (!strcmp(argv[1], "bake")) {
        // White texture under four known samples: corners show the samples, the center their mean.
        static HlFace face;
        static uint16_t light[4] = {0xffff, 0x0000, 0x0000, 0xffff};
        static uint8_t texels[16 * 16 + 512];
        static HlTexture white = {.width = 16, .height = 16, .mips = 1, .palette_ofs = 0, .data_ofs = 512};
        static HlTexInfo info;
        memset(texels, 0xff, 512);
        face = (HlFace){.styles = {0, 255, 255, 255}, .light_w = 2, .light_h = 2};
        map.faces = &face; map.light = light; map.texture_data = texels; map.textures = &white; map.texinfo = &info;
        surf_begin_frame(65536);
        CHECK(surf_get(0, 0, &tex));
        CHECK_EQ(surf_flush(), 0);
        const uint16_t *p = (const uint16_t *)(pc_vram + tex.base);
        CHECK_EQ(p[0], 0xffff);
        int middle = p[8 * 16 + 8] >> 11, right = p[15] >> 11, last = p[255] >> 11;
        CHECK(middle >= 15 && middle <= 16);
        CHECK(right <= 2 && last >= 27);
        CHECK_EQ(p[8 * 16 + 8] & 31, middle);
        CHECK_EQ(surf_light_at(0, 0, 0), 0xffffff);
        CHECK_EQ(surf_light_at(0, 16, 0), 0);
        return 0;
    }
    int lit = 0, faces = (int)map.count[SEC_FACES];
    while (lit < faces && map.faces[lit].light_ofs == NO_LIGHT) ++lit;
    CHECK(lit < faces);
    if (!strcmp(argv[1], "rules")) {
        for (int i = 0; i < faces + 2 * (int)map.count[SEC_TEXTURES]; ++i) {
            surf_begin_frame(1 << 20);
            if (i < faces ? surf_get(i, i & 3, &tex) : surf_plain((i - faces) / 2, i & 1, &tex)) check_texture(&tex);
        }
    } else if (!strcmp(argv[1], "reuse")) {
        for (int pass = 0; pass < 2; ++pass) {
            surf_begin_frame(200000);
            CHECK(surf_get(lit, 1, &tex));
            CHECK((surf_stats.uploaded == 0) == pass);
            pc_uploaded = 0;
            CHECK_EQ(surf_flush(), 0);
            CHECK((pc_uploaded == 0) == pass);
        }
        surf_forget_all();
        surf_begin_frame(200000);
        CHECK(surf_get(lit, 1, &tex));
        CHECK(surf_stats.uploaded > 0);
    } else if (!strcmp(argv[1], "changes")) {
        // What is changed in place equals what is made anew.
        int lights = 0, marks = 0;
        for (int i = lit, tried = 0; i < faces && tried < 150; i += 7) {
            float p[3];
            int mip = i & 1;
            if (map.faces[i].light_ofs == NO_LIGHT || i >= map.submodels[0].faces || map.faces[i].flags) continue;
            ++tried;
            uint32_t plain = made(i, mip);
            before_face(i, 6, p);
            SurfSpot spot = {{p[0], p[1], p[2]}, 80, {255, 200, 150}, 0};
            surf_set_spots(&spot, 1);
            uint32_t changed = made(i, mip);
            int in_place = surf_stats.relit;
            CHECK_EQ(surf_stats.made, 0);
            surf_forget_all();
            CHECK_EQ(changed, made(i, mip));
            lights += changed != plain && in_place;
            surf_set_spots(&spot, 0);
            CHECK_EQ(made(i, mip), plain);
            before_face(i, 1, p);
            decal_add(decal_number("{SHOT1"), 0, p, 0);
            changed = made(i, mip);
            CHECK_EQ(surf_stats.made, 0);
            marks += changed != plain;
            surf_forget_all();
            CHECK_EQ(changed, made(i, mip));
        }
        CHECK(lights > 30 && marks > 30);
        // They are the same after a saved game.
        static Decal kept[MAX_DECALS];
        int count = decals_copy(kept);
        CHECK(count > 30);
        uint32_t before = made(kept[0].face, 0);
        CHECK(decals_init(&map));
        surf_forget_all();
        CHECK(made(kept[0].face, 0) != before);
        decals_put(kept, count);
        CHECK_EQ(made(kept[0].face, 0), before);
    } else if (!strcmp(argv[1], "flicker")) {
        // A light that is down for now is a darker tint, and nothing is made again.
        float now[64], most[64];
        ScreenVert v = {0};
        uint32_t tint = 0;
        for (int i = 0; i < 64; ++i) now[i] = most[i] = 1;
        surf_set_light(now, most);
        while (map.faces[lit].styles[0] != 0 || map.faces[lit].styles[1] != 255 || !surf_light_at(lit, 0, 0)) ++lit;
        CHECK(!surf_tint(lit, &v, 1, &tint));
        uint32_t normal = made(lit, 1);
        now[0] = 0;
        surf_set_light(now, most);
        CHECK_EQ(made(lit, 1), normal);
        CHECK_EQ(surf_stats.made + surf_stats.relit, 0);
        CHECK(surf_tint(lit, &v, 1, &tint));
        surf_set_light(most, most);
        for (uint32_t k = 0, light = surf_light_at(lit, 0, 0); k < 24; k += 8) CHECK_EQ(tint >> k & 255, light >> k & 255 ? 0 : 255);
    } else if (!strcmp(argv[1], "budget")) {
        surf_begin_frame(0);
        CHECK(!surf_get(lit, 0, &tex));
        CHECK_EQ(surf_stats.uploaded, 0);
        CHECK_EQ(surf_stats.late, 1);
        surf_begin_frame(200000);
        CHECK(surf_get(lit, 2, &tex));
        uint32_t base = tex.base;
        surf_begin_frame(0);            // no budget for the sharper mip: the one already there serves
        CHECK(surf_get(lit, 0, &tex));
        CHECK_EQ(tex.base, base);
        surf_begin_frame(40000);
        for (int i = 0; i < faces; ++i) surf_get(i, 0, &tex);
        CHECK(surf_stats.uploaded <= 40000 || surf_stats.made == 1);
    } else if (!strcmp(argv[1], "light")) {
        // Switching a style off makes again exactly the surfaces lit by it.
        float level[64];
        int count = (int)map.count[SEC_FACES], style = 0, lit = 0, users = 0, face = -1;
        static int uses[256];
        for (int i = 0; i < count; ++i) for (int k = 0; k < 4 && map.faces[i].light_ofs != NO_LIGHT; ++k) ++uses[map.faces[i].styles[k]];
        for (int i = 1; i < 64; ++i) if (uses[i] > uses[style] || !style) style = i;
        if (!uses[style]) return 0;             // a map without switched lights
        for (int i = 0; i < 64; ++i) level[i] = 1;
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = lit = users = 0; i < count && lit < 200; ++i) {
                int has = 0;
                if (map.faces[i].light_ofs == NO_LIGHT) continue;
                for (int k = 0; k < 4; ++k) has |= map.faces[i].styles[k] == style;
                if (!has && lit - users >= 60) continue;
                surf_begin_frame(1 << 20);
                if (!surf_get(i, 3, &tex)) continue;
                CHECK_EQ(surf_flush(), 0);
                ++lit;
                users += has;
                if (has) face = i;
                if (pass) CHECK_EQ(surf_stats.made, has);
            }
            level[style] = 0;
            surf_set_light(level, level);
        }
        CHECK(users > 0 && lit > users && face >= 0);
    } else if (!strcmp(argv[1], "overlap")) {
        // Frames that see `wide` surfaces, and `step` new ones each. Nothing the frame before uses may go out early.
        static const struct { int wide, step, frames, spot; } views[] = {{60, 6, 1500, 0}, {60, 6, 300, 1}, {700, 120, 300, 0}, {1500, 700, 60, 0}};
        static GpuTexture seen[4096];
        for (int v = 0; v < 4; ++v) {
            surf_begin_frame(0);
            CHECK_EQ(surf_flush(), 0);
            early_bytes = late_bytes = 0;
            drawn_count = 0;
            pc_on_upload = check_upload;
            for (int f = 0; f < views[v].frames; ++f) {
                int n = 0;
                surf_begin_frame(200000);
                if (views[v].spot) {
                    float p[3];
                    before_face((f * views[v].step + 20) % map.submodels[0].faces, 6, p);
                    SurfSpot spot = {{p[0], p[1], p[2]}, 200, {255, 200, 150}, 0};
                    surf_set_spots(&spot, 1);
                }
                for (int i = 0; i < views[v].wide; ++i)
                    if (surf_get((f * views[v].step + i) % faces, 0, &tex) && n < 4096) seen[n++] = tex;
                late_started = 0;
                CHECK_EQ(surf_flush(), 0);
                memcpy(drawn, seen, sizeof seen);
                drawn_count = n;
            }
            pc_on_upload = NULL;
            surf_set_spots(NULL, 0);
            CHECK(early_bytes > 0);
            if (v == 0) CHECK(early_bytes > late_bytes * 9);        // the ordinary case
            if (v == 1) CHECK(late_bytes > 0);                      // walls lit in place
        }
    } else if (!strcmp(argv[1], "eviction")) {
        // Fill the ring several times over. Whatever a frame uses must stay intact until its end.
        uint64_t total = 0;
        int next = 0;
        for (int f = 0; f < 400; ++f) {
            static GpuTexture used[4096];
            static uint32_t sums[4096];
            int n = 0;
            surf_begin_frame(120000);
            for (int i = 0; i < 60; ++i, next = (next + 1) % faces) {
                if (!surf_get(next, f & 1, &tex)) continue;
                CHECK(tex.base >= VRAM_SURFACES && tex.base + tex.pitch * (int)tex.t_max <= VRAM_SURFACES_END);
                check_texture(&tex);
                used[n++] = tex;
            }
            for (int i = 0; i < n; ++i) for (int j = 0; j < i; ++j)
                CHECK(used[i].base >= used[j].base + used[j].pitch * (int)used[j].t_max ||
                      used[j].base >= used[i].base + used[i].pitch * (int)used[i].t_max);
            total += surf_stats.uploaded;
            CHECK_EQ(surf_flush(), 0);
            for (int i = 0; i < n; ++i) sums[i] = checksum(&used[i]);
            surf_begin_frame(0);
            for (int i = 0; i < n; ++i) CHECK_EQ(checksum(&used[i]), sums[i]);
        }
        CHECK(total > 3ull * (VRAM_SURFACES_END - VRAM_SURFACES));
        // More than the whole ring in one frame: refused, not overwritten.
        surf_begin_frame(0xffffffff);
        int got = 0;
        for (int i = 0; i < faces; ++i) got += surf_get(i, 0, &tex);
        CHECK(got < faces);
    } else return 2;
    return 0;
}
