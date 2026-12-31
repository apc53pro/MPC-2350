#include "world.h"
#include "../core/arena.h"
#include "../core/brushes.h"
#include "../core/trace.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>

static const HlMap *map;
static int16_t *node_parent, *leaf_parent;
// A bit for each: visible from vis_leaf, and in this frame.
enum { KEPT_NODES = 512, KEPT_WORDS = 9216, KEPT_FACES = 2048, KEPT_SCALES = 256 };     // powers of two, but for the words
enum { MAX_NODES = 8192, MAX_LEAFS = 8192, MAX_FACES = 16384 };
HL_FAST uint32_t world_nodes[MAX_NODES / 32], world_leafs[MAX_LEAFS / 32], world_faces[MAX_FACES / 32];
static int vis_leaf;                                    // the leaf the first two were made for
static inline int has(const uint32_t *bits, int i) { return bits[i >> 5] >> (i & 31) & 1; }
static inline void set(uint32_t *bits, int i) { bits[i >> 5] |= 1u << (i & 31); }

// Copies of what the walk reads: at random places in slow memory it takes longer than the arithmetic.
typedef struct { int16_t node, child[2], mins[3], maxs[3]; uint16_t first_face, faces, zero; HlPlane plane; } KeptNode;
HL_FAST KeptNode world_node[KEPT_NODES];                // by the low bits of the node's number, plus 1 in `node`
// Faces, one after the other: number | corners << 16 | side << 24, the number of its scale, then the place of each corner:
// whole numbers in 16 bits as most are, or floats if the face is WIDE.
enum { WIDE = 1 << 25 };
HL_FAST uint32_t world_kept[KEPT_WORDS];
HL_FAST uint16_t world_kept_at[KEPT_FACES];             // by one of two mixes of the face's number: its place plus 1, 0 for none
// How places become s and t, by the low bits of the texinfo's number, plus 1 in `info`.
typedef struct { int32_t info; float vecs[2][4]; } KeptScale;
HL_FAST KeptScale world_scale[KEPT_SCALES];
static uint32_t kept_words;
static int kept_full;                                   // there was no room for a face
static int kept_new, kept_used;                         // faces read from the map in this frame, and found here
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

static void kept_forget(void) {
    memset(world_kept_at, 0, sizeof world_kept_at);
    kept_words = 0;
    kept_full = 0;
}

HL_HOT static const KeptNode *node_at(int i) {
    KeptNode *k = &world_node[i & (KEPT_NODES - 1)];
    if (k->node == i + 1) return k;
    const HlNode *n = &map->nodes[i];
    k->node = (int16_t)(i + 1);
    memcpy(k->child, n->child, 16);                     // child, mins and maxs
    k->first_face = n->first_face;
    k->faces = n->faces;
    k->plane = map->planes[n->plane];
    return k;
}

int world_init(const HlMap *m) {
    uint32_t nodes = m->count[SEC_NODES], leafs = m->count[SEC_LEAFS], faces = m->count[SEC_FACES];
    map = m;
    node_parent = arena_alloc(nodes * 2);
    leaf_parent = arena_alloc(leafs * 2);
    if (!node_parent || !leaf_parent || nodes > MAX_NODES || leafs > MAX_LEAFS || faces > MAX_FACES) return 0;
    memset(world_node, 0, sizeof world_node);
    memset(world_scale, 0, sizeof world_scale);
    kept_forget();
    for (uint32_t i = 0; i < leafs; ++i) leaf_parent[i] = -1;
    vis_leaf = -1;
    if (m->submodels[0].head[0] >= 0) link_parents(m->submodels[0].head[0], -1);
    return 1;
}

static void see_leaf(int leaf) {
    set(world_leafs, leaf);
    for (int n = leaf_parent[leaf]; n >= 0 && !has(world_nodes, n); n = node_parent[n]) set(world_nodes, n);
}

// Marks what the map's visibility data says can be seen from a leaf.
static void mark_visible(int leaf) {
    if (leaf == vis_leaf) return;
    vis_leaf = leaf;
    memset(world_nodes, 0, sizeof world_nodes);
    memset(world_leafs, 0, sizeof world_leafs);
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
// The words of a face, from the map or from last time.
HL_HOT static const uint32_t *face_at(int index) {
    static uint32_t one[2 + 3 * MAX_POLY];              // for when there is no room
    int a = index & (KEPT_FACES - 1), b = (index ^ index >> 11 << 5 ^ KEPT_FACES / 2) & (KEPT_FACES - 1), at = world_kept_at[a];
    if (at && (world_kept[at - 1] & 0xffff) == (uint32_t)index) { ++kept_used; return &world_kept[at - 1]; }
    if (at) {                                           // another face is there: the second place
        at = world_kept_at[a = b];
        if (at && (world_kept[at - 1] & 0xffff) == (uint32_t)index) { ++kept_used; return &world_kept[at - 1]; }
    }
    ++kept_new;
    const HlFace *f = &map->faces[index];
    const uint16_t *index_of = &map->face_verts[f->first_vert];
    uint32_t count = f->flags & FACE_NOT_DRAWN || f->nverts < 3 || f->nverts > MAX_POLY - 8 ? 0 : f->nverts, wide = 0;
    float corner[MAX_POLY][3];
    for (uint32_t i = 0; i < count; ++i) for (int k = 0; k < 3; ++k) {
        corner[i][k] = map->verts[index_of[i]].p[k];
        if ((float)(int16_t)(int)corner[i][k] != corner[i][k]) wide = WIDE;
    }
    uint32_t *to = one, words = 2 + (wide ? count * 3 : (count * 3 + 1) / 2);
    if (kept_words + words <= KEPT_WORDS) {
        to = &world_kept[kept_words];
        world_kept_at[a] = (uint16_t)(kept_words + 1);
        kept_words += words;
    } else kept_full = 1;
    to[0] = (uint32_t)index | count << 16 | (uint32_t)(f->side != 0) << 24 | wide;
    to[1] = f->texinfo;
    if (wide) memcpy(to + 2, corner, count * sizeof *corner);
    else for (uint32_t i = 0; i < count * 3; ++i) ((int16_t *)(to + 2))[i] = (int16_t)corner[i / 3][i % 3];
    return to;
}

HL_HOT static const KeptScale *scale_at(int info) {
    KeptScale *k = &world_scale[info & (KEPT_SCALES - 1)];
    if (k->info != info + 1) {
        k->info = info + 1;
        memcpy(k->vecs, map->texinfo[info].vecs, sizeof k->vecs);
    }
    return k;
}

// Only if its side is the one given.
HL_HOT static void draw_face(int index, int facing) {
    const uint32_t *kept = face_at(index);
    ViewVert buffer[2][MAX_POLY];
    int count = kept[0] >> 16 & 255, cross = 0, gone = 31;
    if (!count || (int)(kept[0] >> 24 & 1) != facing) return;
    const float *wide = kept[0] & WIDE ? (const float *)(kept + 2) : NULL;
    const int16_t *narrow = (const int16_t *)(kept + 2);
    const KeptScale *scale = scale_at((int)kept[1]);
    for (int i = 0; i < count; ++i) {
        ViewVert *v = &buffer[0][i];
        float p[3];
        if (wide) { p[0] = wide[0]; p[1] = wide[1]; p[2] = wide[2]; wide += 3; }
        else { p[0] = narrow[0]; p[1] = narrow[1]; p[2] = narrow[2]; narrow += 3; }
        float a = p[0] + current_origin[0] - eye[0], b = p[1] + current_origin[1] - eye[1];
        float c = p[2] + current_origin[2] - eye[2];
        v->x = rows[0][0] * a + rows[0][1] * b + rows[0][2] * c;
        v->y = rows[1][0] * a + rows[1][1] * b + rows[1][2] * c;
        v->w = rows[2][0] * a + rows[2][1] * b + rows[2][2] * c;
        v->s = p[0] * scale->vecs[0][0] + p[1] * scale->vecs[0][1] + p[2] * scale->vecs[0][2] + scale->vecs[0][3];
        v->t = p[0] * scale->vecs[1][0] + p[1] * scale->vecs[1][1] + p[2] * scale->vecs[1][2] + scale->vecs[1][3];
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
        if (!has(world_nodes, node)) return;
        const KeptNode *n = node_at(node);
        int first = n->first_face, faces = n->faces, child[2] = {n->child[0], n->child[1]};     // another may take its place
        if (planes) {
            float low[3], high[3];
            for (int i = 0; i < 3; ++i) { low[i] = (float)n->mins[i] - eye[i]; high[i] = (float)n->maxs[i] - eye[i]; }
            if (!box_in_view(low, high, &planes)) return;
        }
        int back = eye_side(&n->plane, zero) < 0;
        walk_world(child[back], planes);
        for (int i = first, end = i + faces; i < end; ++i) if (has(world_faces, i)) draw_face(i, back);
        node = child[back ^ 1];
    }
    if (!has(world_leafs, ~node)) return;
    const HlLeaf *leaf = &map->leafs[~node];
    if (leaf->contents == CONTENTS_SOLID) return;
    const uint16_t *mark = &map->marks[leaf->first_mark];
    for (int i = leaf->marks; i; --i) set(world_faces, *mark++);
}

// Does the box reach any leaf that can be seen?
HL_HOT static int box_visible(int node, const float low[3], const float high[3]) {
    while (node >= 0) {
        if (!has(world_nodes, node)) return 0;
        const KeptNode *n = node_at(node);
        const HlPlane *p = &n->plane;
        float least = -p->dist, most = -p->dist;
        for (int i = 0; i < 3; ++i) {
            float a = p->normal[i] * low[i], b = p->normal[i] * high[i];
            least += a < b ? a : b;
            most += a < b ? b : a;
        }
        int child[2] = {n->child[0], n->child[1]};
        if (least >= 0) node = child[0];
        else if (most < 0) node = child[1];
        else {
            if (box_visible(child[0], low, high)) return 1;
            node = child[1];
        }
    }
    return has(world_leafs, ~node) && map->leafs[~node].contents != CONTENTS_SOLID;
}

static float radius_of(const float mins[3], const float maxs[3]) {
    float sum = 0;
    for (int i = 0; i < 3; ++i) { float a = fabsf(mins[i]), b = fabsf(maxs[i]), c = a > b ? a : b; sum += c * c; }
    return sqrtf(sum);
}

void world_brush(int index) {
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
        if ((eye_side(&map->planes[f->plane], current_origin) < 0) == f->side) draw_face(m->first_face + i, f->side);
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

int world_box_ahead(const float low[3], const float high[3]) {
    float a[3], b[3];
    int planes = 15;
    for (int i = 0; i < 3; ++i) { a[i] = low[i] - eye[i]; b[i] = high[i] - eye[i]; }
    return box_in_view(a, b, &planes);
}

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

void world_look(const float from[3], const float angles[3], float fov) {
    float half = fov * (3.14159265f / 360.0f), wide = cosf(half) / sinf(half);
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
    mark_visible(trace_leaf(eye));
}

HL_HOT void world_draw(const float from[3], const float angles[3], float fov, FaceSink sink) {
    emit = sink;
    world_look(from, angles, fov);
    memset(world_faces, 0, sizeof world_faces);
    // Full of faces from elsewhere: start again. If it was full right after that, the view has more than fit, and only
    // when most are new is it worth it.
    static int fresh, small;
    if (fresh) { small = kept_full; fresh = 0; }
    else if (kept_full && kept_new > (small ? kept_used : 32)) { kept_forget(); fresh = 1; }
    kept_new = kept_used = 0;
    current_brush = -1;
    walk_world(map->submodels[0].head[0], 15);
    for (int i = 0; i < brush_count; ++i) if (brushes[i].flags & BRUSH_DRAWN && brushes[i].mix == MIX_SOLID) world_brush(i);
}
