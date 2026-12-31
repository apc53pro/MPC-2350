// test_world CASE MAP
#include "check.h"
#include "../../src/core/arena.h"
#include "../../src/core/brushes.h"
#include "../../src/core/mix.h"
#include "../../src/core/trace.h"
#include "../../src/render/world.h"
#include <math.h>
#include <string.h>

typedef struct { int face, brush, count; float nearest; ScreenVert v[MAX_POLY]; } Poly;
static Poly polys[20000];
static int poly_count;
static HlMap map;

static void collect(int face, int brush, const ScreenVert *v, int count, float nearest) {
    CHECK(poly_count < 20000 && count >= 3 && count <= MAX_POLY);
    Poly *p = &polys[poly_count++];
    p->face = face; p->brush = brush; p->count = count; p->nearest = nearest;
    memcpy(p->v, v, count * sizeof *v);
    float low = 1e9f, high = 0;
    for (int i = 0; i < count; ++i) {
        CHECK(v[i].x >= 0 && v[i].x <= 640 && v[i].y >= 0 && v[i].y <= 480 && v[i].z >= 0 && v[i].z < 1);
        CHECK(isfinite(v[i].s) && isfinite(v[i].t) && v[i].inv_w > 0);
        if (v[i].inv_w < low) low = v[i].inv_w;
        if (v[i].inv_w > high) high = v[i].inv_w;
    }
    CHECK(high <= low * 64);
}

static uint32_t seed = 99;
static float random_between(float a, float b) {
    seed = seed * 1664525u + 1013904223u;
    return a + (b - a) * (float)(seed >> 8) / 16777216.0f;
}

// Distance along the ray to a face, or 0. margin: how far inside every edge the hit lies.
static float hit_face(int face, const float origin[3], const float eye[3], const float d[3], int *front, float *margin) {
    const HlFace *f = &map.faces[face];
    const HlPlane *p = &map.planes[f->plane];
    float speed = 0, dist = p->dist;
    for (int i = 0; i < 3; ++i) { speed += d[i] * p->normal[i]; dist -= (eye[i] - origin[i]) * p->normal[i]; }
    if (fabsf(speed) < 1e-4f) return 0;
    float t = dist / speed;
    if (t <= 0) return 0;
    *front = (speed > 0) == f->side;
    float hit[3];
    for (int i = 0; i < 3; ++i) hit[i] = eye[i] - origin[i] + d[i] * t;
    *margin = 1e9f;
    int sign = 0;
    for (int i = 0; i < f->nverts; ++i) {
        const float *a = map.verts[map.face_verts[f->first_vert + i]].p;
        const float *b = map.verts[map.face_verts[f->first_vert + (i + 1) % f->nverts]].p;
        float e[3], h[3], c[3], length = 0, side = 0;
        for (int k = 0; k < 3; ++k) { e[k] = b[k] - a[k]; h[k] = hit[k] - a[k]; length += e[k] * e[k]; }
        for (int k = 0; k < 3; ++k) c[k] = e[(k + 1) % 3] * h[(k + 2) % 3] - e[(k + 2) % 3] * h[(k + 1) % 3];
        for (int k = 0; k < 3; ++k) side += c[k] * p->normal[k];
        if (length == 0) continue;
        side /= sqrtf(length);
        if (sign == 0 && side != 0) sign = side > 0 ? 1 : -1;
        side *= sign;
        if (side < 0) return 0;
        if (side < *margin) *margin = side;
    }
    return t;
}

static int covers(const Poly *p, float x, float y) {
    int sign = 0;
    for (int i = 0; i < p->count; ++i) {
        const ScreenVert *a = &p->v[i], *b = &p->v[(i + 1) % p->count];
        float side = (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
        if (fabsf(side) < 1e-3f) continue;
        int s = side > 0 ? 1 : -1;
        if (sign && s != sign) return 0;
        sign = s;
    }
    return 1;
}

static void nothing_missing(void) {
    const HlSubmodel *w = &map.submodels[0];
    int checked = 0, cameras = 0, open_view = 0, two_in_one = 0, back = 0;
    for (int tries = 0; tries < 200000 && cameras < 50; ++tries) {
        float eye[3], f[3], r[3], u[3], angles[3] = {random_between(-60, 60), random_between(0, 360), 0};
        for (int k = 0; k < 3; ++k) eye[k] = random_between(w->mins[k], w->maxs[k]);
        int leaf = trace_leaf(eye);
        if (!leaf || map.leafs[leaf].contents != CONTENTS_EMPTY || trace_stuck(eye, HULL_STAND) != -2) continue;
        ++cameras;
        poly_count = 0;
        world_draw(eye, angles, 90, collect);
        for (int b = 0; b < brush_count; ++b) if (brushes[b].flags & BRUSH_DRAWN && brushes[b].mix != MIX_SOLID) world_brush(b);    // the see-through ones
        world_axes(angles, f, r, u);
        for (int sy = 0; sy < 18; ++sy) for (int sx = 0; sx < 24; ++sx) {
            float x = 13 + sx * 26.6f, y = 14 + sy * 26.6f, d[3], best = 1e9f, best_margin = 0;
            for (int k = 0; k < 3; ++k) d[k] = f[k] + r[k] * (x - 320) / 320 + u[k] * (240 - y) / 240 * 0.75f;
            int face = -1, brush = -1, facing = 0, usable = 1;
            for (int b = -1; b < brush_count; ++b) {
                static const float zero[3];
                if (b >= 0 && !(brushes[b].flags & BRUSH_DRAWN)) continue;
                const HlSubmodel *m = &map.submodels[b < 0 ? 0 : brushes[b].model];
                for (int i = 0; i < m->faces; ++i) {
                    int front;
                    float margin, t = hit_face(m->first_face + i, b < 0 ? zero : brushes[b].origin, eye, d, &front, &margin);
                    if (t <= 0 || (b >= 0 && !front)) continue;
                    if (map.faces[m->first_face + i].flags & FACE_NOT_DRAWN) { if (b < 0 && t < best) usable = 0; continue; }
                    int tie = fabsf(t - best) < 0.5f;
                    if (tie && front == facing) best_margin = 0;        // two surfaces in one place: either may show
                    // Sky and water have a face for each side; the one facing the camera counts.
                    if (tie ? front && !facing : t < best) { best = t; best_margin = margin; face = m->first_face + i; brush = b; facing = front; }
                }
            }
            open_view += face < 0;
            back += face >= 0 && !facing;
            two_in_one += face >= 0 && best_margin < 0.5f;
            if (face < 0 || !usable || !facing || best < 5 || best_margin < 0.5f) continue;
            int found = 0;
            for (int i = 0; i < poly_count && !found; ++i)
                found = polys[i].face == face && polys[i].brush == brush && covers(&polys[i], x, y);
            if (!found) {
                printf("camera %d at %g %g %g angles %g %g pixel %g %g: face %d of brush %d at %g is missing\n", cameras,
                       eye[0], eye[1], eye[2], angles[0], angles[1], x, y, face, brush, best);
                exit(1);
            }
            ++checked;
        }
    }
    CHECK_EQ(cameras, 50);
    if (checked <= 5000) printf("checked %d, no face %d, back %d, edge or doubled %d\n", checked, open_view, back, two_in_one);
    CHECK(checked > 5000);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CHECK_EQ(map_load(argv[2], &map), PKG_OK);
    brushes_load(&map);
    trace_init(&map);
    CHECK(world_init(&map));
    if (!strcmp(argv[1], "nothing-missing")) { nothing_missing(); return 0; }
    // The synthetic map: one 64x64 square at z = 0, facing up.
    float eye[3] = {32, 32, 64}, down[3] = {90, 0, 0}, up[3] = {-90, 0, 0}, along[3] = {0, 0, 0};
    if (!strcmp(argv[1], "square")) {
        world_draw(eye, down, 90, collect);
        CHECK_EQ(poly_count, 1);
        CHECK_EQ(polys[0].count, 4);
        CHECK(fabsf(polys[0].nearest - 64) < 0.01f);
        float left = 640, right = 0, top = 480, bottom = 0;
        for (int i = 0; i < 4; ++i) {
            ScreenVert *v = &polys[0].v[i];
            left = fminf(left, v->x); right = fmaxf(right, v->x); top = fminf(top, v->y); bottom = fmaxf(bottom, v->y);
            CHECK(fabsf(v->z - (1 - 4.0f / 64)) < 1e-5f && fabsf(v->inv_w - 1.0f / 64) < 1e-6f);
        }
        // Half the square's side at its own distance: 0.5 of the 45 degree half-width, 320 pixels.
        CHECK(fabsf(left - 160) < 0.05f && fabsf(right - 480) < 0.05f && fabsf(top - 80) < 0.05f && fabsf(bottom - 400) < 0.05f);
    } else if (!strcmp(argv[1], "behind")) {
        world_draw(eye, up, 90, collect);
        CHECK_EQ(poly_count, 0);
    } else if (!strcmp(argv[1], "back-face")) {
        eye[2] = -64;
        world_draw(eye, up, 90, collect);
        CHECK_EQ(poly_count, 0);
    } else if (!strcmp(argv[1], "near-clip")) {
        eye[2] = 8;                 // the floor passes under the eye and behind it
        world_draw(eye, along, 90, collect);
        CHECK(poly_count >= 1);
        for (int i = 0; i < poly_count; ++i) CHECK(polys[i].nearest >= 3.99f);
    } else if (!strcmp(argv[1], "turned")) {
        // The square again, as a brush turned about all axes, against its corners turned one by one.
        float turn[3][4], sides[3][3], angles[3] = {20, 35, 10}, look[3] = {90, 0, 0};
        brush_count = 1;
        brushes[0] = (HlBrush){.model = 0, .flags = BRUSH_DRAWN, .origin = {30, 40, 5}, .angles = {20, 35, 10}};
        turn_matrix(angles, brushes[0].origin, turn);
        eye[0] = 60; eye[1] = 80; eye[2] = 100;
        world_draw(eye, look, 90, collect);
        world_axes(look, sides[2], sides[0], sides[1]);
        const HlFace *f = &map.faces[0];
        int found = 0;
        for (int i = 0; i < poly_count; ++i) if (polys[i].brush == 0) for (int k = 0; k < polys[i].count; ++k)
            for (int n = 0; n < f->nverts; ++n) {
                float p[3], d[3] = {0, 0, 0};
                turn_out_of(turn, map.verts[map.face_verts[f->first_vert + n]].p, p);
                for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) d[r] += sides[r][c] * (p[c] - eye[c]);
                float x = 320 + 320 * d[0] / d[2], y = 240 - 320 * d[1] / d[2];
                found += fabsf(polys[i].v[k].x - x) < 0.05f && fabsf(polys[i].v[k].y - y) < 0.05f;
            }
        CHECK(found >= 3);
    } else if (!strcmp(argv[1], "box")) {
        float at[3] = {32, 32, 10}, low[3] = {-8, -4, 0}, high[3] = {8, 4, 20};
        world_draw(eye, down, 90, collect);
        poly_count = 0;
        world_box(7, at, low, high, 90);
        CHECK_EQ(poly_count, 1);                // from above only the top shows
        CHECK_EQ(polys[0].face, ~4);
        CHECK_EQ(polys[0].brush, 7);
        float left = 640, right = 0, top = 480, bottom = 0;
        for (int i = 0; i < 4; ++i) {
            ScreenVert *v = &polys[0].v[i];
            left = fminf(left, v->x); right = fmaxf(right, v->x); top = fminf(top, v->y); bottom = fmaxf(bottom, v->y);
        }
        // Looking down along +x: turned by 90 degrees, the long side lies across the screen.
        CHECK(fabsf(right - left - 320 * 16 / 34.0f) < 0.1f && fabsf(bottom - top - 320 * 8 / 34.0f) < 0.1f);
    } else return 2;
    return 0;
}
