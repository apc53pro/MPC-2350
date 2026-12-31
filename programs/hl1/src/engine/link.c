/*
link.c - moves and point tests against the world and every linked entity
Adapted from Xash3D FWGS, engine/server/sv_world.c
Copyright (C) 2008 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350:
- Instead of a tree of linked lists, a flat table in on-chip memory holds each
  entity's box in whole units, and bits say which entities reach into each strip
  of the map. Entity records are in slow memory.
- An entity's list is fixed when it is linked; its solidity is checked again
  when it is used, as before.
- Left out: portals, custom solids, group masks, leaf numbers.
*/
#include "server.h"
#include "../platform/plat.h"

typedef struct { int16_t low[3], high[3]; uint8_t kind; } Place;
HL_FAST Place places[MAX_ENTITIES];             // not static: see HL_FAST
// A bit for each entity: is it of this kind, and does it reach into this strip of 256 units, across the map and along it?
enum { STRIPS = 32, KINDS = 4, WORDS = (MAX_ENTITIES + 31) / 32 };
HL_FAST uint32_t place_kinds[KINDS][WORDS], place_strips[2][STRIPS][WORDS];

static int touching;
static struct { float at[3]; int contents; } kept_contents[512];       // of the world at some points; 0: none there

typedef struct {
    vec3_t low, high;                           // around the whole move
    const float *mins, *maxs, *start, *end;
    const float *wide_mins, *wide_maxs;         // used against monsters
    trace_t trace;
    int type, ignore_glass, monster_clip;
    edict_t *ignore;
} Move;

_Static_assert(offsetof(Trace, fraction) == offsetof(trace_t, fraction) && offsetof(Trace, end) == offsetof(trace_t, endpos) &&
               offsetof(Trace, normal) == offsetof(trace_t, plane) && offsetof(Trace, brush) == offsetof(trace_t, ent) &&
               sizeof(Trace) <= sizeof(trace_t), "a Trace is the start of a trace_t");

void link_new_map(void) {
    memset(places, 0, sizeof places);
    memset(place_kinds, 0, sizeof place_kinds);
    memset(place_strips, 0, sizeof place_strips);
    memset(kept_contents, 0, sizeof kept_contents);
    touching = 0;
}

static inline int16_t whole(float v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
static inline void widen(const float *low, const float *high, int16_t l[3], int16_t h[3]) {
    for (int i = 0; i < 3; ++i) { l[i] = whole(low[i] - 1); h[i] = whole(high[i] + 1); }
}

static inline int strip(int at) { return at < -4096 ? 0 : at > 4095 ? STRIPS - 1 : (at + 4096) >> 8; }

HL_HOT static void place_forget(int i) {
    Place *p = &places[i];
    uint32_t bit = 1u << (i & 31);
    if (p->kind == PLACE_NONE) return;
    for (int k = 0; k < 2; ++k)
        for (int s = strip(p->low[k]), last = strip(p->high[k]); s <= last; ++s) place_strips[k][s][i >> 5] &= ~bit;
    place_kinds[p->kind - 1][i >> 5] &= ~bit;
    p->kind = PLACE_NONE;
}
HL_HOT static void place_put(int i, int kind, const float *low, const float *high) {
    Place *p = &places[i];
    uint32_t bit = 1u << (i & 31);
    widen(low, high, p->low, p->high);
    for (int k = 0; k < 2; ++k)
        for (int s = strip(p->low[k]), last = strip(p->high[k]); s <= last; ++s) place_strips[k][s][i >> 5] |= bit;
    place_kinds[kind - 1][i >> 5] |= bit;
    p->kind = (uint8_t)kind;
}

HL_HOT int link_next(int after, int kind, const float *low, const float *high) {
    int16_t l[3], h[3];
    widen(low, high, l, h);
    int x0 = strip(l[0]), x1 = strip(h[0]), y0 = strip(l[1]), y1 = strip(h[1]), i = after + 1;
    uint32_t mask = ~0u << (i & 31);
    for (int w = i >> 5, end = (server.count + 31) >> 5; w < end; ++w, mask = ~0u) {
        uint32_t of_kind = mask, in_x = 0, in_y = 0;
        if (!(of_kind &= place_kinds[kind - 1][w])) continue;
        for (int s = x0; s <= x1; ++s) in_x |= place_strips[0][s][w];
        if (!(of_kind &= in_x)) continue;
        for (int s = y0; s <= y1; ++s) in_y |= place_strips[1][s][w];
        for (of_kind &= in_y; of_kind; of_kind &= of_kind - 1) {
            i = w * 32 + __builtin_ctz(of_kind);
            const Place *p = &places[i];
            if (p->low[0] > h[0] || p->high[0] < l[0] || p->low[1] > h[1] || p->high[1] < l[1] || p->low[2] > h[2] || p->high[2] < l[2]) continue;
            const edict_t *e = edict_num(i);
            if (!e->free && boxes_touch(low, high, e->v.absmin, e->v.absmax)) return i;
        }
    }
    return 0;
}

// All of them that have one of these flags, whether anything collides with them or not; flags 0: all. Returns how many.
HL_HOT int link_list(uint16_t *out, const float *low, const float *high, int flags) {
    int16_t l[3], h[3];
    int n = 0;
    widen(low, high, l, h);
    int x0 = strip(l[0]), x1 = strip(h[0]), y0 = strip(l[1]), y1 = strip(h[1]);
    for (int w = 0, end = (server.count + 31) >> 5; w < end; ++w) {
        uint32_t in_x = 0, in_y = 0;
        for (int s = x0; s <= x1; ++s) in_x |= place_strips[0][s][w];
        for (int s = y0; in_x && s <= y1; ++s) in_y |= place_strips[1][s][w];
        for (uint32_t in = in_x & in_y; in; in &= in - 1) {
            int i = w * 32 + __builtin_ctz(in);
            const Place *p = &places[i];
            if (p->low[0] > h[0] || p->high[0] < l[0] || p->low[1] > h[1] || p->high[1] < l[1] || p->low[2] > h[2] || p->high[2] < l[2]) continue;
            const edict_t *e = edict_num(i);
            if ((!flags || e->v.flags & flags) && !e->free && boxes_touch(low, high, e->v.absmin, e->v.absmax)) out[n++] = (uint16_t)i;
        }
    }
    return n;
}

int link_box(int i, float low[3], float high[3]) {
    const Place *p = &places[i];
    for (int k = 0; k < 3; ++k) { low[k] = p->low[k]; high[k] = p->high[k]; }
    return p->kind != PLACE_NONE;
}

static Model *brush_model(const edict_t *e) {
    Model *m = model_get(e->v.modelindex);
    return m && m->type == MODEL_BRUSH ? m : NULL;
}

// The brush's tree for a mover of this size, and what to subtract from the mover's position. NULL without a brush model.
HL_HOT static const Hull *brush_hull(const edict_t *e, const float *mins, const float *maxs, float *offset) {
    const Model *m = brush_model(e);
    if (!m) return NULL;
    float width = maxs[0] - mins[0];
    const Hull *h;
    if (width <= 8) {
        h = trace_hull(m->submodel, HULL_POINT);
        VectorCopy(e->v.origin, offset);
    } else {
        h = trace_hull(m->submodel, width > 36 ? HULL_LARGE : maxs[2] - mins[2] <= 36 ? HULL_CROUCH : HULL_STAND);
        for (int i = 0; i < 3; ++i) offset[i] = h->mins[i] - mins[i] + e->v.origin[i];
    }
    return h;
}

// Is the point, belonging to a mover of this size, inside the brush? Its contents if so, or CONTENTS_EMPTY.
static int brush_contents(const edict_t *e, const float *p, const float *mins, const float *maxs) {
    vec3_t offset, q;
    const Hull *h = brush_hull(e, mins, maxs, offset);
    if (!h) return CONTENTS_EMPTY;
    if (VectorIsNull(e->v.angles)) { VectorSubtract(p, offset, q); }
    else {
        float m[3][4];
        turn_matrix(e->v.angles, offset, m);
        turn_into(m, p, q);
    }
    return trace_contents(h, h->first, q);
}

void SV_UnlinkEdict(edict_t *e) { place_forget(edict_index(e)); }

static void touch_triggers(edict_t *e) {
    // The game may move or remove either entity, or add some, at each call.
    for (int i = 0; !e->free && (i = link_next(i, PLACE_TRIGGER, e->v.absmin, e->v.absmax));) {
        edict_t *t = edict_num(i);
        if (t == e || t->v.solid != SOLID_TRIGGER) continue;
        if (brush_model(t) && brush_contents(t, e->v.origin, e->v.mins, e->v.maxs) != CONTENTS_SOLID) continue;
        server.globals->time = server.time;
        server.dll.pfnTouch(t, e);
    }
}

void SV_LinkEdict(edict_t *e, int touch) {
    int i = edict_index(e);
    place_forget(i);
    if (!i || e->free) return;
    server.dll.pfnSetAbsBox(e);
    int solid = e->v.solid, kind = solid == SOLID_TRIGGER ? PLACE_TRIGGER : solid != SOLID_NOT ? PLACE_SOLID : e->v.skin < CONTENTS_EMPTY ? PLACE_CONTENTS : PLACE_PASSIVE;
    if (solid != SOLID_BSP && !VectorIsNull(e->v.angles) && brush_model(e)) {
        // The game turns the box only of what is solid. The rest is drawn turned too, so its place holds it at any angle.
        float square = 0;
        vec3_t low, high;
        for (int k = 0; k < 3; ++k) { float a = fabsf(e->v.mins[k]), b = fabsf(e->v.maxs[k]), far = a > b ? a : b; square += far * far; }
        float reach = sqrtf(square) + 1;
        for (int k = 0; k < 3; ++k) { low[k] = e->v.origin[k] - reach; high[k] = e->v.origin[k] + reach; }
        place_put(i, kind, low, high);
    } else place_put(i, kind, e->v.absmin, e->v.absmax);
    if (touch && !touching && kind != PLACE_PASSIVE) {
        touching = 1;
        touch_triggers(e);
        touching = 0;
    }
}

static int rank(int contents) {                 // which of two overlapping kinds counts
    static const uint8_t ranks[15] = {[1] = 12, [2] = 1, [3] = 9, [4] = 10, [5] = 11, [8] = 3, [9] = 4, [10] = 5, [11] = 6, [12] = 7, [13] = 8, [14] = 2};
    int i = -1 - contents;
    return i == 0 ? 0 : i > 0 && i < 15 && ranks[i] ? ranks[i] : 13;
}

// Things at rest ask for the same points in every frame.
static int world_contents(const float *p) {
    uint32_t bits[3];
    memcpy(bits, p, sizeof bits);
    uint32_t hash = (bits[0] * 31 + bits[1]) * 31 + bits[2];
    typeof(&kept_contents[0]) k = &kept_contents[(hash ^ hash >> 11 ^ hash >> 20) % 512];
    if (k->contents && !memcmp(k->at, p, sizeof k->at)) return k->contents;
    const Hull *world = trace_hull(0, HULL_POINT);
    memcpy(k->at, p, sizeof k->at);
    return k->contents = trace_contents(world, world->first, p);
}

int SV_TruePointContents(const float *p) {
    int contents = world_contents(p);
    for (int i = 0; (i = link_next(i, PLACE_CONTENTS, p, p));) {
        const edict_t *e = edict_num(i);
        if (e->v.solid == SOLID_NOT && brush_contents(e, p, vec3_origin, vec3_origin) != CONTENTS_EMPTY &&
            rank(e->v.skin) > rank(contents)) contents = e->v.skin;
    }
    return contents;
}

int SV_PointContents(const float *p) {
    int contents = SV_TruePointContents(p);
    return contents <= CONTENTS_CURRENT_0 && contents >= CONTENTS_CURRENT_DOWN ? CONTENTS_WATER : contents;
}

HL_HOT void SV_ClipMoveToEntity(edict_t *e, const float *start, const float *mins, const float *maxs, const float *end, trace_t *out) {
    vec3_t offset, a, b;
    float m[3][4];
    const Hull *h;
    int turned = 0;
    out->hitgroup = 0;
    out->ent = NULL;
    if (e->v.solid == SOLID_BSP) {
        if (!(h = brush_hull(e, mins, maxs, offset))) {
            memset(out, 0, sizeof *out);
            out->fraction = 1;
            VectorCopy(end, out->endpos);
            return;
        }
        turned = !VectorIsNull(e->v.angles);
    } else {
        vec3_t low, high, half;
        VectorSubtract(maxs, mins, half);
        VectorScale(half, 0.5f, half);
        if (!(server.globals->trace_flags & FTRACE_SIMPLEBOX && VectorIsNull(half)) && body_trace(e, start, end, half, (Trace *)out, &out->hitgroup)) {
            out->ent = NULL;
            for (int i = 0; i < 3; ++i) out->endpos[i] = start[i] + out->fraction * (end[i] - start[i]);
            out->plane.dist = DotProduct(out->endpos, out->plane.normal);
            if (out->fraction < 1 || out->startsolid) out->ent = e;
            return;
        }
        VectorSubtract(e->v.mins, maxs, low);
        VectorSubtract(e->v.maxs, mins, high);
        h = trace_box(low, high);
        VectorCopy(e->v.origin, offset);
    }
    if (turned) {
        turn_matrix(e->v.angles, offset, m);
        turn_into(m, start, a);
        turn_into(m, end, b);
    } else {
        VectorSubtract(start, offset, a);
        VectorSubtract(end, offset, b);
    }
    trace_hull_move(h, a, b, (Trace *)out);
    out->ent = NULL;
    if (out->fraction != 1) {
        for (int i = 0; i < 3; ++i) out->endpos[i] = start[i] + out->fraction * (end[i] - start[i]);
        if (turned) {
            vec3_t n = Vec3(out->plane.normal);
            for (int i = 0; i < 3; ++i) out->plane.normal[i] = n[0] * m[i][0] + n[1] * m[i][1] + n[2] * m[i][2];
            out->plane.dist += out->plane.normal[0] * m[0][3] + out->plane.normal[1] * m[1][3] + out->plane.normal[2] * m[2][3];
        } else out->plane.dist = DotProduct(out->endpos, out->plane.normal);
    } else VectorCopy(end, out->endpos);
    if (out->fraction < 1 || out->startsolid) out->ent = e;
}

static int may_hit(const Move *c, const edict_t *e) {
    const edict_t *mover = c->ignore;
    if (e == mover || e->v.solid == SOLID_NOT || e->v.solid == SOLID_TRIGGER) return 0;
    if (e->v.solid == SOLID_BSP) {
        // func_monsterclip stops only monsters that ask for it.
        if (e->v.flags & FL_MONSTERCLIP && !c->monster_clip) return 0;
    } else if (c->type == TRACE_NO_MONSTERS && e->v.movetype != MOVETYPE_PUSHSTEP) return 0;
    if (c->ignore_glass && e->v.rendermode != kRenderNormal && !(e->v.flags & FL_WORLDBRUSH) && brush_model(e)) return 0;
    if (valid_edict(mover)) {
        // An item given to the player would otherwise be stuck in them.
        if (mover->v.solid == SOLID_TRIGGER && e->v.flags & (FL_CLIENT | FL_FAKECLIENT)) return 0;
        if (!VectorIsNull(mover->v.size) && VectorIsNull(e->v.size)) return 0;
        if (e->v.owner == mover || mover->v.owner == e) return 0;
    }
    return 1;
}

HL_HOT static trace_t move(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore,
                    int monster_clip, int only_world_brushes) {
    static const vec3_t missile_mins = {-15, -15, -15}, missile_maxs = {15, 15, 15};
    Move c;
    SV_ClipMoveToEntity(edict_num(0), start, mins, maxs, end, &c.trace);
    if (c.trace.fraction != 0) {
        float fraction = c.trace.fraction;
        vec3_t stop = Vec3(c.trace.endpos);     // entities matter only up to where the world stops the move
        c.trace.fraction = 1;
        c.start = start; c.end = stop; c.mins = mins; c.maxs = maxs;
        c.type = type & 0xff;
        c.ignore_glass = type >> 8;
        c.monster_clip = monster_clip;
        c.ignore = ignore ? ignore : edict_num(0);
        c.wide_mins = c.type == TRACE_MISSILE ? missile_mins : mins;
        c.wide_maxs = c.type == TRACE_MISSILE ? missile_maxs : maxs;
        for (int i = 0; i < 3; ++i) {
            int up = stop[i] > start[i];
            c.low[i] = (up ? start[i] : stop[i]) + c.wide_mins[i] - 1;
            c.high[i] = (up ? stop[i] : start[i]) + c.wide_maxs[i] + 1;
        }
        for (int i = 0; !c.trace.allsolid && (i = link_next(i, PLACE_SOLID, c.low, c.high));) {
            edict_t *e = edict_num(i);
            trace_t t;
            if (only_world_brushes ? e->v.solid != SOLID_BSP || e == c.ignore || !(e->v.flags & FL_WORLDBRUSH) : !may_hit(&c, e)) continue;
            int monster = e->v.flags & FL_MONSTER;
            SV_ClipMoveToEntity(e, start, monster ? c.wide_mins : mins, monster ? c.wide_maxs : maxs, stop, &t);
            if (t.allsolid || t.startsolid || t.fraction < c.trace.fraction) {
                int stuck = c.trace.startsolid;
                c.trace = t;
                c.trace.ent = e;
                if (stuck) c.trace.startsolid = 1;
            }
        }
        c.trace.fraction *= fraction;
    }
    trace_to_globals(&c.trace);
    return c.trace;
}

trace_t SV_Move(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore, int monster_clip) {
    return move(start, mins, maxs, end, type, ignore, monster_clip, 0);
}
trace_t SV_MoveNoEnts(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore) {
    return move(start, mins, maxs, end, type, ignore, 0, 1);
}

void trace_to_globals(const trace_t *t) {
    globalvars_t *g = server.globals;
    g->trace_allsolid = (float)t->allsolid;
    g->trace_startsolid = (float)t->startsolid;
    g->trace_fraction = t->fraction;
    g->trace_plane_dist = t->plane.dist;
    g->trace_inopen = (float)t->inopen;
    g->trace_inwater = (float)t->inwater;
    VectorCopy(t->endpos, g->trace_endpos);
    VectorCopy(t->plane.normal, g->trace_plane_normal);
    g->trace_hitgroup = t->hitgroup;
    g->trace_flags = 0;
    g->trace_ent = valid_edict(t->ent) ? t->ent : edict_num(0);
}

void set_size(edict_t *e, const float *mins, const float *maxs, int relink) {
    int backwards = mins[0] > maxs[0] || mins[1] > maxs[1] || mins[2] > maxs[2];
    if (!backwards) {
        VectorCopy(mins, e->v.mins);
        VectorCopy(maxs, e->v.maxs);
        VectorSubtract(maxs, mins, e->v.size);
    }
    if (relink) SV_LinkEdict(e, 0);
}
