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
static uint32_t tint = 0xffffff;     // of the brush being drawn
static int unlit;

static uint32_t rgb_of(uint16_t c) {
    uint32_t r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16;
}

static uint32_t times(uint32_t a, uint32_t b) {
    uint32_t out = 0;
    for (int k = 0; k < 24; k += 8) out |= ((a >> k & 255) * (b >> k & 255) + 127) / 255 << k;
    return out;
}

HL_HOT static void draw_visible(int face, const ScreenVert *v, int count, float nearest) {
    const HlFace *f = &map->faces[face];
    const HlTexInfo *info = &map->texinfo[f->texinfo];
    GpuTexture tex;
    if (!(f->flags & FACE_SKY)) {
        if (f->light_ofs == NO_LIGHT || (unlit && draw_vertex_light)) {
            if (surf_plain((int)info->texture, 0, &tex) && rec_polygon(v, count, &tex, tint, 0)) return;
            // Too many repeats for the GPU's texture range: a smaller copy reaches further.
            if (surf_plain((int)info->texture, 1, &tex) && rec_polygon(v, count, &tex, tint, 0)) return;
        } else {
            if (!draw_vertex_light) {
                // Texels per pixel at the closest corner, squared; each mip is worth a factor of 4.
                float s = info->vecs[0][0] * info->vecs[0][0] + info->vecs[0][1] * info->vecs[0][1] + info->vecs[0][2] * info->vecs[0][2];
                float t = info->vecs[1][0] * info->vecs[1][0] + info->vecs[1][1] * info->vecs[1][1] + info->vecs[1][2] * info->vecs[1][2];
                float density = (s > t ? s : t) * nearest * nearest * (1.0f / (320.0f * 320.0f));
                int mip = density < 2 ? 0 : density < 8 ? 1 : density < 32 ? 2 : 3;
                uint32_t missing[MAX_POLY];
                if (surf_get(face, mip, &tex) && rec_polygon(v, count, &tex, tint, surf_tint(face, v, count, missing) ? missing : 0)) return;
            }
            // Chosen, or the surface has not been made yet: the shared texture, lit at the corners.
            uint32_t colors[MAX_POLY];
            for (int i = 0; i < count; ++i) colors[i] = unlit ? tint : surf_light_near(face, v[i].s, v[i].t);
            if (surf_plain((int)info->texture, 0, &tex) && rec_polygon(v, count, &tex, 0, colors)) return;
            if (surf_plain((int)info->texture, 1, &tex) && rec_polygon(v, count, &tex, 0, colors)) return;
        }
    }
    rec_polygon(v, count, 0, tint == 0xffffff ? rgb_of(f->average) : times(rgb_of(f->average), tint), 0);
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
        surf_unlit(unlit = brush >= 0 && brushes[brush].flags & BRUSH_UNLIT);
        draw_visible(face, v, count, nearest);
        surf_unlit(unlit = 0);
        surf_moved(0);
    } else if (rec_visible(v, count)) {
        draw_visible(face, v, count, nearest);
        if (!(map->faces[face].flags & FACE_MASKED)) rec_covers();
    }
}

// Brushes, figures and sprites that something shows through, by the distance of their middle as the original has it.
static struct Mixed { float far; int16_t index; uint8_t kind, rank; } mixed[MAX_BRUSHES + MAX_FIGURES + MAX_SPRITES_SHOWN];
static int mixed_count;
enum { A_BRUSH, A_FIGURE, A_SPRITE };

static void add_mixed(int kind, int index, int rank, const float eye[3], const float p[3]) {
    float x = p[0] - eye[0], y = p[1] - eye[1], z = p[2] - eye[2];
    struct Mixed m = {x * x + y * y + z * z, (int16_t)index, (uint8_t)kind, (uint8_t)rank};
    int i = mixed_count++;
    for (; i && (mixed[i - 1].far < m.far || (mixed[i - 1].far == m.far && mixed[i - 1].rank > m.rank)); --i) mixed[i] = mixed[i - 1];
    mixed[i] = m;
}

static void draw_mixed(const float eye[3], const float angles[3]) {
    mixed_count = 0;
    for (int i = 0; i < brush_count; ++i) {
        const HlBrush *b = &brushes[i];
        const HlSubmodel *m = &map->submodels[b->model];
        if (!(b->flags & BRUSH_DRAWN) || b->mix == MIX_SOLID || !b->amount) continue;
        const float middle[3] = {(m->mins[0] + m->maxs[0]) * 0.5f + b->origin[0], (m->mins[1] + m->maxs[1]) * 0.5f + b->origin[1], (m->mins[2] + m->maxs[2]) * 0.5f + b->origin[2]};
        add_mixed(A_BRUSH, i, b->mix, eye, middle);
    }
    for (int i = 0; i < figure_count; ++i) if (figures[i].mix != MIX_SOLID && figures[i].amount) add_mixed(A_FIGURE, i, figures[i].mix, eye, figures[i].origin);
    for (int i = 0; i < sprite_count; ++i) if (sprites_shown[i].mix != MIX_SOLID) add_mixed(A_SPRITE, i, sprites_shown[i].over ? 3 : sprites_shown[i].mix, eye, sprites_shown[i].origin);
    rec_all_visible();
    sprites_begin(eye, angles);
    for (int i = 0; i < sprite_count; ++i) if (sprites_shown[i].mix == MIX_SOLID) sprite_draw(&sprites_shown[i]);
    for (int i = 0; i < mixed_count; ++i) {
        int n = mixed[i].index;
        if (mixed[i].kind == A_FIGURE) figure_draw(&figures[n]);
        else if (mixed[i].kind == A_SPRITE) sprite_draw(&sprites_shown[n]);
        else {
            const HlBrush *b = &brushes[n];
            rec_blend(b->mix == MIX_ADD ? BLEND_ADD : blend_over(b->amount));
            if (b->mix == MIX_ADD) tint = gray_of(b->amount);
            world_brush(n);
            tint = 0xffffff;
            rec_blend(0);
        }
    }
    streaks_draw();
}

void draw_map(const HlMap *m, const float eye[3], const float angles[3], float fov) {
    map = m;
    world_draw(eye, angles, fov, draw_surface);
    for (int i = 0; i < draw_box_count; ++i) {
        const DrawBox *b = &draw_boxes[i];
        world_box(i, b->origin, b->mins, b->maxs, b->yaw);
    }
    for (int i = 0; i < figure_count; ++i) if (figures[i].mix == MIX_SOLID) figure_draw(&figures[i]);
    draw_mixed(eye, angles);
}
