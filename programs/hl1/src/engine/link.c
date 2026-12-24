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
  entity's box in whole units. Entity records are in slow memory.
- An entity's list is fixed when it is linked; its solidity is checked again
  when it is used, as before.
- Left out: portals, custom solids, group masks, hit boxes, leaf numbers.
*/
#include "server.h"
#include "../platform/plat.h"

typedef struct { int16_t low[3], high[3]; uint8_t kind; } Place;
HL_FAST Place places[MAX_ENTITIES];             // not static: see HL_FAST

static int touching;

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
    touching = 0;
}

static inline int16_t whole(float v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
static inline void widen(const float *low, const float *high, int16_t l[3], int16_t h[3]) {
    for (int i = 0; i < 3; ++i) { l[i] = whole(low[i] - 1); h[i] = whole(high[i] + 1); }
}

HL_HOT int link_next(int after, int kind, const float *low, const float *high) {
    int16_t l[3], h[3];
    widen(low, high, l, h);
    for (const Place *p = &places[after + 1], *end = &places[server.count]; p < end; ++p) {
        if (p->kind != kind || p->low[0] > h[0] || p->high[0] < l[0] || p->low[1] > h[1] || p->high[1] < l[1] ||
            p->low[2] > h[2] || p->high[2] < l[2]) continue;
        int i = (int)(p - places);
        const edict_t *e = edict_num(i);
        if (!e->free && boxes_touch(low, high, e->v.absmin, e->v.absmax)) return i;
    }
    return 0;
}

static Model *brush_model(const edict_t *e) {
    Model *m = model_get(e->v.modelindex);
    return m && m->type == MODEL_BRUSH ? m : NULL;
}

// The brush's tree for a mover of this size, and what to subtract from the mover's position. NULL without a brush model.
static const Hull *brush_hull(const edict_t *e, const float *mins, const float *maxs, float *offset) {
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

void SV_UnlinkEdict(edict_t *e) { places[edict_index(e)].kind = PLACE_NONE; }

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
    Place *p = &places[i];
    p->kind = PLACE_NONE;
    if (!i || e->free) return;
    server.dll.pfnSetAbsBox(e);
    if (e->v.solid == SOLID_NOT && e->v.skin >= CONTENTS_EMPTY) return;     // touches nothing either
    widen(e->v.absmin, e->v.absmax, p->low, p->high);
    p->kind = e->v.solid == SOLID_TRIGGER ? PLACE_TRIGGER : e->v.solid == SOLID_NOT ? PLACE_CONTENTS : PLACE_SOLID;
    if (touch && !touching) {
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

int SV_TruePointContents(const float *p) {
    const Hull *world = trace_hull(0, HULL_POINT);
    int contents = trace_contents(world, world->first, p);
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

void SV_ClipMoveToEntity(edict_t *e, const float *start, const float *mins, const float *maxs, const float *end, trace_t *out) {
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
        vec3_t low, high;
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

static trace_t move(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore,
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
