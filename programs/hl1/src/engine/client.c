/*
client.c - the player in the game: commands, PM_Move and what it touches
The order of the steps follows Xash3D FWGS, engine/server/sv_pmove.c
Copyright (C) 2010 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350: written anew for a single local player.
*/
#include "server.h"
#include "pm_defs.h"
#include "pm_shared.h"
#include "pm_movevars.h"
#include "../platform/plat.h"

// The player moves in steps of STEP_MS at most; everything else once in a frame, unless that is longer than WORLD_MS. Work
// done for each 50 ms would make slow frames slower still.
enum { STEP_MS = 50, WORLD_MS = 100, MAX_MS = 200 };    // a longer frame slows the game down instead
float view_angles[3];
int view_fov = 90;
static float kick[3];
struct Spot go_to;
static uint32_t clock_ms;
static float leftover_ms;

static int add_thing(physent_t *to, const edict_t *e) {
    const Model *m = model_get(e->v.modelindex);
    if (!m) return 0;
    // The other fields stay zero: clearing all of them takes longer than the rest of this.
    to->model = to->studiomodel = NULL;
    to->info = edict_index(e);
    VectorCopy(e->v.origin, to->origin);
    VectorCopy(e->v.angles, to->angles);
    if (e->v.solid == SOLID_NOT || e->v.solid == SOLID_BSP) {
        if (m->type != MODEL_BRUSH) return 0;
        to->model = move_model(m->submodel);
    } else {
        VectorCopy(e->v.mins, to->mins);
        VectorCopy(e->v.maxs, to->maxs);
        if (body_blocks(e)) to->studiomodel = (struct model_s *)e;     // only tells that it has boxes of its own
    }
    to->solid = e->v.solid;
    to->rendermode = e->v.rendermode;
    to->skin = e->v.skin;
    to->movetype = e->v.movetype;
    to->takedamage = (int)e->v.takedamage;
    return 1;
}

static int meet_body(int entity, const float *start, const float *end, const float *half, struct Trace *out, int *group) {
    return body_trace(edict_num(entity), start, end, half, out, group);
}

// For Valve's movement code: steps, and the floor they are on.
static void step_sound(int channel, const char *name, float volume, float falloff, int flags, int pitch) {
    sound_start(edict_num(PLAYER), channel, name, volume, falloff, flags, pitch);
}
static const char *floor_texture(int ground, float *start, float *end) {
    return ground < 0 || ground >= pm.numphysent ? NULL : entity_texture(edict_num(pm.physents[ground].info), start, end);
}

static void look_around(const edict_t *player) {
    vec3_t low, high;
    for (int i = 0; i < 3; ++i) { low[i] = player->v.origin[i] - 256; high[i] = player->v.origin[i] + 256; }
    pm.nummoveent = pm.numvisent = 0;
    pm.numphysent = add_thing(&pm.physents[0], edict_num(0));
    for (int i = 0; (i = link_next(i, PLACE_SOLID, low, high)) && pm.numphysent < MAX_PHYSENTS;) {
        const edict_t *e = edict_num(i);
        if (e == player || e->v.owner == player || (e->v.flags & FL_MONSTERCLIP && e->v.solid == SOLID_BSP) ||
            (e->v.movetype != MOVETYPE_PUSH && e->v.deadflag == DEAD_DEAD) || VectorIsNull(e->v.size)) continue;
        pm.numphysent += add_thing(&pm.physents[pm.numphysent], e);
    }
    for (int i = 0; (i = link_next(i, PLACE_CONTENTS, low, high));) {
        const edict_t *e = edict_num(i);
        if (e->v.solid != SOLID_NOT) continue;
        if (e->v.skin == CONTENTS_LADDER) { if (pm.nummoveent < MAX_MOVEENTS) pm.nummoveent += add_thing(&pm.moveents[pm.nummoveent], e); }
        else if (pm.numphysent < MAX_PHYSENTS) pm.numphysent += add_thing(&pm.physents[pm.numphysent], e);
    }
}

#define EACH_FIELD(copy) \
    copy(flDuckTime) copy(bInDuck) copy(flTimeStepSound) copy(iStepLeft) copy(flFallVelocity) copy(flSwimTime) copy(effects) \
    copy(flags) copy(friction) copy(deadflag) copy(movetype) copy(waterlevel) copy(watertype) \
    copy(iuser1) copy(iuser2) copy(iuser3) copy(iuser4) copy(fuser1) copy(fuser2) copy(fuser3) copy(fuser4)
#define EACH_VECTOR(copy) copy(origin) copy(velocity) copy(basevelocity) copy(view_ofs) copy(movedir) copy(punchangle) \
    copy(vuser1) copy(vuser2) copy(vuser3) copy(vuser4)

static void move_begin(edict_t *e, const usercmd_t *cmd) {
    pm.player_index = 0;
    pm.server = pm.runfuncs = true;
    pm.multiplayer = false;
    pm.frametime = (float)cmd->msec * 0.001f;
    pm.time = (float)(clock_ms + cmd->msec);
#define TO(field) pm.field = e->v.field;
#define TO3(field) VectorCopy(e->v.field, pm.field);
    EACH_FIELD(TO) EACH_VECTOR(TO3)
    VectorCopy(e->v.v_angle, pm.angles);
    pm.usehull = e->v.flags & FL_DUCKING ? 1 : 0;
    pm.gravity = e->v.gravity;
    pm.oldbuttons = e->v.oldbuttons;
    pm.waterjumptime = e->v.teleport_time;
    pm.dead = e->v.health <= 0;
    pm.spectator = 0;
    pm.maxspeed = pm.movevars->maxspeed;
    move_body = meet_body;
    pm.PM_PlaySound = step_sound;
    pm.PM_TraceTexture = floor_texture;
    pm.clientmaxspeed = e->v.maxspeed;
    pm.cmd = *cmd;
    pm.numtouch = 0;
    memcpy(pm.physinfo, player_info, sizeof player_info);
    look_around(e);
    pm.onground = -1;
    if (e->v.flags & FL_ONGROUND) for (int i = 0, on = edict_index(e->v.groundentity); i < pm.numphysent; ++i)
        if (pm.physents[i].info == on) { pm.onground = i; break; }
}

static void move_finish(edict_t *e) {
#define FROM(field) e->v.field = pm.field;
#define FROM3(field) VectorCopy(pm.field, e->v.field);
    EACH_FIELD(FROM) EACH_VECTOR(FROM3)
    e->v.teleport_time = pm.waterjumptime;
    e->v.oldbuttons = pm.cmd.buttons;
    e->v.maxspeed = pm.clientmaxspeed;
    if (pm.onground == -1) e->v.flags &= ~FL_ONGROUND;
    else {
        e->v.flags |= FL_ONGROUND;
        e->v.groundentity = edict_num(pm.physents[pm.onground].info);
    }
    if (!e->v.fixangle) {
        VectorCopy(pm.angles, e->v.v_angle);
        e->v.angles[0] = e->v.v_angle[0] * (-1.0f / 3);
        e->v.angles[1] = e->v.v_angle[1];
        e->v.angles[2] = e->v.v_angle[2];
    }
    set_size(e, pm.player_mins[pm.usehull], pm.player_maxs[pm.usehull], 0);
    pm.runfuncs = false;
}

static void touch_things(edict_t *e) {
    SV_LinkEdict(e, 1);
    vec3_t velocity = Vec3(e->v.velocity);
    for (int i = 0; i < pm.numtouch && !e->free; ++i) {
        const pmtrace_t *t = &pm.touchindex[i];
        edict_t *other = edict_num(pm.physents[t->ent].info);
        if (other->free) continue;              // removed by a touch just before
        trace_t hit = {.allsolid = t->allsolid, .startsolid = t->startsolid, .inopen = t->inopen, .inwater = t->inwater,
                       .fraction = t->fraction, .ent = other, .hitgroup = t->hitgroup};
        VectorCopy(t->endpos, hit.endpos);
        VectorCopy(t->plane.normal, hit.plane.normal);
        hit.plane.dist = t->plane.dist;
        VectorCopy(t->deltavelocity, e->v.velocity);
        SV_Impact(other, e, &hit);
    }
    VectorCopy(velocity, e->v.velocity);
}

void client_command(const MoveInput *in, int ms) {
    edict_t *e = edict_num(PLAYER);
    float seconds = (float)ms * 0.001f, time = (float)(clock_ms + (uint32_t)ms) * 0.001f;
    if (e->free || !e->pvPrivateData) return;
    usercmd_t cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.msec = (byte)ms;
    cmd.forwardmove = in->forward;
    cmd.sidemove = in->side;
    cmd.upmove = in->up;
    cmd.buttons = (unsigned short)in->buttons;
    cmd.impulse = (byte)in->impulse;
    cmd.lightlevel = 128;
    VectorCopy(view_angles, cmd.viewangles);
    server.dll.pfnCmdStart(e, &cmd, (unsigned)random_long(0, 0x7fff));

    SV_UpdateBaseVelocity(e);
    if (!(e->v.flags & FL_BASEVELOCITY)) {      // stepping off a conveyor keeps its speed
        VectorMA(e->v.velocity, 1 + seconds * 0.5f, e->v.basevelocity, e->v.velocity);
        VectorClear(e->v.basevelocity);
    }
    e->v.flags &= ~FL_BASEVELOCITY;
    VectorCopy(e->v.v_angle, pm.oldangles);
    if (!e->v.fixangle) { VectorCopy(cmd.viewangles, e->v.v_angle); }
    VectorClear(e->v.clbasevelocity);
    e->v.button = cmd.buttons;
    if (cmd.impulse) e->v.impulse = cmd.impulse;
    e->v.light_level = cmd.lightlevel;

    server.globals->time = time;
    server.globals->frametime = seconds;
    server.dll.pfnPlayerPreThink(e);
    SV_PlayerRunThink(e, seconds, time);
    if (!VectorIsNull(e->v.basevelocity)) { VectorCopy(e->v.basevelocity, e->v.clbasevelocity); }

    move_begin(e, &cmd);
    PM_Move(&pm, true);
    move_finish(e);
    if (e->v.solid != SOLID_NOT) touch_things(e);
    pm.numtouch = 0;

    server.globals->time = time;
    server.globals->frametime = seconds;
    server.dll.pfnPlayerPostThink(e);
    server.dll.pfnCmdEnd(e);
}

// The game can turn the player's head: all at once, or along with what they stand on.
static void follow_angles(edict_t *e) {
    if (e->v.fixangle == 1) { VectorCopy(e->v.angles, view_angles); }
    if (e->v.fixangle == 2) view_angles[1] = anglemod(view_angles[1] + e->v.avelocity[1]);
    if (e->v.fixangle) e->v.avelocity[1] = 0;
    e->v.fixangle = 0;
}

static void connect(edict_t *e) {
    char reason[128];
    clock_ms = (uint32_t)(server.time * 1000 + 0.5f);
    leftover_ms = 0;
    memset(&go_to, 0, sizeof go_to);
    server.globals->time = server.time;
    e->v.netname = string_alloc("Player");
    server.dll.pfnClientConnect(e, "Player", "loopback", reason);
    VectorClear(kick);
}

void client_spawn(void) {
    edict_t *e = edict_num(PLAYER);
    connect(e);
    server.dll.pfnClientPutInServer(e);
    follow_angles(e);
}

void client_restore(void) {
    edict_t *e = edict_num(PLAYER);
    connect(e);
    follow_angles(e);
}

void client_kick(int axis, float degrees) { kick[axis] = degrees; }

static void settle_kick(float seconds) {
    float size = sqrtf(DotProduct(kick, kick)), less = size - (10 + size * 0.5f) * seconds;
    if (size > 0) VectorScale(kick, less > 0 ? less / size : 0, kick);
}

static void place_player(edict_t *e) {
    VectorCopy(go_to.origin, e->v.origin);
    VectorClear(e->v.velocity);
    VectorClear(view_angles);
    view_angles[1] = go_to.yaw;
    if (go_to.set == 1) e->v.movetype = MOVETYPE_NOCLIP;
    SV_LinkEdict(e, 0);
    go_to.set = 0;
}

void game_frame(const MoveInput *in, float seconds) {
    edict_t *e = edict_num(PLAYER);
    if (go_to.set) place_player(e);
    leftover_ms += seconds * 1000;
    int ms = leftover_ms > 0 ? (int)leftover_ms : 0;
    leftover_ms -= (float)ms;
    if (ms > MAX_MS) ms = MAX_MS;
    settle_kick(seconds);
    MoveInput step = *in;
    while (ms > 0 && !game_events.next_map[0]) {        // an exit ends the frame: nothing may happen twice
        int part = ms > WORLD_MS ? WORLD_MS : ms;
        for (int left = part, one; left > 0 && !game_events.next_map[0]; left -= one) {
            one = left > STEP_MS ? STEP_MS : left;
            client_command(&step, one);
            step.impulse = 0;
            clock_ms += (uint32_t)one;
        }
        physics_frame((float)part * 0.001f);
        follow_angles(e);
        server.time = (float)clock_ms * 0.001f;
        ms -= part;
    }
}

void client_fly(int on) { edict_num(PLAYER)->v.movetype = on ? MOVETYPE_NOCLIP : MOVETYPE_WALK; }

void client_view(float eye[3], float angles[3]) {
    const edict_t *e = edict_num(PLAYER);
    if (valid_edict(view_entity)) {
        VectorCopy(view_entity->v.origin, eye);
        VectorCopy(view_entity->v.angles, angles);
        return;
    }
    VectorAdd(e->v.origin, e->v.view_ofs, eye);
    VectorAdd(view_angles, e->v.punchangle, angles);
    VectorAdd(angles, kick, angles);
    if (e->v.deadflag != DEAD_NO) angles[2] = 80;       // lying on the floor
}
