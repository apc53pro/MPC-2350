// What the renderer needs from the entities: brush models where they are now, and the models of people, monsters and items.
// A model that is not in the program is a box.
#include "server.h"
#include "../core/brushes.h"
#include "../render/draw.h"
#include "../render/figure.h"
#include "../render/sprite.h"
#include "studio.h"
#include "../render/surfcache.h"
#include "../render/world.h"
#include "../sound/sound.h"

enum { STEP_MS = 100, JUMP = 64 };
// The game moves monsters ten times a second. They are drawn on the way from the last place to the next one.
static struct Track { float from[3], to[3], yaw_from, yaw_to, start; int serial, sequence; float played, lit_at[3], lit_time; uint32_t light; } tracks[MAX_ENTITIES];

void scene_new_map(void) {
    memset(tracks, 0, sizeof tracks);
    for (int i = 0; i < MAX_ENTITIES; ++i) tracks[i].serial = -1;
    figure_new_map();
    effects_new_map();
}

// ---- The ends of guns, and what animations let off there.

static Figure held_figure;
static int held_shown;

// The figure is where the entity is drawn. number: from 0; below 0 or without that attachment, the middle.
static int attachment(const Figure *f, const studiohdr_t *h, int number, float place[3]) {
    if (!h || number < 0 || number >= h->numattachments) return 0;
    const mstudioattachment_t *a = (const mstudioattachment_t *)((const byte *)h + h->attachmentindex) + number;
    if (a->bone < 0 || a->bone >= 128) return 0;
    figure_pose(f);
    for (int k = 0; k < 3; ++k)
        place[k] = figure_bone[a->bone][k][0] * a->org[0] + figure_bone[a->bone][k][1] * a->org[1] + figure_bone[a->bone][k][2] * a->org[2] + figure_bone[a->bone][k][3];
    return 1;
}

static const studiohdr_t *held_tables(void) { return model_tables(model_index(string_text(edict_num(PLAYER)->v.viewmodel))); }

static void fill_figure(Figure *f, const edict_t *e, int file) {
    memset(f, 0, sizeof *f);
    VectorCopy(e->v.origin, f->origin);
    VectorCopy(e->v.angles, f->angles);
    f->file = file;
    f->sequence = e->v.sequence;
    f->frame = e->v.frame;
    f->ahead = (server.time - e->v.animtime) * e->v.framerate;
    if (!e->v.animtime || f->ahead < 0) f->ahead = 0;
    f->body = e->v.body;
    f->skin = e->v.skin;
    memcpy(f->control, e->v.controller, 4);
    f->blend = e->v.blending[0];
}

int scene_attachment(int entity, int number, float place[3]) {
    if (entity < 0 || entity >= server.count || edict_num(entity)->free) return 0;
    const edict_t *e = edict_num(entity);
    if (entity == PLAYER && held_shown && attachment(&held_figure, held_tables(), number < 0 ? 0 : number, place)) return 1;
    VectorCopy(e->v.origin, place);
    if (number < 0) return 1;
    Model *m = model_get(e->v.modelindex);
    int file = m ? model_figure(m) : -1;
    if (file < 0) return 1;
    Figure f;
    fill_figure(&f, e, file);
    attachment(&f, model_tables(e->v.modelindex), number, place);
    return 1;
}

int scene_pose(const edict_t *e) {
    Model *m = valid_edict(e) ? model_get(e->v.modelindex) : NULL;
    int file = m ? model_figure(m) : -1;
    Figure f;
    if (file < 0) return 0;
    fill_figure(&f, e, file);
    figure_pose(&f);
    return 1;
}

int scene_bone(const edict_t *e, int number, float place[3]) {
    if (number < 0 || number >= 128 || !scene_pose(e)) return 0;
    for (int k = 0; k < 3; ++k) place[k] = figure_bone[number][k][3];
    return 1;
}

// The flashes between two moments of a sequence. played: below 0 for one that has just begun.
static void play_flashes(const Figure *f, const studiohdr_t *h, float *played, int held) {
    if (!h || f->sequence < 0 || f->sequence >= h->numseq) return;
    const mstudioseqdesc_t *s = (const mstudioseqdesc_t *)((const byte *)h + h->seqindex) + f->sequence;
    float last = (float)(s->numframes - 1), now = f->frame * last * (1.0f / 256) + f->ahead * s->fps, before = *played;
    if (s->flags & STUDIO_LOOPING && last > 0) now -= floorf(now / last) * last;
    *played = now;
    if (!s->numevents) return;
    const mstudioevent_t *e = (const mstudioevent_t *)((const byte *)h + s->eventindex);
    for (int i = 0; i < s->numevents; ++i) {
        int which = (e[i].event - 5001) / 10;
        float at = (float)e[i].frame, place[3];
        if (e[i].event % 10 != 1 || which < 0 || which > 3) continue;
        if (!(before <= now ? at > before && at <= now : at > before || at <= now)) continue;
        if (attachment(f, h, which, place)) effects_flash(place, atoi(e[i].options), held);
    }
}

static float turn_between(float a, float b, float f) {
    float d = b - a;
    d -= 360 * floorf((d + 180) * (1.0f / 360));
    return a + d * f;
}

static void smooth(const edict_t *e, struct Track *t, float origin[3], float *yaw) {
    float f = (server.time - t->start) * (1000.0f / STEP_MS), way = 0;
    if (f > 1) f = 1;
    if (f < 0) f = 0;
    for (int k = 0; k < 3; ++k) { origin[k] = t->from[k] + (t->to[k] - t->from[k]) * f; way += fabsf(e->v.origin[k] - origin[k]); }
    *yaw = turn_between(t->yaw_from, t->yaw_to, f);
    if (t->serial != e->serialnumber || way > JUMP || !(e->v.flags & FL_MONSTER)) {
        t->serial = e->serialnumber;
        VectorCopy(e->v.origin, origin);
        *yaw = e->v.angles[1];
        VectorCopy(origin, t->from);
        VectorCopy(origin, t->to);
        t->yaw_from = t->yaw_to = *yaw;
    } else if (!VectorCompare(e->v.origin, t->to) || e->v.angles[1] != t->yaw_to) {
        VectorCopy(origin, t->from);
        VectorCopy(e->v.origin, t->to);
        t->yaw_from = *yaw;
        t->yaw_to = e->v.angles[1];
        t->start = server.time;
    }
}

static uint32_t light_at(const float p[3], struct Track *t) {
    float moved = fabsf(p[0] - t->lit_at[0]) + fabsf(p[1] - t->lit_at[1]) + fabsf(p[2] - t->lit_at[2]);
    if (t->light && moved < 24 && server.time - t->lit_time < 1) return t->light;
    float s, u, from[3] = {p[0], p[1], p[2] + 8};
    int face = world_below(from, &s, &u);
    uint32_t rgb = face < 0 ? 0x808080 : surf_light_at(face, s, u), out = 0;
    for (int k = 0; k < 24; k += 8) { uint32_t c = rgb >> k & 255; out |= (c < 24 ? 24 : c) << k; }
    VectorCopy(p, t->lit_at);
    t->lit_time = server.time;
    return t->light = out;
}

// How it mixes with what is behind it, by its rendermode. Of light that is added, `amount` is the brightness.
static int mix_of(const edict_t *e) {
    int mode = e->v.rendermode;
    return mode == kRenderNormal ? MIX_SOLID : mode == kRenderTransAdd || mode == kRenderGlow ? MIX_ADD : MIX_OVER;
}

// Could any of it be in the view? By the bounds of its animation, turned any way.
static int figure_ahead(const Figure *f, const studiohdr_t *h) {
    if (!h || f->sequence < 0 || f->sequence >= h->numseq) return 1;
    const mstudioseqdesc_t *s = (const mstudioseqdesc_t *)((const byte *)h + h->seqindex) + f->sequence;
    float square = 0, low[3], high[3];
    for (int k = 0; k < 3; ++k) {
        float a = fabsf(s->bbmin[k]), b = fabsf(s->bbmax[k]), far = a > b ? a : b;
        square += far * far;
    }
    float reach = sqrtf(square) + 16;
    for (int k = 0; k < 3; ++k) { low[k] = f->origin[k] - reach; high[k] = f->origin[k] + reach; }
    return world_box_ahead(low, high);
}

static int add_figure(int number, const edict_t *e, Model *m, int amount) {
    int file = model_figure(m);
    if (file < 0) return 0;
    if (figure_count >= MAX_FIGURES) return 1;
    Figure *f = &figures[figure_count];
    float low[3], high[3];
    struct Track *t = &tracks[number];
    int serial = t->serial;
    fill_figure(f, e, file);
    smooth(e, t, f->origin, &f->angles[1]);
    if (serial != t->serial || t->sequence != f->sequence) { t->sequence = f->sequence; t->played = -1; }
    for (int k = 0; k < 3; ++k) {
        low[k] = f->origin[k] + (e->v.mins[k] < -24 ? e->v.mins[k] : -24);
        high[k] = f->origin[k] + (e->v.maxs[k] > 24 ? e->v.maxs[k] : 24);
    }
    if (server.active && !world_box_seen(low, high)) return 1;
    const studiohdr_t *h = model_tables(e->v.modelindex);
    if (e->v.flags & FL_MONSTER && server.active) play_flashes(f, h, &t->played, 0);
    if (server.active && !figure_ahead(f, h)) return 1;
    f->size = (uint8_t)(m->size > 72 ? m->size > 4080 ? 255 : m->size / 16 : 0);
    f->mix = (uint8_t)(e->v.rendermode == kRenderGlow ? MIX_OVER : mix_of(e));
    f->amount = (uint8_t)amount;
    f->mouth = (uint8_t)sound_mouth(number);
    f->light = e->v.effects & EF_BRIGHTLIGHT ? 0xffffff : effects_light(f->origin, light_at(f->origin, t));
    ++figure_count;
    return 1;
}

// The weapon in the player's hands, at the eyes and swaying with the steps.
static void add_held(void) {
    static string_t shown;
    static int file = -1;
    const edict_t *e = edict_num(PLAYER);
    float ahead[3], right[3], up[3], eye[3], angles[3];
    held_shown = 0;
    if (e->v.viewmodel != shown) {
        shown = e->v.viewmodel;
        file = shown ? figure_find(string_text(shown)) : -1;
    }
    if (!shown || file < 0 || view_fov != 90 || e->v.health <= 0 || valid_edict(view_entity) || figure_count >= MAX_FIGURES) return;
    client_view(eye, angles);
    world_axes(angles, ahead, right, up);
    float speed = sqrtf(e->v.velocity[0] * e->v.velocity[0] + e->v.velocity[1] * e->v.velocity[1]);
    float sway = e->v.flags & FL_ONGROUND ? (speed > 320 ? 320 : speed) * 0.005f * sinf(server.time * 7.5f) : 0;
    Figure *f = &figures[figure_count++];
    memset(f, 0, sizeof *f);
    f->file = file;
    f->held = 1;
    f->amount = 255;
    for (int k = 0; k < 3; ++k) f->origin[k] = eye[k] + ahead[k] * sway * 0.4f - up[k];
    f->angles[0] = -angles[0];
    f->angles[1] = angles[1];
    f->angles[2] = angles[2];
    f->sequence = held_weapon.sequence;
    f->body = held_weapon.body;
    f->ahead = server.time > held_weapon.start ? server.time - held_weapon.start : 0;
    memset(f->control, 0x7f, 4);
    f->light = effects_light(eye, light_at(eye, &tracks[PLAYER]));
    if (e->v.effects & EF_MUZZLEFLASH) {            // lit by its own flash
        static const uint8_t more[3] = {112, 84, 28};
        uint32_t rgb = 0;
        for (int k = 0; k < 3; ++k) { uint32_t v = (f->light >> k * 8 & 255) + more[k]; rgb |= (v > 255 ? 255 : v) << k * 8; }
        f->light = rgb;
    }
    held_figure = *f;
    held_shown = 1;
    static float started, played;
    static int sequence;
    if (started != held_weapon.start || sequence != f->sequence) { started = held_weapon.start; sequence = f->sequence; played = -1; }
    if (server.active) play_flashes(f, held_tables(), &played, 1);
}

static uint32_t color_of(const edict_t *e) {
    if (e->v.flags & FL_MONSTER) {
        const char *name = string_text(e->v.classname);
        if (strstr(name, "scientist")) return 0xf0f0f0;
        if (strstr(name, "barney")) return 0xd06040;
        return e->v.deadflag ? 0x404080 : 0x3040e0;
    }
    return 0x30c0e0;
}

static uint32_t render_color(const edict_t *e) {
    return (uint32_t)e->v.rendercolor[0] & 255 | ((uint32_t)e->v.rendercolor[1] & 255) << 8 | ((uint32_t)e->v.rendercolor[2] & 255) << 16;
}

static void add_brush(const edict_t *e, const Model *m, int amount) {
    if (brush_count >= MAX_BRUSHES) return;
    HlBrush *b = &brushes[brush_count++];
    b->model = (uint16_t)m->submodel;
    b->flags = BRUSH_DRAWN;
    b->contents = 0;
    VectorCopy(e->v.origin, b->origin);
    VectorCopy(e->v.angles, b->angles);
    brush_shown(b, e->v.rendermode, amount, render_color(e), e->v.skin <= CONTENTS_WATER && e->v.skin >= CONTENTS_LAVA);
}

static void add_box(const edict_t *e) {
    if (draw_box_count >= MAX_BOXES || VectorIsNull(e->v.size)) return;
    DrawBox *b = &draw_boxes[draw_box_count++];
    VectorCopy(e->v.origin, b->origin);
    VectorCopy(e->v.mins, b->mins);
    VectorCopy(e->v.maxs, b->maxs);
    b->yaw = e->v.flags & FL_MONSTER ? e->v.angles[1] : 0;
    b->color = color_of(e);
}

static void add_sprite(const edict_t *e, Model *m, const float eye[3], int amount) {
    int sprite = model_sprite(m);
    if (sprite < 0 || sprite_count >= MAX_SPRITES_SHOWN) return;
    Sprite *s = &sprites_shown[sprite_count];
    *s = (Sprite){.sprite = sprite, .frame = (int)e->v.frame, .scale = e->v.scale > 0 ? e->v.scale : 1, .mix = (uint8_t)mix_of(e), .rgb = effect_color(e)};
    VectorCopy(e->v.origin, s->origin);
    VectorCopy(e->v.angles, s->angles);
    if (e->v.movetype == MOVETYPE_FOLLOW && e->v.skin > 0) scene_attachment(e->v.skin, e->v.body - 1, s->origin);
    const float reach = 64 * s->scale, low[3] = {s->origin[0] - reach, s->origin[1] - reach, s->origin[2] - reach},
                high[3] = {s->origin[0] + reach, s->origin[1] + reach, s->origin[2] + reach};
    if (server.active && !(world_box_ahead(low, high) && world_box_seen(low, high))) return;
    if (e->v.rendermode == kRenderGlow) {       // seen as a whole or not at all
        float d[3];
        Trace t;
        trace_move(eye, s->origin, HULL_POINT, -2, &t);
        VectorSubtract(s->origin, t.end, d);
        if (DotProduct(d, d) > 64) return;
        s->over = 1;
        if (e->v.renderfx != kRenderFxNoDissipation) {
            VectorSubtract(s->origin, eye, d);
            float square = DotProduct(d, d), bright = square > 1 ? 19000 / square : 1;
            amount = (int)((float)amount * (bright < 0.05f ? 0.05f : bright > 1 ? 1 : bright));
            s->scale *= sqrtf(square) * (1.0f / 200);
        }
    }
    s->amount = (uint8_t)amount;
    ++sprite_count;
}

void scene_update(void) {
    float now[64], most[64], eye[3], angles[3];
    brush_count = draw_box_count = figure_count = sprite_count = streak_count = 0;
    light_levels(now, most);
    surf_set_light(now, most);
    client_view(eye, angles);
    world_look(eye, angles, (float)view_fov);
    effects_update(eye, angles);
    effects_lit_count = 0;
    add_held();                                 // first, so that it is never what a full frame leaves out
    for (int i = PLAYER + 1; i < server.count; ++i) {
        edict_t *e = edict_num(i);
        int effects = e->v.effects, model = e->v.modelindex;    // 0 if the record is free
        if (effects & EF_LIGHTS && effects_lit_count < MAX_LIT && !e->free) effects_lit[effects_lit_count++] = (uint16_t)i;
        if (!model || effects & EF_NODRAW) continue;
        Model *m = model_get(model);
        float low[3], high[3];
        // What this sees of a part of the map is in fast memory, all else about it is not.
        if (m && m->type == MODEL_BRUSH && server.active && link_box(i, low, high) && !(world_box_ahead(low, high) && world_box_seen(low, high))) continue;
        if (e->v.flags & FL_CUSTOMENTITY) { effects_beam(e); continue; }
        int amount = effect_strength(e);
        if (amount <= 0) continue;
        if (!m) continue;
        if (m->type == MODEL_BRUSH) add_brush(e, m, amount);
        else if (m->type == MODEL_SPRITE) add_sprite(e, m, eye, amount);
        else if (!add_figure(i, e, m, amount)) add_box(e);
        if (effects & EF_MUZZLEFLASH) e->v.effects &= ~EF_MUZZLEFLASH;         // these last for one frame
    }
    edict_num(PLAYER)->v.effects &= ~EF_MUZZLEFLASH;
    effects_show();
}
