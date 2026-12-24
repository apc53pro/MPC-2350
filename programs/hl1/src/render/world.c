#include "world.h"
#include "../core/arena.h"
#include "../core/brushes.h"
#include "../core/trace.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>

static const HlMap *map;
static int16_t *node_parent, *leaf_parent;
static uint16_t *node_seen, *leaf_seen, *face_seen;     // stamps
static uint16_t vis_stamp, frame_stamp;
static int vis_leaf;                                    // the leaf vis_stamp was made for
static FaceSink emit;
static float eye[3], rows[3][3];                        // screen right, screen up, forward
static float side_plane[4][3];                          // pointing into the view, through the eye
static int current_brush;
static float current_origin[3];

static void link_parents(int node, int parent) {
    for (;;) {
        if (node < 0) { leaf_parent[~node] = (int16_t)parent; return; }
        node_parent[node] = (int16_t)parent;
        link_parents(map->nodes[node].child[0], node);
        parent = node;
        node = map->nodes[node].child[1];
    }
}

int world_init(const HlMap *m) {
    uint32_t nodes = m->count[SEC_NODES], leafs = m->count[SEC_LEAFS], faces = m->count[SEC_FACES];
    map = m;
    node_parent = arena_alloc(nodes * 2);
    leaf_parent = arena_alloc(leafs * 2);
    node_seen = arena_alloc(nodes * 2);
    leaf_seen = arena_alloc(leafs * 2);
    face_seen = arena_alloc(faces * 2);
    if (!node_parent || !leaf_parent || !node_seen || !leaf_seen || !face_seen) return 0;
    memset(node_seen, 0, nodes * 2);
    memset(leaf_seen, 0, leafs * 2);
    memset(face_seen, 0, faces * 2);
    for (uint32_t i = 0; i < leafs; ++i) leaf_parent[i] = -1;
    vis_stamp = frame_stamp = 0;
    vis_leaf = -1;
    if (m->submodels[0].head[0] >= 0) link_parents(m->submodels[0].head[0], -1);
    return 1;
}

static void see_leaf(int leaf) {
    leaf_seen[leaf] = vis_stamp;
    for (int n = leaf_parent[leaf]; n >= 0 && node_seen[n] != vis_stamp; n = node_parent[n]) node_seen[n] = vis_stamp;
}

// Marks what the map's visibility data says can be seen from a leaf.
static void mark_visible(int leaf) {
    if (leaf == vis_leaf) return;
    vis_leaf = leaf;
    if (!++vis_stamp) {
        memset(node_seen, 0, map->count[SEC_NODES] * 2);
        memset(leaf_seen, 0, map->count[SEC_LEAFS] * 2);
        vis_stamp = 1;
    }
    int count = map->submodels[0].vis_leafs, last = (int)map->count[SEC_LEAFS] - 1;
    if (count > last) count = last;
    const HlLeaf *l = &map->leafs[leaf];
    if (l->contents == CONTENTS_SOLID || l->vis_ofs < 0 || (uint32_t)l->vis_ofs >= map->count[SEC_VIS]) {
        for (int i = 1; i <= count; ++i) see_leaf(i);
        return;
    }
    const uint8_t *in = map->vis + l->vis_ofs, *end = map->vis + map->count[SEC_VIS];
    for (int i = 0; i < count && in < end;) {
        if (!*in) {                                     // a run of empty bytes
            if (++in < end) i += *in++ * 8;
            continue;
        }
        for (int bits = *in++, k = 0; bits && i + k < count; ++k, bits >>= 1) if (bits & 1) see_leaf(i + k + 1);
        i += 8;
    }
}

// 0 if the box is outside the view. *planes: the side planes it may cross.
HL_HOT static int box_in_view(const float low[3], const float high[3], int *planes) {
    int left = 0;
    for (int p = 0; p < 4; ++p) {
        if (!(*planes >> p & 1)) continue;
        const float *n = side_plane[p];
        float far = 0, near = 0;
        for (int i = 0; i < 3; ++i) {
            float a = n[i] * low[i], b = n[i] * high[i];
            if (n[i] >= 0) { far += b; near += a; } else { far += a; near += b; }
        }
        if (far < 0) return 0;
        if (near < 0) left |= 1 << p;
    }
    *planes = left;
    return 1;
}

static inline float outside(const ViewVert *v, int plane) {
    switch (plane) {
    case 0: return v->w - v->x;
    case 1: return v->w + v->x;
    case 2: return v->w - v->y;
    case 3: return v->w + v->y;
    default: return v->w - NEAR_W;
    }
}

static inline void lerp(const ViewVert *a, const ViewVert *b, float f, ViewVert *out) {
    out->x = a->x + (b->x - a->x) * f;
    out->y = a->y + (b->y - a->y) * f;
    out->w = a->w + (b->w - a->w) * f;
    out->s = a->s + (b->s - a->s) * f;
    out->t = a->t + (b->t - a->t) * f;
}

HL_HOT static int clip(const ViewVert *in, int count, ViewVert *out, int plane) {
    int n = 0;
    const ViewVert *a = &in[count - 1];
    float da = outside(a, plane);
    for (int i = 0; i < count && n < MAX_POLY - 1; ++i) {
        const ViewVert *b = &in[i];
        float db = outside(b, plane);
        if ((da < 0) != (db < 0)) {
            // From the inside point, so faces sharing an edge get the same new corner.
            if (da >= 0) lerp(a, b, da / (da - db), &out[n++]);
            else lerp(b, a, db / (db - da), &out[n++]);
        }
        if (db >= 0) out[n++] = *b;
        a = b;
        da = db;
    }
    return n;
}

HL_HOT static void to_screen(const ViewVert *v, int count, ScreenVert *out) {
    for (int i = 0; i < count; ++i) {
        float q = 1.0f / v[i].w;
        float x = (float)(SCREEN_W / 2) + (float)(SCREEN_W / 2) * v[i].x * q;
        float y = (float)(SCREEN_H / 2) - (float)(SCREEN_H / 2) * v[i].y * q;
        out[i].x = x < 0 ? 0 : x > SCREEN_W ? SCREEN_W : x;
        out[i].y = y < 0 ? 0 : y > SCREEN_H ? SCREEN_H : y;
        float z = 1.0f - NEAR_W * q;
        out[i].z = z < 0 ? 0 : z;
        out[i].inv_w = q;
        out[i].s = v[i].s;
        out[i].t = v[i].t;
    }
}

HL_HOT static void project(int face, const ViewVert *v, int count) {
    ScreenVert out[MAX_POLY];
    float nearest = v[0].w, farthest = v[0].w;
    for (int i = 1; i < count; ++i) {
        if (v[i].w < nearest) nearest = v[i].w;
        if (v[i].w > farthest) farthest = v[i].w;
    }
    if (farthest > nearest * MAX_W_RATIO) {
        // Too deep for one set of texture gradients: cut it in two, near part first.
        ViewVert part[2][MAX_POLY];
        int n[2] = {0, 0};
        float cut = nearest * (MAX_W_RATIO * 0.9f);
        const ViewVert *a = &v[count - 1];
        for (int i = 0; i < count; ++i) {
            const ViewVert *b = &v[i];
            if ((a->w < cut) != (b->w < cut) && n[0] < MAX_POLY && n[1] < MAX_POLY) {
                ViewVert m;
                lerp(a, b, (cut - a->w) / (b->w - a->w), &m);
                m.w = cut;
                part[0][n[0]++] = part[1][n[1]++] = m;
            }
            int side = b->w >= cut;
            if (n[side] < MAX_POLY) part[side][n[side]++] = *b;
            a = b;
        }
        for (int i = 0; i < 2; ++i) if (n[i] >= 3) project(face, part[i], n[i]);
        return;
    }
    to_screen(v, count, out);
    emit(face, current_brush, out, count, nearest);
}
HL_HOT static void draw_face(int index) {
    const HlFace *f = &map->faces[index];
    if (f->flags & FACE_NOT_DRAWN || f->nverts < 3 || f->nverts > MAX_POLY - 8) return;
    const HlTexInfo *info = &map->texinfo[f->texinfo];
    const uint16_t *index_of = &map->face_verts[f->first_vert];
    ViewVert buffer[2][MAX_POLY];
    int count = f->nverts, cross = 0, gone = 31;
    for (int i = 0; i < count; ++i) {
        const float *p = map->verts[index_of[i]].p;
        ViewVert *v = &buffer[0][i];
        float a = p[0] + current_origin[0] - eye[0], b = p[1] + current_origin[1] - eye[1];
        float c = p[2] + current_origin[2] - eye[2];
        v->x = rows[0][0] * a + rows[0][1] * b + rows[0][2] * c;
        v->y = rows[1][0] * a + rows[1][1] * b + rows[1][2] * c;
        v->w = rows[2][0] * a + rows[2][1] * b + rows[2][2] * c;
        v->s = p[0] * info->vecs[0][0] + p[1] * info->vecs[0][1] + p[2] * info->vecs[0][2] + info->vecs[0][3];
        v->t = p[0] * info->vecs[1][0] + p[1] * info->vecs[1][1] + p[2] * info->vecs[1][2] + info->vecs[1][3];
        int out = (v->x > v->w) | (v->x < -v->w) << 1 | (v->y > v->w) << 2 | (v->y < -v->w) << 3 | (v->w < NEAR_W) << 4;
        cross |= out;
        gone &= out;
    }
    if (gone) return;
    int which = 0;
    for (int plane = 4; plane >= 0; --plane) {      // the near plane first
        if (!(cross >> plane & 1)) continue;
        count = clip(buffer[which], count, buffer[which ^ 1], plane);
        which ^= 1;
        if (count < 3) return;
    }
    project(index, buffer[which], count);
}

static inline float eye_side(const HlPlane *p, const float origin[3]) {
    return (eye[0] - origin[0]) * p->normal[0] + (eye[1] - origin[1]) * p->normal[1] +
           (eye[2] - origin[2]) * p->normal[2] - p->dist;
}

HL_HOT static void walk_world(int node, int planes) {
    static const float zero[3];
    while (node >= 0) {
        const HlNode *n = &map->nodes[node];
        if (node_seen[node] != vis_stamp) return;
        if (planes) {
            float low[3], high[3];
            for (int i = 0; i < 3; ++i) { low[i] = (float)n->mins[i] - eye[i]; high[i] = (float)n->maxs[i] - eye[i]; }
            if (!box_in_view(low, high, &planes)) return;
        }
        int back = eye_side(&map->planes[n->plane], zero) < 0;
        walk_world(n->child[back], planes);
        for (int i = n->first_face, end = i + n->faces; i < end; ++i)
            if (face_seen[i] == frame_stamp && map->faces[i].side == back) draw_face(i);
        node = n->child[back ^ 1];
    }
    const HlLeaf *leaf = &map->leafs[~node];
    if (leaf_seen[~node] != vis_stamp || leaf->contents == CONTENTS_SOLID) return;
    const uint16_t *mark = &map->marks[leaf->first_mark];
    for (int i = leaf->marks; i; --i) face_seen[*mark++] = frame_stamp;
}

// Does the box reach any leaf that can be seen?
HL_HOT static int box_visible(int node, const float low[3], const float high[3]) {
    while (node >= 0) {
        if (node_seen[node] != vis_stamp) return 0;
        const HlPlane *p = &map->planes[map->nodes[node].plane];
        float least = -p->dist, most = -p->dist;
        for (int i = 0; i < 3; ++i) {
            float a = p->normal[i] * low[i], b = p->normal[i] * high[i];
            least += a < b ? a : b;
            most += a < b ? b : a;
        }
        const int16_t *child = map->nodes[node].child;
        if (least >= 0) node = child[0];
        else if (most < 0) node = child[1];
        else {
            if (box_visible(child[0], low, high)) return 1;
            node = child[1];
        }
    }
    return leaf_seen[~node] == vis_stamp && map->leafs[~node].contents != CONTENTS_SOLID;
}

static float radius_of(const float mins[3], const float maxs[3]) {
    float sum = 0;
    for (int i = 0; i < 3; ++i) { float a = fabsf(mins[i]), b = fabsf(maxs[i]), c = a > b ? a : b; sum += c * c; }
    return sqrtf(sum);
}

static void draw_brush(int index) {
    const HlBrush *b = &brushes[index];
    const HlSubmodel *m = &map->submodels[b->model];
    float low[3], high[3], old_eye[3], old_rows[3][3];
    int planes = 15, turned = b->angles[0] != 0 || b->angles[1] != 0 || b->angles[2] != 0;
    float radius = turned ? radius_of(m->mins, m->maxs) : 0;
    for (int i = 0; i < 3; ++i) {
        low[i] = (turned ? -radius : m->mins[i]) + b->origin[i] - 1;
        high[i] = (turned ? radius : m->maxs[i]) + b->origin[i] + 1;
    }
    if (!box_visible(map->submodels[0].head[0], low, high)) return;
    for (int i = 0; i < 3; ++i) { low[i] -= eye[i]; high[i] -= eye[i]; }
    if (!box_in_view(low, high, &planes)) return;
    current_brush = index;
    memcpy(current_origin, b->origin, sizeof current_origin);
    if (turned) {                                   // turn the camera the other way instead
        float turn[3][4];
        memcpy(old_eye, eye, sizeof eye);
        memcpy(old_rows, rows, sizeof rows);
        turn_matrix(b->angles, b->origin, turn);
        turn_into(turn, old_eye, eye);
        for (int r = 0; r < 3; ++r) for (int i = 0; i < 3; ++i)
            rows[r][i] = old_rows[r][0] * turn[0][i] + old_rows[r][1] * turn[1][i] + old_rows[r][2] * turn[2][i];
        memset(current_origin, 0, sizeof current_origin);
    }
    for (int i = 0; i < m->faces; ++i) {
        const HlFace *f = &map->faces[m->first_face + i];
        if ((eye_side(&map->planes[f->plane], current_origin) < 0) == f->side) draw_face(m->first_face + i);
    }
    if (turned) {
        memcpy(eye, old_eye, sizeof eye);
        memcpy(rows, old_rows, sizeof rows);
    }
}

// Clips and projects a polygon given by its corners.
static void draw_corners(int face, int number, float corner[][3], int count) {
    ViewVert buffer[2][MAX_POLY];
    int which = 0;
    for (int i = 0; i < count; ++i) {
        float d[3] = {corner[i][0] - eye[0], corner[i][1] - eye[1], corner[i][2] - eye[2]};
        buffer[0][i] = (ViewVert){rows[0][0] * d[0] + rows[0][1] * d[1] + rows[0][2] * d[2],
                                  rows[1][0] * d[0] + rows[1][1] * d[1] + rows[1][2] * d[2],
                                  rows[2][0] * d[0] + rows[2][1] * d[1] + rows[2][2] * d[2], 0, 0};
    }
    for (int plane = 4; plane >= 0 && count >= 3; --plane) {
        count = clip(buffer[which], count, buffer[which ^ 1], plane);
        which ^= 1;
    }
    current_brush = number;
    if (count >= 3) project(face, buffer[which], count);
}

void world_box(int number, const float origin[3], const float mins[3], const float maxs[3], float yaw) {
    static const uint8_t sides[6][4] = {{1, 3, 7, 5}, {3, 2, 6, 7}, {2, 0, 4, 6}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    float corner[8][3], low[3], high[3], c = cosf(yaw * 0.0174532925f), s = sinf(yaw * 0.0174532925f);
    int planes = 15;
    for (int i = 0; i < 8; ++i) {
        float x = i & 1 ? maxs[0] : mins[0], y = i & 2 ? maxs[1] : mins[1];
        corner[i][0] = origin[0] + x * c - y * s;
        corner[i][1] = origin[1] + x * s + y * c;
        corner[i][2] = origin[2] + (i & 4 ? maxs[2] : mins[2]);
        for (int k = 0; k < 3; ++k) {
            low[k] = i && low[k] < corner[i][k] ? low[k] : corner[i][k];
            high[k] = i && high[k] > corner[i][k] ? high[k] : corner[i][k];
        }
    }
    if (!box_visible(map->submodels[0].head[0], low, high)) return;
    for (int i = 0; i < 3; ++i) { low[i] -= eye[i]; high[i] -= eye[i]; }
    if (!box_in_view(low, high, &planes)) return;
    for (int i = 0; i < 6; ++i) {
        float quad[4][3], a[3], b[3], out = 0;
        for (int k = 0; k < 4; ++k) memcpy(quad[k], corner[sides[i][k]], sizeof quad[k]);
        for (int k = 0; k < 3; ++k) { a[k] = quad[1][k] - quad[0][k]; b[k] = quad[2][k] - quad[0][k]; }
        for (int k = 0; k < 3; ++k)
            out += (a[(k + 1) % 3] * b[(k + 2) % 3] - a[(k + 2) % 3] * b[(k + 1) % 3]) * (eye[k] - quad[0][k]);
        if (out > 0) draw_corners(~i, number, quad, 4);
    }
}

HL_HOT int world_corner(const float p[3], ViewVert *v, ScreenVert *screen) {
    float a = p[0] - eye[0], b = p[1] - eye[1], c = p[2] - eye[2];
    v->x = rows[0][0] * a + rows[0][1] * b + rows[0][2] * c;
    v->y = rows[1][0] * a + rows[1][1] * b + rows[1][2] * c;
    v->w = rows[2][0] * a + rows[2][1] * b + rows[2][2] * c;
    v->s = v->t = 0;
    int out = (v->x > v->w) | (v->x < -v->w) << 1 | (v->y > v->w) << 2 | (v->y < -v->w) << 3 | (v->w < NEAR_W) << 4;
    if (!out) to_screen(v, 1, screen);
    return out;
}

int world_cut(const ViewVert *v, int count, ScreenVert *out) {
    ViewVert buffer[2][MAX_POLY];
    int which = 0;
    memcpy(buffer[0], v, (size_t)count * sizeof *v);
    for (int plane = 4; plane >= 0; --plane) {
        count = clip(buffer[which], count, buffer[which ^ 1], plane);
        which ^= 1;
        if (count < 3) return 0;
    }
    to_screen(buffer[which], count, out);
    return count;
}

int world_box_seen(const float low[3], const float high[3]) { return box_visible(map->submodels[0].head[0], low, high); }

static int face_below(int node, float x, float y, float top, float bottom, float *s, float *t) {
    while (node >= 0) {
        const HlNode *n = &map->nodes[node];
        const HlPlane *p = &map->planes[n->plane];
        float flat = p->normal[0] * x + p->normal[1] * y - p->dist, front = flat + p->normal[2] * top, back = flat + p->normal[2] * bottom;
        int side = front < 0;
        if ((back < 0) == side) { node = n->child[side]; continue; }
        float cut = top + (bottom - top) * front / (front - back);
        int found = face_below(n->child[side], x, y, top, cut, s, t);
        if (found >= 0) return found;
        for (int i = n->first_face; i < n->first_face + n->faces; ++i) {
            const HlFace *f = &map->faces[i];
            if (f->flags & (FACE_SKY | FACE_NOT_DRAWN) || f->light_ofs == NO_LIGHT) continue;
            const HlTexInfo *info = &map->texinfo[f->texinfo];
            *s = x * info->vecs[0][0] + y * info->vecs[0][1] + cut * info->vecs[0][2] + info->vecs[0][3];
            *t = x * info->vecs[1][0] + y * info->vecs[1][1] + cut * info->vecs[1][2] + info->vecs[1][3];
            float ls = *s * (1.0f / 16) - (float)f->light_min[0], lt = *t * (1.0f / 16) - (float)f->light_min[1];
            if (ls >= 0 && lt >= 0 && ls <= (float)(f->light_w - 1) && lt <= (float)(f->light_h - 1)) return i;
        }
        top = cut;
        node = n->child[side ^ 1];
    }
    return -1;
}

int world_below(const float p[3], float *s, float *t) { return face_below(map->submodels[0].head[0], p[0], p[1], p[2], p[2] - 2048, s, t); }

void world_axes(const float angles[3], float forward[3], float right[3], float up[3]) {
    const float radians = 3.14159265f / 180.0f;
    float sp = sinf(angles[0] * radians), cp = cosf(angles[0] * radians);
    float sy = sinf(angles[1] * radians), cy = cosf(angles[1] * radians);
    float sr = sinf(angles[2] * radians), cr = cosf(angles[2] * radians);
    forward[0] = cp * cy; forward[1] = cp * sy; forward[2] = -sp;
    right[0] = cr * sy - sr * sp * cy; right[1] = -cr * cy - sr * sp * sy; right[2] = -sr * cp;
    up[0] = cr * sp * cy + sr * sy; up[1] = cr * sp * sy - sr * cy; up[2] = cr * cp;
}

HL_HOT void world_draw(const float from[3], const float angles[3], float fov, FaceSink sink) {
    float half = fov * (3.14159265f / 360.0f), wide = cosf(half) / sinf(half);
    emit = sink;
    memcpy(eye, from, sizeof eye);
    world_axes(angles, rows[2], rows[0], rows[1]);
    for (int i = 0; i < 3; ++i) {
        rows[0][i] *= wide;
        rows[1][i] *= wide * ((float)SCREEN_W / (float)SCREEN_H);
        side_plane[0][i] = rows[2][i] - rows[0][i];
        side_plane[1][i] = rows[2][i] + rows[0][i];
        side_plane[2][i] = rows[2][i] - rows[1][i];
        side_plane[3][i] = rows[2][i] + rows[1][i];
        current_origin[i] = 0;
    }
    if (!++frame_stamp) {
        memset(face_seen, 0, map->count[SEC_FACES] * 2);
        frame_stamp = 1;
    }
    mark_visible(trace_leaf(eye));
    current_brush = -1;
    walk_world(map->submodels[0].head[0], 15);
    for (int i = 0; i < brush_count; ++i) if (brushes[i].flags & BRUSH_DRAWN) draw_brush(i);
}
