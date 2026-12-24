#include "static_player.h"
#include "../../src/core/brushes.h"
#include "../../src/core/text_scan.h"
#include "../../src/core/trace.h"
#include "../../src/core/valve.h"
#include "mathlib.h"
#include "const.h"
#include "usercmd.h"
#include "pm_defs.h"
#include "pm_shared.h"
#include "pm_movevars.h"

static const HlMap *map;
static float leftover_ms;

static void add(physent_t *e, const HlBrush *b, int info) {
    memset(e, 0, sizeof *e);
    e->model = move_model(b ? b->model : 0);
    e->solid = !b || b->flags & BRUSH_SOLID ? SOLID_BSP : SOLID_NOT;
    if (b) { memcpy(e->origin, b->origin, sizeof e->origin); e->skin = b->contents; }
    e->movetype = b ? MOVETYPE_PUSH : MOVETYPE_NONE;
    e->info = info;
}

void static_init(const HlMap *m) {
    map = m;
    move_init(m, trace_point);
    add(&pm.physents[0], NULL, 0);
    pm.numphysent = 1;
    for (int i = 0; i < brush_count; ++i) {
        const HlBrush *b = &brushes[i];
        if (b->flags & BRUSH_LADDER) {
            if (pm.nummoveent < MAX_MOVEENTS) add(&pm.moveents[pm.nummoveent++], b, i + 1);
        } else if (b->flags & (BRUSH_SOLID | BRUSH_LIQUID) && pm.numphysent < MAX_PHYSENTS)
            add(&pm.physents[pm.numphysent++], b, i + 1);
    }
}

int static_trace(const float start[3], const float end[3], int size, float *fraction, float normal[3]) {
    pm.usehull = size;
    pmtrace_t t = pm.PM_PlayerTrace((float *)start, (float *)end, 0, -1);
    *fraction = t.fraction;
    memcpy(normal, t.plane.normal, sizeof(vec3_t));
    return t.ent < 0 ? -2 : pm.physents[t.ent].info - 1;
}

int move_spawn(Player *p) {
    char text[64];
    memset(p, 0, sizeof *p);
    p->eye = 28;
    if (!map_entity_value(map, "info_player_start", "origin", text, sizeof text)) return 0;
    scan_vector(text, p->origin);
    if (map_entity_value(map, "info_player_start", "angle", text, sizeof text)) p->angles[1] = (float)scan_int(text);
    else if (map_entity_value(map, "info_player_start", "angles", text, sizeof text)) scan_vector(text, p->angles);
    p->angles[0] = p->angles[2] = 0;
    pm.flags = 0;
    pm.usehull = 0;
    pm.bInDuck = false;
    pm.flDuckTime = 0;
    pm.oldbuttons = 0;
    pm.onground = -1;
    VectorClear(pm.basevelocity);
    VectorClear(pm.punchangle);
    leftover_ms = 0;
    return 1;
}

static void step(Player *p, const MoveInput *in, int ms) {
    pm.server = true;
    pm.multiplayer = pm.runfuncs = false;
    pm.frametime = (float)ms * 0.001f;
    memcpy(pm.origin, p->origin, sizeof pm.origin);
    memcpy(pm.velocity, p->velocity, sizeof pm.velocity);
    memcpy(pm.angles, p->angles, sizeof pm.angles);
    pm.view_ofs[2] = p->eye;
    pm.gravity = pm.friction = 1;
    pm.movetype = p->fly ? MOVETYPE_NOCLIP : MOVETYPE_WALK;
    pm.maxspeed = pm.movevars->maxspeed;
    memset(&pm.cmd, 0, sizeof pm.cmd);
    pm.cmd.msec = (byte)ms;
    memcpy(pm.cmd.viewangles, p->angles, sizeof pm.cmd.viewangles);
    pm.cmd.forwardmove = in->forward;
    pm.cmd.sidemove = in->side;
    pm.cmd.upmove = in->up;
    pm.cmd.buttons = (unsigned short)in->buttons;
    PM_Move(&pm, true);
    pm.time += (float)ms;
    pm.oldbuttons = pm.cmd.buttons;
    memcpy(p->origin, pm.origin, sizeof p->origin);
    memcpy(p->velocity, pm.velocity, sizeof p->velocity);
    p->eye = pm.view_ofs[2];
    p->hull = pm.usehull;
    p->on_ground = pm.onground != -1;
    p->water_level = pm.waterlevel;
}

void move_player(Player *p, const MoveInput *in, float seconds) {
    leftover_ms += seconds * 1000.0f;
    int ms = leftover_ms > 0 ? (int)leftover_ms : 0;
    leftover_ms -= (float)ms;
    while (ms > 0) {
        int part = ms < 50 ? ms : 50;
        step(p, in, part);
        ms -= part;
    }
}
