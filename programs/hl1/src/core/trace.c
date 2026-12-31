// Collision against the map. The rules (which side of a plane counts, the 1/32
// unit gap kept in front of walls, stepping back out of solid) follow the
// engine's, because Valve's movement code depends on them. tests/pc/test_trace.c
// compares the results with Xash3D's, bit for bit.
#include "trace.h"
#include "brushes.h"
#include "../platform/plat.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

#define GAP (1.0f / 32.0f)
enum { MAX_MODELS = 512 };

static const HlMap *map;
static Hull hulls[MAX_MODELS][4];
static const float hull_half[4][3] = {{16, 16, 36}, {16, 16, 18}, {0, 0, 0}, {32, 32, 32}};
// Which of the file's four trees serves each size: standing, crouching, point, large.
static const uint8_t tree[4] = {1, 3, 0, 2};

HL_FAST HlPlane box_planes[6];                  // not static: see HL_FAST
HL_FAST HlClipNode box_nodes[6];
HL_FAST Hull box;
// Copies of tree nodes with their planes, by the low bits of their number. Things ask for the same places again and again,
// and each step down a tree would else wait for slow memory three times.
enum { KEPT = 512 };
typedef struct { HlPlane plane; int16_t child[2]; int32_t name; } KeptSplit;     // name: node, | POINT_TREE; plus 1
enum { POINT_TREE = 1 << 16 };
HL_FAST KeptSplit trace_kept[KEPT];

void trace_init(const HlMap *m) {
    map = m;
    memset(trace_kept, 0, sizeof trace_kept);
    for (int i = 0; i < 6; ++i) {
        box_planes[i] = (HlPlane){{i >> 1 == 0, i >> 1 == 1, i >> 1 == 2}, 0};
        box_nodes[i].plane = (uint32_t)i;
        box_nodes[i].child[i & 1] = CONTENTS_EMPTY;
        box_nodes[i].child[(i & 1) ^ 1] = i < 5 ? (int16_t)(i + 1) : CONTENTS_SOLID;
    }
    box = (Hull){.clip = box_nodes, .planes = box_planes, .last = 5};
    int models = (int)m->count[SEC_SUBMODELS];
    if (models > MAX_MODELS) models = MAX_MODELS;
    for (int i = 0; i < models; ++i)
        for (int size = 0; size < 4; ++size) {
            Hull *h = &hulls[i][size];
            int point = size == HULL_POINT;
            h->clip = point ? NULL : m->clipnodes;
            h->planes = m->planes;
            h->first = m->submodels[i].head[tree[size]];
            h->last = (int)m->count[point ? SEC_NODES : SEC_CLIPNODES] - 1;
            for (int k = 0; k < 3; ++k) { h->mins[k] = -hull_half[size][k]; h->maxs[k] = hull_half[size][k]; }
        }
}

const Hull *trace_hull(int model, int size) { return &hulls[model][size]; }

const Hull *trace_box(const float mins[3], const float maxs[3]) {
    for (int i = 0; i < 3; ++i) { box_planes[i * 2].dist = maxs[i]; box_planes[i * 2 + 1].dist = mins[i]; }
    return &box;
}

void turn_matrix(const float angles[3], const float origin[3], float m[3][4]) {
    const float degree = 0.0174532925199433f;
    float p = angles[0] * degree, y = angles[1] * degree, r = angles[2] * degree;
    float sp = p ? sinf(p) : 0, cp = p ? cosf(p) : 1, sy = y ? sinf(y) : 0, cy = y ? cosf(y) : 1;
    float sr = r ? sinf(r) : 0, cr = r ? cosf(r) : 1;
    m[0][0] = cp * cy; m[0][1] = sr * sp * cy - cr * sy; m[0][2] = cr * sp * cy + sr * sy;
    m[1][0] = cp * sy; m[1][1] = sr * sp * sy + cr * cy; m[1][2] = cr * sp * sy - sr * cy;
    m[2][0] = -sp; m[2][1] = sr * cp; m[2][2] = cr * cp;
    for (int i = 0; i < 3; ++i) m[i][3] = origin[i];
}
void turn_into(float m[3][4], const float in[3], float out[3]) {
    float d[3] = {in[0] - m[0][3], in[1] - m[1][3], in[2] - m[2][3]};
    for (int i = 0; i < 3; ++i) out[i] = d[0] * m[0][i] + d[1] * m[1][i] + d[2] * m[2][i];
}
void turn_out_of(float m[3][4], const float in[3], float out[3]) {
    float v[3] = {in[0], in[1], in[2]};
    for (int i = 0; i < 3; ++i) out[i] = v[0] * m[i][0] + v[1] * m[i][1] + v[2] * m[i][2] + m[i][3];
}

static inline float distance(const HlPlane *p, const float v[3]) {
    return v[0] * p->normal[0] + v[1] * p->normal[1] + v[2] * p->normal[2] - p->dist;
}

// Valid until the next call.
static inline const HlPlane *split(const Hull *h, int node, const int16_t **child) {
    if (h == &box) {
        *child = box_nodes[node].child;
        return &box_planes[node];
    }
    int name = (h->clip ? node : node | POINT_TREE) + 1;
    KeptSplit *k = &trace_kept[name & (KEPT - 1)];
    if (k->name != name) {
        uint32_t plane = h->clip ? h->clip[node].plane : map->nodes[node].plane;
        const int16_t *from = h->clip ? h->clip[node].child : map->nodes[node].child;
        k->name = name;
        k->child[0] = from[0];
        k->child[1] = from[1];
        k->plane = map->planes[plane];
    }
    *child = k->child;
    return &k->plane;
}

static inline int leaf_contents(const Hull *h, int node) {
    return h->clip ? node : map->leafs[~node].contents;
}

HL_HOT int trace_contents(const Hull *h, int node, const float p[3]) {
    const int16_t *child;
    while (node >= 0) {
        const HlPlane *plane = split(h, node, &child);
        node = child[distance(plane, p) < 0];
    }
    return leaf_contents(h, node);
}

int trace_leaf(const float p[3]) {
    int node = map->submodels[0].head[0];
    const Hull *h = trace_hull(0, HULL_POINT);
    while (node >= 0) {
        const int16_t *child;
        const HlPlane *plane = split(h, node, &child);
        node = child[distance(plane, p) < 0];
    }
    return ~node;
}

static inline void between(const float a[3], const float b[3], float t, float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = a[i] + t * (b[i] - a[i]);
}

// Returns 0 once something was hit.
HL_HOT static int walk(const Hull *h, int node, float f1, float f2, const float p1[3], const float p2[3], Trace *t) {
    const int16_t *child;
    const HlPlane *plane;
    float d1, d2;
    for (;;) {
        if (node < 0) {
            int contents = leaf_contents(h, node);
            if (contents == CONTENTS_SOLID) { t->start_solid = 1; return 1; }
            t->all_solid = 0;
            if (contents == CONTENTS_EMPTY) t->in_open = 1; else t->in_water = 1;
            return 1;
        }
        plane = split(h, node, &child);
        d1 = distance(plane, p1);
        d2 = distance(plane, p2);
        if (d1 >= 0 && d2 >= 0) node = child[0];
        else if (d1 < 0 && d2 < 0) node = child[1];
        else break;
    }
    int side = d1 < 0;
    int near = child[side], far = child[side ^ 1];
    float mid[3], f = (side ? d1 + GAP : d1 - GAP) / (d1 - d2);
    if (!(f >= 0)) f = 0;           // also catches NaN
    if (f > 1) f = 1;
    float fm = f1 + (f2 - f1) * f;
    between(p1, p2, f, mid);
    if (!walk(h, near, f1, fm, p1, mid, t)) return 0;
    if (trace_contents(h, far, mid) != CONTENTS_SOLID)
        return walk(h, far, fm, f2, mid, p2, t);
    if (t->all_solid) return 0;
    plane = split(h, node, &child);
    for (int i = 0; i < 3; ++i) t->normal[i] = side ? -plane->normal[i] : plane->normal[i];
    t->dist = side ? -plane->dist : plane->dist;
    while (trace_contents(h, h->first, mid) == CONTENTS_SOLID) {
        f -= 0.1f;
        if (!(f >= 0)) break;
        fm = f1 + (f2 - f1) * f;
        between(p1, p2, f, mid);
    }
    t->fraction = fm;
    for (int i = 0; i < 3; ++i) t->end[i] = mid[i];
    return 0;
}

static void clear(Trace *t, const float end[3]) {
    *t = (Trace){.all_solid = 1, .fraction = 1, .brush = -2, .end = {end[0], end[1], end[2]}};
}

// unhit: the end point to report if nothing is hit.
static void hull_move(const Hull *h, const float start[3], const float end[3], const float unhit[3], Trace *t) {
    clear(t, unhit);
    if (h->first >= h->last) {              // no tree: open space
        t->all_solid = 0;
        t->in_open = 1;
        return;
    }
    walk(h, h->first, 0, 1, start, end, t);
}

void trace_hull_move(const Hull *h, const float start[3], const float end[3], Trace *t) {
    hull_move(h, start, end, end, t);
}

// Could a box moving from start to end touch the brush? Errs on the side of yes.
static int near_brush(const HlBrush *b, const float start[3], const float end[3], int size) {
    const HlSubmodel *m = &map->submodels[b->model];
    for (int i = 0; i < 3; ++i) {
        float reach = hull_half[size][i] + 4, low = start[i] < end[i] ? start[i] : end[i];
        float high = start[i] < end[i] ? end[i] : start[i];
        if (high < m->mins[i] + b->origin[i] - reach || low > m->maxs[i] + b->origin[i] + reach) return 0;
    }
    return 1;
}

void trace_move(const float start[3], const float end[3], int size, int ignore, Trace *best) {
    *best = (Trace){.fraction = 1, .brush = -2, .end = {end[0], end[1], end[2]}};
    for (int i = -1; i < brush_count; ++i) {
        float a[3], b[3];
        Trace t;
        const HlBrush *brush = i < 0 ? NULL : &brushes[i];
        if (i == ignore || (brush && (!(brush->flags & BRUSH_SOLID) || !near_brush(brush, start, end, size)))) continue;
        for (int k = 0; k < 3; ++k) {
            float offset = brush ? brush->origin[k] : 0;
            a[k] = start[k] - offset;
            b[k] = end[k] - offset;
        }
        hull_move(trace_hull(brush ? brush->model : 0, size), a, b, end, &t);
        if (t.all_solid) t.start_solid = 1;
        if (t.start_solid) t.fraction = 0;
        else {
            between(start, end, t.fraction, t.end);
            t.dist = t.end[0] * t.normal[0] + t.end[1] * t.normal[1] + t.end[2] * t.normal[2];
        }
        if (t.fraction < best->fraction) {
            *best = t;
            best->brush = i;
        }
    }
}

int trace_stuck(const float p[3], int size) {
    for (int i = -1; i < brush_count; ++i) {
        const HlBrush *b = i < 0 ? NULL : &brushes[i];
        if (b && (!(b->flags & BRUSH_SOLID) || !near_brush(b, p, p, size))) continue;
        float q[3] = {p[0], p[1], p[2]};
        if (b) for (int k = 0; k < 3; ++k) q[k] -= b->origin[k];
        const Hull *h = trace_hull(b ? b->model : 0, size);
        if (trace_contents(h, h->first, q) == CONTENTS_SOLID) return i;
    }
    return -2;
}

int trace_point(const float p[3]) {
    const Hull *world = trace_hull(0, HULL_POINT);
    int contents = trace_contents(world, world->first, p);
    if (contents == CONTENTS_SOLID) return contents;
    for (int i = 0; i < brush_count; ++i) {
        const HlBrush *b = &brushes[i];
        if (!(b->flags & BRUSH_LIQUID) || !near_brush(b, p, p, HULL_POINT)) continue;
        float q[3] = {p[0] - b->origin[0], p[1] - b->origin[1], p[2] - b->origin[2]};
        const Hull *h = trace_hull(b->model, HULL_POINT);
        if (trace_contents(h, h->first, q) != CONTENTS_EMPTY) contents = b->contents;
    }
    return contents;
}

static int first_face(const HlMap *m, int node, const float start[3], const float end[3]) {
    while (node >= 0) {
        const HlNode *n = &m->nodes[node];
        const HlPlane *p = &m->planes[n->plane];
        float front = p->normal[0] * start[0] + p->normal[1] * start[1] + p->normal[2] * start[2] - p->dist;
        float back = p->normal[0] * end[0] + p->normal[1] * end[1] + p->normal[2] * end[2] - p->dist, middle[3];
        int side = front < 0, found;
        if ((back < 0) == side) { node = n->child[side]; continue; }
        for (int i = 0; i < 3; ++i) middle[i] = start[i] + (end[i] - start[i]) * front / (front - back);
        if ((found = first_face(m, n->child[side], start, middle)) >= 0) return found;
        for (int i = n->first_face; i < n->first_face + n->faces; ++i) {
            const HlFace *f = &m->faces[i];
            const HlTexInfo *t = &m->texinfo[f->texinfo];
            if (f->light_ofs == NO_LIGHT) continue;
            float s = middle[0] * t->vecs[0][0] + middle[1] * t->vecs[0][1] + middle[2] * t->vecs[0][2] + t->vecs[0][3];
            float u = middle[0] * t->vecs[1][0] + middle[1] * t->vecs[1][1] + middle[2] * t->vecs[1][2] + t->vecs[1][3];
            s = s * (1.0f / 16) - (float)f->light_min[0];
            u = u * (1.0f / 16) - (float)f->light_min[1];
            if (s >= 0 && u >= 0 && s <= (float)(f->light_w - 1) && u <= (float)(f->light_h - 1)) return i;
        }
        return first_face(m, n->child[side ^ 1], middle, end);
    }
    return -1;
}

const char *trace_texture_name(int model, const float start[3], const float end[3]) {
    int face = first_face(map, map->submodels[model].head[0], start, end);
    return face < 0 ? NULL : map->textures[map->texinfo[map->faces[face].texinfo].texture].name;
}
