#include "draw.h"
#include "records.h"
#include "figure.h"
#include "sprite.h"
#include "surfcache.h"
#include "../core/brushes.h"
#include "../platform/plat.h"

int draw_vertex_light;
int draw_hidden;                    // 1: also what nearer walls cover, for tests
DrawBox draw_boxes[MAX_BOXES];
int draw_box_count;
static const HlMap *map;

static uint32_t rgb_of(uint16_t c) {
    uint32_t r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16;
}

HL_HOT static void draw_visible(int face, const ScreenVert *v, int count, float nearest) {
    const HlFace *f = &map->faces[face];
    const HlTexInfo *info = &map->texinfo[f->texinfo];
    GpuTexture tex;
    if (!(f->flags & FACE_SKY)) {
        if (f->light_ofs == NO_LIGHT) {
            if (surf_plain((int)info->texture, 0, &tex) && rec_polygon(v, count, &tex, 0xffffff, 0)) return;
            // Too many repeats for the GPU's texture range: a smaller copy reaches further.
            if (surf_plain((int)info->texture, 1, &tex) && rec_polygon(v, count, &tex, 0xffffff, 0)) return;
        } else {
            if (!draw_vertex_light) {
                // Texels per pixel at the closest corner, squared; each mip is worth a factor of 4.
                float s = info->vecs[0][0] * info->vecs[0][0] + info->vecs[0][1] * info->vecs[0][1] + info->vecs[0][2] * info->vecs[0][2];
                float t = info->vecs[1][0] * info->vecs[1][0] + info->vecs[1][1] * info->vecs[1][1] + info->vecs[1][2] * info->vecs[1][2];
                float density = (s > t ? s : t) * nearest * nearest * (1.0f / (320.0f * 320.0f));
                int mip = density < 2 ? 0 : density < 8 ? 1 : density < 32 ? 2 : 3;
                uint32_t tint[MAX_POLY];
                if (surf_get(face, mip, &tex) && rec_polygon(v, count, &tex, 0xffffff, surf_tint(face, v, count, tint) ? tint : 0)) return;
            }
            // Chosen, or the surface has not been made yet: the shared texture, lit at the corners.
            uint32_t colors[MAX_POLY];
            for (int i = 0; i < count; ++i) colors[i] = surf_light_at(face, v[i].s, v[i].t);
            if (surf_plain((int)info->texture, 0, &tex) && rec_polygon(v, count, &tex, 0, colors)) return;
            if (surf_plain((int)info->texture, 1, &tex) && rec_polygon(v, count, &tex, 0, colors)) return;
        }
    }
    rec_polygon(v, count, 0, rgb_of(f->average), 0);
}

static void draw_box_side(int side, int box, const ScreenVert *v, int count) {
    static const uint8_t shade[6] = {224, 176, 144, 192, 255, 96};
    uint32_t c = draw_boxes[box].color, k = shade[side];
    rec_all_visible();
    rec_polygon(v, count, 0, ((c & 0xff00ff) * k >> 8 & 0xff00ff) | ((c & 0xff00) * k >> 8 & 0xff00), 0);
}

HL_HOT static void draw_surface(int face, int brush, const ScreenVert *v, int count, float nearest) {
    if (face < 0) { draw_box_side(~face, brush, v, count); return; }
    if (brush >= 0 && brushes[brush].flags & BRUSH_FLAT) {
        rec_all_visible();
        rec_polygon(v, count, 0, brushes[brush].color, 0);
        return;
    }
    if (brush >= 0 || draw_hidden) {                // brushes come after the world, but may stand before it
        rec_all_visible();
        surf_moved(brush >= 0 ? brushes[brush].origin : 0);
        draw_visible(face, v, count, nearest);
        surf_moved(0);
    } else if (rec_visible(v, count)) {
        draw_visible(face, v, count, nearest);
        if (!(map->faces[face].flags & FACE_MASKED)) rec_covers();
    }
}

void draw_map(const HlMap *m, const float eye[3], const float angles[3], float fov) {
    map = m;
    world_draw(eye, angles, fov, draw_surface);
    for (int i = 0; i < draw_box_count; ++i) {
        const DrawBox *b = &draw_boxes[i];
        world_box(i, b->origin, b->mins, b->maxs, b->yaw);
    }
    for (int i = 0; i < figure_count; ++i) figure_draw(&figures[i]);
    sprites_draw(eye, angles);
}
