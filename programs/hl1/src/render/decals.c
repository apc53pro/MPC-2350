// decals.bin, written by tools/hlconv/spriteconv.py: "HLDC", count, then for each decal, sorted by name: name (16 bytes),
// width, height, color (RGB565), zero (int16), place of its texels: 4 bits each, how much of the color covers the surface.
#include "decals.h"
#include "surfcache.h"
#include "../core/arena.h"
#include "../core/assets.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>
#include <strings.h>

typedef struct { char name[16]; uint16_t width, height, color, zero; uint32_t at; } Picture;
enum { NONE = 0xffff, FACE_LIMIT = 24, CLOSE = 4, MAX_ACTIVE = 48 };

static const HlMap *map;
static const uint8_t *file;
static int pictures;
static Decal decals[MAX_DECALS];
static uint16_t next[MAX_DECALS], *first;       // the decals of each face, oldest first
static int decal_count, rover;

static const Picture *picture(int i) { return (const Picture *)(file + 8) + i; }

int decals_init(const HlMap *m) {
    map = m;
    file = asset_find("decals.bin", NULL);
    pictures = file && !memcmp(file, "HLDC", 4) ? (int)((const uint32_t *)file)[1] : 0;
    decal_count = rover = 0;
    first = arena_alloc(m->count[SEC_FACES] * 2);
    if (first) memset(first, 0xff, m->count[SEC_FACES] * 2);
    return first != NULL;
}

int decal_number(const char *name) {
    for (int i = 0; i < pictures; ++i) if (!strncasecmp(name, picture(i)->name, 16)) return i;
    return -1;
}

static float axis_size(const float *v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// The face's rows of light samples that the decal touches are made again.
static void touch(const Decal *d) {
    const HlFace *f = &map->faces[d->face];
    float half = (float)picture(d->texture)->height * 0.5f * axis_size(map->texinfo[f->texinfo].vecs[1]);
    surf_touch(d->face, (int)floorf(((float)d->t - half) * (1.0f / 16)), (int)ceilf(((float)d->t + half) * (1.0f / 16)) + 1);
}

static void unlink_decal(int i) {
    uint16_t *p = &first[decals[i].face];
    while (*p != NONE && *p != i) p = &next[*p];
    if (*p == i) { *p = next[i]; touch(&decals[i]); }
}
static void link_decal(int i) {
    uint16_t *p = &first[decals[i].face];
    while (*p != NONE) p = &next[*p];
    *p = (uint16_t)i;
    next[i] = NONE;
    touch(&decals[i]);
}

static void put(const Decal *d) {
    int i = -1, crowd = 0, oldest = -1;
    for (int k = first[d->face]; k != NONE; k = next[k]) if (!decals[k].lasting) { ++crowd; if (oldest < 0) oldest = k; }
    if (crowd >= FACE_LIMIT) i = oldest;
    else if (decal_count < MAX_DECALS) { decals[i = decal_count++] = *d; link_decal(i); return; }
    else for (int tries = 0; tries < MAX_DECALS && i < 0; ++tries, rover = (rover + 1) % MAX_DECALS) if (!decals[rover].lasting) i = rover;
    if (i < 0) return;
    unlink_decal(i);
    decals[i] = *d;
    link_decal(i);
}

static void on_face(int face, int texture, const float p[3], int lasting) {
    const HlFace *f = &map->faces[face];
    const HlTexInfo *info = &map->texinfo[f->texinfo];
    const HlPlane *plane = &map->planes[f->plane];
    if (f->light_ofs == NO_LIGHT || f->flags & (FACE_SKY | FACE_WATER | FACE_NOT_DRAWN)) return;
    float far = plane->normal[0] * p[0] + plane->normal[1] * p[1] + plane->normal[2] * p[2] - plane->dist, at[2];
    if (far <= -CLOSE || far >= CLOSE) return;
    const int samples[2] = {f->light_w, f->light_h}, size[2] = {picture(texture)->width, picture(texture)->height};
    for (int k = 0; k < 2; ++k) {
        const float *v = info->vecs[k];
        at[k] = v[3] - (float)(f->light_min[k] * 16);
        for (int i = 0; i < 3; ++i) at[k] += v[i] * (p[i] - plane->normal[i] * far);
        float half = (float)size[k] * 0.5f * axis_size(v);
        if (at[k] + half <= 0 || at[k] - half >= (float)((samples[k] - 1) * 16) || fabsf(at[k]) > 30000) return;
    }
    put(&(Decal){(uint16_t)face, (uint8_t)texture, (uint8_t)lasting, (int16_t)floorf(at[0] + 0.5f), (int16_t)floorf(at[1] + 0.5f)});
}

static void walk(int node, int texture, const float p[3], float reach, int lasting) {
    while (node >= 0) {
        const HlNode *n = &map->nodes[node];
        const HlPlane *plane = &map->planes[n->plane];
        float far = plane->normal[0] * p[0] + plane->normal[1] * p[1] + plane->normal[2] * p[2] - plane->dist;
        if (far > reach) { node = n->child[0]; continue; }
        if (far < -reach) { node = n->child[1]; continue; }
        if (far > -CLOSE && far < CLOSE) for (int i = 0; i < n->faces; ++i) on_face(n->first_face + i, texture, p, lasting);
        walk(n->child[0], texture, p, reach, lasting);
        node = n->child[1];
    }
}

void decal_add(int texture, int submodel, const float p[3], int lasting) {
    if (!map || texture < 0 || texture >= pictures || submodel < 0 || submodel >= (int)map->count[SEC_SUBMODELS]) return;
    const HlSubmodel *m = &map->submodels[submodel];
    const Picture *pic = picture(texture);
    if (!submodel) walk(m->head[0], texture, p, (float)(pic->width > pic->height ? pic->width : pic->height) * 0.5f, lasting);
    else for (int i = 0; i < m->faces; ++i) on_face(m->first_face + i, texture, p, lasting);
}

int decals_copy(Decal *to) {
    memcpy(to, decals, (size_t)decal_count * sizeof *to);
    return decal_count;
}
void decals_put(const Decal *from, int count) {
    for (int i = 0; i < count; ++i) if (from[i].face < map->count[SEC_FACES] && from[i].texture < pictures) put(&from[i]);
}

// ---- Baking.

static struct { const Picture *p; int left, right, top, bottom, u, v, du, dv; } active[MAX_ACTIVE];    // u, v: 16 fraction bits
static int active_count;

int decals_begin(int face, int mip) {
    active_count = 0;
    if (first[face] == NONE) return 0;
    const HlTexInfo *info = &map->texinfo[map->faces[face].texinfo];
    float size_s = axis_size(info->vecs[0]), size_t_ = axis_size(info->vecs[1]), mip_size = (float)(1 << mip);
    if (!(size_s > 0.01f && size_t_ > 0.01f)) return 0;
    for (int i = first[face]; i != NONE && active_count < MAX_ACTIVE; i = next[i], ++active_count) {
        const Picture *p = picture(decals[i].texture);
        float left = ((float)decals[i].s - (float)p->width * 0.5f * size_s) / mip_size, wide = (float)p->width * size_s / mip_size;
        float top = ((float)decals[i].t - (float)p->height * 0.5f * size_t_) / mip_size, high = (float)p->height * size_t_ / mip_size;
        active[active_count].p = p;
        active[active_count].left = (int)ceilf(left - 0.5f);
        active[active_count].right = (int)ceilf(left + wide - 0.5f);
        active[active_count].top = (int)ceilf(top - 0.5f);
        active[active_count].bottom = (int)ceilf(top + high - 0.5f);
        active[active_count].du = (int)(65536 * mip_size / size_s);
        active[active_count].dv = (int)(65536 * mip_size / size_t_);
        active[active_count].u = (int)(((float)active[active_count].left + 0.5f - left) * (float)active[active_count].du);
        active[active_count].v = (int)(((float)active[active_count].top + 0.5f - top) * (float)active[active_count].dv);
    }
    return active_count;
}

int decals_on_row(int y) {
    for (int i = 0; i < active_count; ++i) if (y >= active[i].top && y < active[i].bottom) return 1;
    return 0;
}

HL_HOT void decals_mix(int y, uint16_t *row, int width) {
    for (int i = 0; i < active_count; ++i) {
        if (y < active[i].top || y >= active[i].bottom) continue;
        const Picture *p = active[i].p;
        int v = (active[i].v + (y - active[i].top) * active[i].dv) >> 16, u = active[i].u, x = active[i].left;
        int end = active[i].right < width ? active[i].right : width, r = p->color >> 11, g = p->color >> 5 & 63, b = p->color & 31;
        if (v < 0 || v >= p->height) continue;
        if (x < 0) { u -= x * active[i].du; x = 0; }
        const uint8_t *from = file + p->at + v * (p->width >> 1);
        for (; x < end; ++x, u += active[i].du) {
            int at = u >> 16;
            if (at >= p->width) break;
            int much = from[at >> 1] >> (at & 1) * 4 & 15;
            if (!much) continue;
            much += much >> 3;                      // 0 to 16
            int c = row[x], cr = c >> 11, cg = c >> 5 & 63, cb = c & 31;
            cr += (r - cr) * much >> 4;
            cg += (g - cg) * much >> 4;
            cb += (b - cb) * much >> 4;
            row[x] = (uint16_t)(cr << 11 | cg << 5 | cb);
        }
    }
}
