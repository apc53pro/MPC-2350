/*
body.c - moves against the boxes on a model's bones: which part of a body a shot meets
The rules follow Xash3D FWGS, engine/common/mod_studio.c and engine/server/sv_world.c
Copyright (C) 2007 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350: the boxes are cut directly instead of through trees of planes, and only the last pose is kept.
*/
#include "server.h"
#include "../core/trace.h"
#include "../render/figure.h"
#include "studio.h"

enum { BOXES = 64, STUDIO_TRACE_HITBOX = 512 };
#define GAP (1.0f / 32)                 // a move stops this far from what it hits

typedef struct { float turn[3][4], low[3], high[3]; int group; } BodyBox;     // turn: from the bone's space to the world
static BodyBox boxes[BOXES];
static struct Key {                     // what the boxes were made for
    int entity, serial, sequence, model;
    float time, frame, origin[3], angles[3];
    byte control[4], blend[4];
} made;

void body_new_map(void) { made.entity = 0; }

static const studiohdr_t *tables_of(const edict_t *e) {
    if (e->v.flags & (FL_CLIENT | FL_FAKECLIENT)) return NULL;      // the player's model is not in the program
    const studiohdr_t *h = model_tables(e->v.modelindex);
    return h && h->numhitboxes > 0 ? h : NULL;
}

int body_blocks(const edict_t *e) {
    const studiohdr_t *h = tables_of(e);
    return h && h->flags & STUDIO_TRACE_HITBOX;
}

// Puts the boxes where the entity is now.
static int place(const edict_t *e, const studiohdr_t *h) {
    struct Key now;
    int count = h->numhitboxes < BOXES ? h->numhitboxes : BOXES;
    memset(&now, 0, sizeof now);
    now.entity = edict_index(e); now.serial = e->serialnumber; now.sequence = e->v.sequence; now.model = e->v.modelindex;
    now.time = server.time; now.frame = e->v.frame;
    VectorCopy(e->v.origin, now.origin);
    VectorCopy(e->v.angles, now.angles);
    memcpy(now.control, e->v.controller, 4);
    memcpy(now.blend, e->v.blending, 2);
    if (!memcmp(&now, &made, sizeof now)) return count;
    if (!scene_pose(e)) return 0;
    made = now;
    const mstudiobbox_t *from = (const mstudiobbox_t *)((const byte *)h + h->hitboxindex);
    for (int i = 0; i < count; ++i, ++from) {
        BodyBox *b = &boxes[i];
        memcpy(b->turn, figure_bone[from->bone], sizeof b->turn);
        VectorCopy(from->bbmin, b->low);
        VectorCopy(from->bbmax, b->high);
        b->group = from->group;
    }
    return count;
}

// Can the move come near the entity's box? Parts of a body reach out of it.
static int comes_near(const edict_t *e, const float *start, const float *end, const float *half) {
    float enter = 0, leave = 1;
    for (int k = 0; k < 3; ++k) {
        float size = e->v.absmax[k] - e->v.absmin[k], more = (size > 96 ? size * 0.5f : 48) + half[k];
        float a = start[k] - e->v.absmin[k] + more, room = size + 2 * more, d = end[k] - start[k];
        if (d == 0) { if (a < 0 || a > room) return 0; continue; }
        float first = -a / d, last = (room - a) / d;
        if (first > last) { float t = first; first = last; last = t; }
        if (first > enter) enter = first;
        if (last < leave) leave = last;
    }
    return enter <= leave;
}

// As a move through the box's own tree would find it: fraction, all_solid, start_solid, normal.
static void cut(const BodyBox *b, const float *start, const float *end, const float *half, Trace *t) {
    float a[3], z[3], enter = -1, leave = 1;
    int side = -1, back = 0, outside = 0;
    turn_into((float (*)[4])b->turn, start, a);
    turn_into((float (*)[4])b->turn, end, z);
    memset(t, 0, sizeof *t);
    t->fraction = 1;
    for (int k = 0; k < 3; ++k) {
        float more = fabsf(b->turn[0][k]) * half[0] + fabsf(b->turn[1][k]) * half[1] + fabsf(b->turn[2][k]) * half[2];
        for (int s = 0; s < 2; ++s) {
            float from = s ? b->low[k] - more - a[k] : a[k] - b->high[k] - more, to = s ? b->low[k] - more - z[k] : z[k] - b->high[k] - more;
            if (from >= 0 && to >= 0) return;
            if (from < 0 && to < 0) continue;
            if (from >= 0) {
                float f = (from - GAP) / (from - to);
                outside = 1;
                if (f > enter) { enter = f; side = k; back = s; }
            } else {
                float f = (from + GAP) / (from - to);
                t->in_open = 1;
                if (f < leave) leave = f;
            }
        }
    }
    if (!outside) { t->start_solid = 1; t->all_solid = !t->in_open; return; }
    if (enter >= leave) return;
    t->in_open = 1;
    t->fraction = enter < 0 ? 0 : enter;
    for (int r = 0; r < 3; ++r) t->normal[r] = back ? -b->turn[r][side] : b->turn[r][side];
}

int body_trace(const edict_t *e, const float *start, const float *end, const float *half, Trace *out, int *group) {
    const studiohdr_t *h = tables_of(e);
    if (!h || (!VectorIsNull(half) && !(h->flags & STUDIO_TRACE_HITBOX))) return 0;
    memset(out, 0, sizeof *out);
    out->fraction = 1;
    *group = 0;
    if (!comes_near(e, start, end, half)) return 1;
    int count = place(e, h);
    if (!count) return 0;
    for (int i = 0; i < count; ++i) {
        Trace t;
        cut(&boxes[i], start, end, half, &t);
        if (!t.start_solid && !(t.fraction < out->fraction)) continue;
        int stuck = out->start_solid;
        *out = t;
        if (stuck) out->start_solid = 1;
        *group = boxes[i].group;
    }
    return 1;
}
