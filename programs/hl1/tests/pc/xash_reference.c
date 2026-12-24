// Xash3D's unmodified trace file, fed with a converted map. Test use only.
#include "common.h"
#include "xash3d_mathlib.h"
#include "mod_local.h"
#include "pm_local.h"
#include "world.h"
#include "../../vendor/xash3d-fwgs/engine/common/pm_trace.c"
#include "../../src/core/brushes.h"
#include "../../src/core/hl_map.h"
#include "xash_reference.h"

host_parm_t host;
world_static_t world;
const mclipnode16_t box_clipnodes16[6];
const mclipnode32_t box_clipnodes32[6];
void Con_Reportf(const char *f, ...) { (void)f; }
void Host_Error(const char *f, ...) { (void)f; abort(); }
void Matrix4x4_CreateFromEntity(matrix4x4 a, const vec3_t b, const vec3_t c, float d) { abort(); }
void Matrix4x4_TransformPositivePlane(const matrix4x4 a, const vec3_t b, float c, vec3_t d, float *e) { abort(); }
int Mod_HitgroupForStudioHull(int i) { abort(); }
hull_t *Mod_HullForStudio(model_t *a, float b, int c, vec3_t d, vec3_t e, vec3_t f, byte *g, byte *h, int *i, edict_t *j) { abort(); }
msurface_t *PM_TraceSurface(physent_t *a, vec3_t b, vec3_t c) { abort(); }
void SV_ClipPMoveToEntity(physent_t *a, const vec3_t b, vec3_t c, vec3_t d, const vec3_t e, pmtrace_t *f) { abort(); }
void World_TransformAABB(matrix4x4 a, const vec3_t b, const vec3_t c, vec3_t d, vec3_t e) { abort(); }

static playermove_t reference;
static model_t models[512];

void ref_init(const HlMap *map) {
    static const int tree_half[4][3] = {{0, 0, 0}, {16, 16, 36}, {32, 32, 32}, {16, 16, 18}};
    uint32_t planes = map->count[SEC_PLANES], nodes = map->count[SEC_NODES], clips = map->count[SEC_CLIPNODES];
    mplane_t *plane = calloc(planes, sizeof *plane);
    for (uint32_t i = 0; i < planes; ++i) {
        VectorCopy(map->planes[i].normal, plane[i].normal);
        plane[i].dist = map->planes[i].dist;
        plane[i].type = 3;
        for (int k = 0; k < 3; ++k) if (plane[i].normal[k] == 1.0f) plane[i].type = k;
    }
    mclipnode16_t *point = calloc(nodes, sizeof *point), *clip = calloc(clips + 1, sizeof *clip);
    for (uint32_t i = 0; i < nodes; ++i) {
        point[i].planenum = map->nodes[i].plane;
        for (int k = 0; k < 2; ++k) {
            int c = map->nodes[i].child[k];
            point[i].children[k] = c < 0 ? map->leafs[~c].contents : c;
        }
    }
    for (uint32_t i = 0; i < clips; ++i) {
        clip[i].planenum = map->clipnodes[i].plane;
        clip[i].children[0] = map->clipnodes[i].child[0];
        clip[i].children[1] = map->clipnodes[i].child[1];
    }
    Pmove_Init();
    for (uint32_t i = 0; i < map->count[SEC_SUBMODELS]; ++i)
        for (int k = 0; k < 4; ++k) {
            hull_t *h = &models[i].hulls[k];
            int head = map->submodels[i].head[k];
            h->clipnodes16 = k ? clip : point;
            h->planes = plane;
            h->firstclipnode = head < 0 ? 0 : head;
            h->lastclipnode = head < 0 ? 0 : (int)(k ? clips : nodes) - 1;
            for (int j = 0; j < 3; ++j) { h->clip_mins[j] = -tree_half[k][j]; h->clip_maxs[j] = tree_half[k][j]; }
        }
    reference.physents[0].model = &models[0];
    reference.physents[0].solid = SOLID_BSP;
    reference.numphysent = 1;
    for (int i = 0; i < brush_count; ++i) {
        if (!(brushes[i].flags & BRUSH_SOLID)) continue;
        physent_t *e = &reference.physents[reference.numphysent++];
        e->model = &models[brushes[i].model];
        e->solid = SOLID_BSP;
        e->info = i;
        VectorCopy(brushes[i].origin, e->origin);
    }
    reference.physents[0].info = -1;
}

void ref_trace(const float start[3], const float end[3], int size, Trace *out) {
    vec3_t a, b;
    VectorCopy(start, a);
    VectorCopy(end, b);
    reference.usehull = size;
    pmtrace_t t = PM_PlayerTraceExt(&reference, a, b, 0, reference.numphysent, reference.physents, -1, NULL);
    memset(out, 0, sizeof *out);
    out->all_solid = t.allsolid; out->start_solid = t.startsolid;
    out->in_open = t.inopen; out->in_water = t.inwater;
    out->fraction = t.fraction;
    VectorCopy(t.endpos, out->end);
    VectorCopy(t.plane.normal, out->normal);
    out->dist = t.plane.dist;
    out->brush = t.ent < 0 ? -2 : reference.physents[t.ent].info;
}

int ref_stuck(const float p[3], int size) {
    vec3_t a;
    VectorCopy(p, a);
    reference.usehull = size;
    int i = PM_TestPlayerPosition(&reference, a, NULL, NULL);
    return i < 0 ? -2 : reference.physents[i].info;
}
