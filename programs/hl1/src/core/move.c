// Connects Valve's PM_Move to this program's collision code.
#include "move.h"
#include "assets.h"
#include "trace.h"
#include "valve.h"
#include "mathlib.h"
#include "const.h"
#include "usercmd.h"
#include "pm_defs.h"
#include "pm_shared.h"
#include "pm_movevars.h"

enum { CURRENT_FIRST = -9, CURRENT_LAST = -14 };

playermove_t pm;
static struct movevars_s vars;
static const HlMap *map;
static int (*contents_at)(const float *p);
int (*move_body)(int entity, const float *start, const float *end, const float *half, struct Trace *out, int *group);

static int body_move(const physent_t *e, const float *start, const float *end, Trace *t, int *group) {
    vec3_t half;
    if (!e->studiomodel || !move_body) return 0;
    VectorSubtract(pm.player_maxs[pm.usehull], pm.player_mins[pm.usehull], half);
    VectorScale(half, 0.5f, half);
    return move_body(e->info, start, end, half, t, group);
}

static int model_of(const struct model_s *m) { return (int)((const HlSubmodel *)m - map->submodels); }
struct model_s *move_model(int submodel) { return (struct model_s *)&map->submodels[submodel]; }

static int turned(const physent_t *e) {
    return e->solid == SOLID_BSP && (e->angles[0] != 0 || e->angles[1] != 0 || e->angles[2] != 0);
}

// The entity's tree and what to subtract from the player's position. NULL if the move cannot touch it.
static const Hull *entity_hull(const physent_t *e, const float *start, const float *end, float *offset) {
    const float *low = pm.player_mins[pm.usehull], *high = pm.player_maxs[pm.usehull];
    if (e->model && e->solid == SOLID_NOT && e->skin) return NULL;
    memcpy(offset, e->origin, sizeof(vec3_t));
    if (!e->model) {
        vec3_t mins, maxs;
        VectorSubtract(e->mins, high, mins);
        VectorSubtract(e->maxs, low, maxs);
        return trace_box(mins, maxs);
    }
    if (e->info && !turned(e)) {
        const HlSubmodel *m = (const HlSubmodel *)e->model;
        for (int i = 0; i < 3; ++i) {
            float reach = high[i] + 4, first = start[i] < end[i] ? start[i] : end[i], last = start[i] < end[i] ? end[i] : start[i];
            if (last < m->mins[i] + offset[i] - reach || first > m->maxs[i] + offset[i] + reach) return NULL;
        }
    }
    return trace_hull(model_of(e->model), pm.usehull);
}

static pmtrace_t player_trace(float *start, float *end, int flags, int ignore) {
    pmtrace_t best;
    memset(&best, 0, sizeof best);
    best.fraction = 1;
    best.ent = -1;
    VectorCopy(end, best.endpos);
    for (int i = 0; i < pm.numphysent; ++i) {
        const physent_t *e = &pm.physents[i];
        vec3_t offset, a, b;
        float m[3][4];
        const Hull *h;
        Trace t;
        if (i && flags & PM_WORLD_ONLY) break;
        if (i == ignore || (flags & PM_GLASS_IGNORE && e->rendermode != kRenderNormal) ||
            (flags & PM_STUDIO_IGNORE && e->studiomodel)) continue;
        int turn = turned(e), group = 0;
        if (!body_move(e, start, end, &t, &group)) {
            if (!(h = entity_hull(e, start, end, offset))) continue;
            if (turn) {
                turn_matrix(e->angles, offset, m);
                turn_into(m, start, a);
                turn_into(m, end, b);
            } else {
                VectorSubtract(start, offset, a);
                VectorSubtract(end, offset, b);
            }
            trace_hull_move(h, a, b, &t);
        }
        if (t.all_solid) t.start_solid = 1;
        if (t.start_solid) t.fraction = 0;
        if (!(t.fraction < best.fraction)) continue;
        memset(&best, 0, sizeof best);
        best.allsolid = t.all_solid; best.startsolid = t.start_solid;
        best.inopen = t.in_open; best.inwater = t.in_water;
        best.fraction = t.fraction;
        best.ent = i;
        best.hitgroup = group;
        if (t.start_solid) { VectorCopy(end, best.endpos); continue; }
        for (int k = 0; k < 3; ++k) best.endpos[k] = start[k] + t.fraction * (end[k] - start[k]);
        if (turn) for (int k = 0; k < 3; ++k) best.plane.normal[k] = DotProduct(t.normal, m[k]);
        else VectorCopy(t.normal, best.plane.normal);
        best.plane.dist = DotProduct(best.endpos, best.plane.normal);
    }
    return best;
}

static int test_position(float *p, pmtrace_t *trace) {
    if (trace) *trace = player_trace(pm.origin, pm.origin, 0, -1);
    for (int i = 0; i < pm.numphysent; ++i) {
        const physent_t *e = &pm.physents[i];
        vec3_t offset, q;
        Trace t;
        int group;
        if (body_move(e, p, p, &t, &group)) {
            if (t.start_solid) return i;
            continue;
        }
        const Hull *h = entity_hull(e, p, p, offset);
        if (!h) continue;
        if (turned(e)) {
            float m[3][4];
            turn_matrix(e->angles, offset, m);
            turn_into(m, p, q);
        } else VectorSubtract(p, offset, q);
        if (trace_contents(h, h->first, q) == CONTENTS_SOLID) return i;
    }
    return -1;
}

static int point_contents(float *p, int *exact) {
    int contents = contents_at(p);
    if (exact) *exact = contents;
    // Moving water counts as water.
    return contents <= CURRENT_FIRST && contents >= CURRENT_LAST ? CONTENTS_WATER : contents;
}

static int true_contents(float *p) {
    const Hull *h = trace_hull(0, HULL_POINT);
    return trace_contents(h, h->first, p);
}
static int hull_contents(struct hull_s *hull, int node, float *p) {
    return trace_contents((const Hull *)hull, node, p);
}
static void *hull_for(physent_t *e, float *offset) {
    memcpy(offset, e->origin, sizeof(vec3_t));
    return (void *)trace_hull(model_of(e->model), pm.usehull);
}
static int model_type(struct model_s *m) { (void)m; return 0; }     // always a brush model
static void model_bounds(struct model_s *m, float *mins, float *maxs) {
    memcpy(mins, ((const HlSubmodel *)m)->mins, sizeof(vec3_t));
    memcpy(maxs, ((const HlSubmodel *)m)->maxs, sizeof(vec3_t));
}
static float trace_model(physent_t *e, float *start, float *end, trace_t *out) {
    Trace t;
    float a[3], b[3];
    for (int i = 0; i < 3; ++i) { a[i] = start[i] - e->origin[i]; b[i] = end[i] - e->origin[i]; }
    trace_hull_move(trace_hull(model_of(e->model), HULL_POINT), a, b, &t);
    memset(out, 0, sizeof *out);
    out->allsolid = t.all_solid; out->startsolid = t.start_solid;
    out->fraction = t.fraction;
    memcpy(out->plane.normal, t.normal, sizeof out->plane.normal);
    out->plane.dist = t.dist;
    for (int i = 0; i < 3; ++i) out->endpos[i] = start[i] + t.fraction * (end[i] - start[i]);
    return t.fraction;
}

int32 random_long(int32 low, int32 high) {
    static uint32_t seed = 1;
    seed = seed * 1664525u + 1013904223u;
    return high <= low ? low : low + (int32)((seed >> 8) % (uint32_t)(high - low + 1));
}

const char *info_value(const char *s, const char *key) {      // \name\value\name\value
    static char value[64];
    size_t length = strlen(key);
    value[0] = 0;
    while (*s == '\\') {
        const char *name = s + 1, *from = strchr(name, '\\');
        if (!from) break;
        size_t n = 0;
        for (s = from + 1; *s && *s != '\\'; ++s) if (n < sizeof value - 1) value[n++] = *s;
        value[n] = 0;
        if ((size_t)(from - name) == length && !strncmp(name, key, length)) return value;
        value[0] = 0;
    }
    return value;
}

// The engine sets PM_PlaySound and PM_TraceTexture; the tests move without sound.
static void no_print(char *format, ...) { (void)format; }
static void no_print_at(int index, char *format, ...) { (void)index; (void)format; }
static void no_particle(float *p, int color, float life, int z, int v) { (void)p; (void)color; (void)life; (void)z; (void)v; }
static void stuck_touch(int hit, pmtrace_t *t) {
    for (int i = 0; i < pm.numtouch; ++i) if (pm.touchindex[i].ent == hit) return;
    if (pm.numtouch >= MAX_PHYSENTS) return;
    VectorCopy(pm.velocity, t->deltavelocity);
    t->ent = hit;
    pm.touchindex[pm.numtouch++] = *t;
}
static double clock_seconds(void) { return pm.time * 0.001; }
static int file_size(char *name) { uint32_t bytes; return asset_find(name, &bytes) ? (int)bytes : 0; }
static byte *file_open(char *name, int hunk, int *size) {       // read in place
    uint32_t bytes = 0;
    const void *file = asset_find(name, &bytes);
    (void)hunk;
    if (size) *size = (int)bytes;
    return (byte *)file;
}
static void no_free(void *p) { (void)p; }
static char *file_line(byte *file, int size, int *at, char *to, int max) {
    int n = 0;
    if (!file || *at >= size || max < 2) return NULL;
    while (*at < size && n < max - 1) if ((to[n++] = (char)file[(*at)++]) == '\n') break;
    to[n] = 0;
    return to;
}
static void no_sound(int channel, const char *name, float volume, float falloff, int flags, int pitch) {
    (void)channel; (void)name; (void)volume; (void)falloff; (void)flags; (void)pitch;
}
static const char *no_texture(int ground, float *start, float *end) { (void)ground; (void)start; (void)end; return NULL; }

void move_init(const HlMap *m, int (*contents)(const float *p)) {
    static int started;
    map = m;
    contents_at = contents;
    trace_init(m);
    memset(&pm, 0, sizeof pm);
    vars = (struct movevars_s){.gravity = 800, .stopspeed = 100, .maxspeed = 320, .spectatormaxspeed = 500,
        .accelerate = 10, .airaccelerate = 10, .wateraccelerate = 10, .friction = 4, .edgefriction = 2,
        .waterfriction = 1, .entgravity = 1, .bounce = 1, .stepsize = 18, .maxvelocity = 2000, .footsteps = 1};
    pm.movevars = &vars;
    for (int i = 0; i < 4; ++i) {
        const Hull *h = trace_hull(0, i);
        memcpy(pm.player_mins[i], h->mins, sizeof(vec3_t));
        memcpy(pm.player_maxs[i], h->maxs, sizeof(vec3_t));
    }
    pm.PM_Info_ValueForKey = info_value;
    pm.PM_Particle = no_particle;
    pm.PM_TestPlayerPosition = test_position;
    pm.Con_NPrintf = no_print_at;
    pm.Con_DPrintf = pm.Con_Printf = no_print;
    pm.Sys_FloatTime = clock_seconds;
    pm.PM_StuckTouch = stuck_touch;
    pm.PM_PointContents = point_contents;
    pm.PM_TruePointContents = true_contents;
    pm.PM_HullPointContents = hull_contents;
    pm.PM_PlayerTrace = player_trace;
    pm.RandomLong = random_long;
    pm.PM_GetModelType = model_type;
    pm.PM_GetModelBounds = model_bounds;
    pm.PM_HullForBsp = hull_for;
    pm.PM_TraceModel = trace_model;
    pm.COM_FileSize = file_size;
    pm.COM_LoadFile = file_open;
    pm.COM_FreeFile = no_free;
    pm.memfgets = file_line;
    pm.PM_PlaySound = no_sound;
    pm.PM_TraceTexture = no_texture;

    if (!started) PM_Init(&pm);         // it refuses to run twice
    started = 1;
}
