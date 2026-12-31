/*
effects.c - explosions, sparks, smoke, splinters, beams and the light they give
Movement, sizes and colors follow Xash3D FWGS, engine/client/cl_tent.c, cl_part.c and ref/gl/gl_beams.c
Copyright (C) 2009 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350: written anew, with fixed tables and fewer particles.
*/
#include "server.h"
#include "../core/assets.h"
#include "../core/brushes.h"
#include "../render/decals.h"
#include "../render/figure.h"
#include "../render/sprite.h"
#include "../render/surfcache.h"
#include "../render/world.h"
#include "../sound/sound.h"

enum { TEMPS = 160, DOTS = 320, BEAMS = 40, TRAILS = 12, TRAIL_POINTS = 24, GLOWS = 24, FIGURES_KEPT = 24 };
enum { FALLS = 1, FALLS_SLOWLY = 2, BOUNCES = 4, FADES = 8, REPEATS = 16, PLAYS_ONCE = 32, HELD = 64, SHOWS_ONCE = 128 };
enum { WHITE = 0xffffff };
enum { CLINK_NONE, CLINK_SHELL, CLINK_SHOTGUN, CLINK_GLASS, CLINK_METAL, CLINK_FLESH, CLINK_WOOD, CLINK_CONCRETE };

typedef struct {
    float origin[3], velocity[3], angles[3], spin[3], frame, rate, scale, die, fade, lit;     // fade: how much of it goes in a second after `die`; lit: when its light was looked up
    int16_t sprite, figure;                     // one of them is -1
    int16_t body;
    uint8_t mix, amount, bounce;
    uint16_t flags;
    uint32_t rgb, light;
} Temp;
typedef struct { float origin[3], velocity[3], fall, length, die; uint32_t rgb; } Dot;        // length: of a tracer, in seconds of its flight
typedef struct {
    float a[3], b[3], width, noise, rate, scroll, born, die;
    int16_t from, to, sprite;                   // from, to: entities with their attachment in the top 4 bits, or 0
    uint8_t frame, amount, ring, on;            // ring: spreads around a, b[2] - a[2] wide at its end; 2: between the ends
    uint32_t rgb, seed;
} Beam;
typedef struct { int16_t entity, sprite, count; uint8_t amount, on; float life, width; uint32_t rgb; struct { float at[3], time; } point[TRAIL_POINTS]; } Trail;
typedef struct { float origin[3], radius, die, decay; uint8_t rgb[3], models; int entity; } Glow;       // models: does not light walls

static Temp temps[TEMPS];
static Dot dots[DOTS];
static Beam beams[BEAMS];
static Trail trails[TRAILS];
static Glow glows[GLOWS];
static int temp_count, dot_count, next_beam, next_glow;
static float last_time, eye_at[3], eye_way[3];
static const uint8_t *palette;
// Entities that a renderfx fades in or out: from which strength, and since when.
static struct { float start; int16_t serial; uint8_t fx, amount; } changes[MAX_ENTITIES];

static float some(float low, float high) { return low + (high - low) * (float)random_long(0, 0xffff) * (1.0f / 65535); }
static uint32_t palette_color(int i) {
    const uint8_t *c = palette + (i & 255) * 3;
    return palette ? c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 : 0x808080;
}

void effects_new_map(void) {
    temp_count = dot_count = next_beam = next_glow = effects_lit_count = 0;
    memset(beams, 0, sizeof beams);
    memset(trails, 0, sizeof trails);
    memset(glows, 0, sizeof glows);
    last_time = server.time;
    memset(changes, 0, sizeof changes);
    palette = asset_find("palette.lmp", NULL);
}

// ---- Making them.

static Temp *temp_new(const float p[3], int sprite, int figure, float life, int mix, int amount) {
    int i = temp_count;
    if (sprite < 0 && figure < 0) return NULL;
    if (i == TEMPS) i = (int)random_long(0, TEMPS - 1); else ++temp_count;
    Temp *t = &temps[i];
    memset(t, 0, sizeof *t);
    VectorCopy(p, t->origin);
    t->sprite = (int16_t)sprite;
    t->figure = (int16_t)figure;
    t->scale = 1;
    t->mix = (uint8_t)mix;
    t->amount = (uint8_t)amount;
    t->fade = 0.5f;
    t->rgb = WHITE;
    t->die = server.time + life;
    return t;
}
static Dot *dot_new(const float p[3], const float velocity[3], uint32_t rgb, float fall, float life) {
    int i = dot_count;
    if (i == DOTS) i = (int)random_long(0, DOTS - 1); else ++dot_count;
    Dot *d = &dots[i];
    VectorCopy(p, d->origin);
    VectorCopy(velocity, d->velocity);
    d->rgb = rgb;
    d->fall = fall;
    d->length = 0;
    d->die = server.time + life;
    return d;
}
static void glow_new(const float p[3], float radius, const uint8_t rgb[3], float life, float decay, int entity, int models) {
    int i = -1;
    if (entity) for (int k = 0; k < GLOWS; ++k) if (glows[k].entity == entity && glows[k].die > server.time) i = k;
    for (int k = 0; k < GLOWS && i < 0; ++k) if (glows[k].die <= server.time) i = k;
    if (i < 0) i = next_glow++ % GLOWS;
    glows[i] = (Glow){{p[0], p[1], p[2]}, radius, server.time + life, decay, {rgb[0], rgb[1], rgb[2]}, (uint8_t)models, entity};
}
static Beam *beam_new(void) {
    int i = 0;
    while (i < BEAMS && beams[i].on && beams[i].die > server.time) ++i;
    if (i == BEAMS) i = next_beam++ % BEAMS;
    memset(&beams[i], 0, sizeof beams[i]);
    beams[i].on = 1;
    beams[i].born = server.time;
    beams[i].seed = (uint32_t)random_long(0, 0x7fffffff);
    return &beams[i];
}

static int sprite_of(int model) { Model *m = model_get(model); return m ? model_sprite(m) : -1; }

// A sprite that plays through once.
static Temp *play_sprite(const float p[3], int sprite, float scale, int mix, int amount, float rate) {
    Temp *t = temp_new(p, sprite, -1, (float)sprite_frames(sprite) / (rate > 0 ? rate : 10) + 0.05f, mix, amount);
    if (!t) return NULL;
    t->scale = scale;
    t->rate = rate > 0 ? rate : 10;
    t->flags = PLAYS_ONCE;
    return t;
}

static Temp *spark_flash(const float p[3], float scale) {
    Temp *t = temp_new(p, sprite_find("sprites/richo1.spr"), -1, 0.1f, MIX_ADD, 200);
    if (t) { t->scale = scale; t->flags = FADES; t->fade = 8; }
    return t;
}

static void sparks(const float p[3]) {
    spark_flash(p, some(0.5f, 1));
    for (int i = 0; i < 8; ++i) {
        const float v[3] = {some(-200, 200), some(-200, 200), some(-200, 200)};
        dot_new(p, v, 0x60d0ff, 800, some(0.1f, 0.5f))->length = 0.05f;
    }
}

void effects_particles(const float p[3], const float direction[3], int color, int count) {
    if (count > 48) count = 48;
    for (int i = 0; i < count; ++i) {
        float at[3], v[3];
        for (int k = 0; k < 3; ++k) { at[k] = p[k] + some(-8, 8); v[k] = direction[k] * 15; }
        dot_new(at, v, palette_color((color & ~7) + (int)random_long(0, 7)), 400, 0.1f * (float)random_long(1, 5));
    }
}

void effects_tracer(const float a[3], const float b[3]) {
    float d[3];
    VectorSubtract(b, a, d);
    float far = sqrtf(DotProduct(d, d)), speed = 6000;
    if (far < 64) return;
    VectorScale(d, speed / far, d);
    dot_new(a, d, 0x60c0e0, 0, far / speed)->length = 0.016f;
}

void effects_flash(const float p[3], int type, int held) {
    char name[] = "sprites/muzzleflash1.spr";
    int kind = type % 10 % 3;
    name[19] = (char)('1' + kind);
    Temp *t = temp_new(p, sprite_find(name), -1, 0.05f, MIX_ADD, 255);
    if (!t) return;
    t->scale = (float)(type / 10) * 0.1f;
    if (t->scale == 0) t->scale = 0.5f;
    t->frame = (float)random_long(0, sprite_frames(t->sprite) - 1);
    t->angles[2] = (float)random_long(0, kind ? 359 : 20);
    t->flags = SHOWS_ONCE | (held ? HELD : 0);
}

void effects_shell(const float p[3], const float velocity[3], float yaw, const char *model, int shotgun) {
    Temp *t = temp_new(p, -1, figure_find(model), 2.5f, MIX_SOLID, 255);
    if (!t) return;
    VectorCopy(velocity, t->velocity);
    t->angles[1] = yaw;
    t->spin[0] = some(-512, 511); t->spin[1] = some(-256, 255); t->spin[2] = some(-256, 255);
    t->flags = FALLS | BOUNCES;
    t->bounce = shotgun ? CLINK_SHOTGUN : CLINK_SHELL;
}

static void explosion(const float p[3], int sprite, float scale, float rate, int flags) {
    enum { OPAQUE = 1, NO_LIGHT_HERE = 2, SILENT = 4, NO_DOTS = 8 };
    float at[3] = {p[0], p[1], p[2] + 10};
    Temp *t = scale > 0 ? play_sprite(at, sprite, scale, flags & OPAQUE ? MIX_SOLID : MIX_ADD, flags & OPAQUE ? 255 : 180, rate) : NULL;
    if (t) t->velocity[2] = 8;
    if (!(flags & NO_LIGHT_HERE)) {
        glow_new(p, 200, (const uint8_t[3]){250, 250, 150}, 0.05f, 800, 0, 0);
        glow_new(p, 150, (const uint8_t[3]){255, 190, 40}, 1, 200, 0, 0);
    }
    if (!(flags & NO_DOTS)) for (int i = 0; i < 15; ++i) {
        const float v[3] = {some(-128, 128), some(-128, 128), some(80, 143)};
        dot_new(p, v, palette_color(i & 1 ? 109 : 105), 400, some(0.5f, 1.5f));
    }
    if (!(flags & SILENT)) {
        static const char *const sounds[3] = {"weapons/explode3.wav", "weapons/explode4.wav", "weapons/explode5.wav"};
        sound_play(0, SOUND_AUTO, sounds[random_long(0, 2)], p, 1, 0.3f, 0, 100);
    }
}

static void ricochet(const float p[3]) {
    static const char *const sounds[5] = {"weapons/ric1.wav", "weapons/ric2.wav", "weapons/ric3.wav", "weapons/ric4.wav", "weapons/ric5.wav"};
    int n = (int)random_long(0, 7);             // three of eight shots make no sound
    if (n < 5) sound_play(0, SOUND_AUTO, sounds[n], p, 1, 1, 0, 100);
}

void entity_decal(const edict_t *e, int texture, const float p[3], int lasting) {
    float turn[3][4], at[3];
    const Model *m = valid_edict(e) && e != edict_num(0) ? model_get(e->v.modelindex) : model_get(1);
    if (texture < 0 || !m || m->type != MODEL_BRUSH) return;
    if (m->submodel) { turn_matrix(e->v.angles, e->v.origin, turn); turn_into(turn, p, at); }
    else VectorCopy(p, at);
    decal_add(texture, m->submodel, at, lasting);
}

void effects_hit(const float from[3], const trace_t *t) {
    const edict_t *e = t->ent;
    if (!valid_edict(e) || (e->v.solid != SOLID_BSP && e->v.movetype != MOVETYPE_PUSHSTEP)) return;
    char name[16];
    if (!strcmp(string_text(e->v.classname), "func_breakable") && e->v.rendermode != kRenderNormal) strcpy(name, "{bproof1");
    else if (e->v.rendermode != kRenderNormal) strcpy(name, "{bproof1");
    else snprintf(name, sizeof name, "{shot%d", (int)random_long(1, 5));
    entity_decal(e, decal_number(name), t->endpos, 0);
    float back[3];
    VectorSubtract(from, t->endpos, back);
    VectorNormalize(back);
    for (int i = 0; i < 8; ++i) {
        float v[3];
        for (int k = 0; k < 3; ++k) v[k] = back[k] * some(10, 80) + some(-30, 30);
        dot_new(t->endpos, v, palette_color(3 + (int)random_long(0, 5)), 400, some(0.2f, 0.6f));
    }
    if (random_long(0, 3) == 0) for (int i = 0; i < 4; ++i) {
        float v[3];
        for (int k = 0; k < 3; ++k) v[k] = back[k] * 100 + some(-100, 100);
        dot_new(t->endpos, v, 0x60d0ff, 800, some(0.1f, 0.3f))->length = 0.05f;
    }
}

void effects_gauss(const float from[3], const float direction[3], int primary, float damage) {
    float a[3] = Vec3(from), way[3] = Vec3(direction);
    int beam = sprite_find("sprites/smoke.spr"), glow = sprite_find("sprites/hotglow.spr");
    for (int i = 0; i < 4 && damage > 10; ++i) {
        float end[3];
        VectorMA(a, 8192, way, end);
        trace_t t = SV_Move(a, vec3_origin, vec3_origin, end, TRACE_NORMAL, edict_num(PLAYER), 0);
        if (t.allsolid) return;
        Beam *b = beam_new();
        VectorCopy(a, b->a);
        VectorCopy(t.endpos, b->b);
        if (!i) b->from = PLAYER | 1 << 12;
        b->sprite = (int16_t)beam;
        b->die = server.time + 0.1f;
        b->width = primary ? 1 : 2.5f;
        b->rgb = primary ? 0x0080ff : WHITE;
        b->amount = (uint8_t)(primary ? 128 : damage > 255 ? 255 : damage);
        if (t.fraction >= 1 || !valid_edict(t.ent) || t.ent->v.solid != SOLID_BSP) return;
        effects_hit(a, &t);
        float turn = -DotProduct(t.plane.normal, way);
        Temp *g = temp_new(t.endpos, glow, -1, turn < 0.5f ? 0.2f : 1, MIX_ADD, damage < 60 ? 60 : damage > 255 ? 255 : (int)damage);
        if (g) { g->scale = turn < 0.5f ? 0.2f : primary ? 0.4f : 1; g->flags = FADES; }
        if (turn >= 0.5f) return;
        VectorMA(way, 2 * turn, t.plane.normal, way);       // a flat angle throws it back
        VectorMA(t.endpos, 8, way, a);
        damage *= 1 - turn;
    }
}

// ---- What the game sends.

static const uint8_t *in, *in_end;
static int get_byte(void) { return in < in_end ? *in++ : 0; }
static int get_short(void) { int low = get_byte(); return (int16_t)(low | get_byte() << 8); }
static float get_coord(void) { return (float)get_short() * 0.125f; }
static void get_place(float p[3]) { for (int i = 0; i < 3; ++i) p[i] = get_coord(); }
static uint32_t get_rgb(void) { int r = get_byte(), g = get_byte(); return (uint32_t)r | (uint32_t)g << 8 | (uint32_t)get_byte() << 16; }

// The end of a beam message.
static void get_beam(Beam *b) {
    b->sprite = (int16_t)sprite_of(get_short());
    b->frame = (uint8_t)get_byte();
    b->rate = (float)get_byte() * 0.1f;
    float life = (float)get_byte() * 0.1f;
    b->die = life > 0 ? server.time + life : 1e9f;
    b->width = (float)get_byte() * 0.1f;
    b->noise = (float)get_byte() * 0.01f;
    b->rgb = get_rgb();
    b->amount = (uint8_t)get_byte();
    b->scroll = (float)get_byte() * 0.1f;
}

static void rise(const float low[3], const float high[3], float height, int sprite, int count, float speed) {
    for (int i = 0; i < count && i < 24; ++i) {
        float p[3] = {some(low[0], high[0]), some(low[1], high[1]), some(low[2], high[2])}, up = some(speed, 2 * speed) + 40;
        Temp *t = temp_new(p, sprite, -1, fminf((low[2] + height - p[2]) / up, 6), MIX_OVER, 255);
        if (!t) return;
        t->velocity[0] = some(-8, 8); t->velocity[1] = some(-8, 8); t->velocity[2] = up;
        t->frame = (float)random_long(0, 63);
        t->scale = some(0.4f, 1);
    }
}

static void breaks(void) {
    enum { GLASS = 1, METAL = 2, FLESH = 4, WOOD = 8, TRANSPARENT_PARTS = 32, CONCRETE = 64 };
    float p[3], size[3], way[3];
    get_place(p);
    get_place(size);
    get_place(way);
    float wild = (float)get_byte() * 10;
    Model *m = model_get(get_short());
    int count = get_byte();
    float life = (float)get_byte() * 0.1f;
    int kind = get_byte(), sprite = m ? model_sprite(m) : -1, figure = m ? model_figure(m) : -1;
    if (sprite < 0 && figure < 0) return;
    if (!count) count = (int)((size[0] * size[1] + size[1] * size[2] + size[2] * size[0]) / (3 * 12 * 12));
    if (count > 40) count = 40;
    int clear = kind & (GLASS | TRANSPARENT_PARTS), kinds = sprite >= 0 ? sprite_frames(sprite) : figure_variants(figure);
    for (int i = 0; i < count; ++i) {
        float at[3];
        for (int k = 0; k < 3; ++k) at[k] = p[k] + some(-0.5f, 0.5f) * size[k];
        Temp *t = temp_new(at, sprite, figure, life + some(0, 1), clear ? MIX_OVER : MIX_SOLID, clear ? 128 : 255);
        if (!t) return;
        t->body = (int16_t)random_long(0, kinds - 1);
        t->frame = t->body;
        t->velocity[0] = way[0] + some(-wild, wild);
        t->velocity[1] = way[1] + some(-wild, wild);
        t->velocity[2] = way[2] + some(0, wild);
        t->flags = FALLS_SLOWLY | BOUNCES | FADES;
        if (random_long(0, 255) < 200) for (int k = 0; k < 3; ++k) t->spin[k] = some(-256, 255);
        t->bounce = kind & GLASS ? CLINK_GLASS : kind & METAL ? CLINK_METAL : kind & FLESH ? CLINK_FLESH : kind & WOOD ? CLINK_WOOD : kind & CONCRETE ? CLINK_CONCRETE : 0;
    }
}

static void blood_sprites(void) {
    float p[3];
    get_place(p);
    int spray = sprite_of(get_short()), drop = sprite_of(get_short()), color = get_byte();
    float size = (float)get_byte();
    Temp *t = play_sprite(p, spray, some(size / 25, size / 35), MIX_OVER, 250, 0);
    if (t) { t->rgb = palette_color(color + (int)random_long(1, 3)); t->rate = (float)sprite_frames(spray) * 4; t->die = server.time + 0.25f; }
    int drops = (int)random_long(1, 8) + (int)size;
    for (int i = 0; i < drops && i < 14; ++i) {
        if (!(t = temp_new(p, drop, -1, some(1, 2), MIX_OVER, 250))) return;
        t->scale = some(size / 25, size / 15);
        t->rgb = palette_color(color + (int)random_long(0, 2));
        t->velocity[0] = some(-96, 95); t->velocity[1] = some(-96, 95); t->velocity[2] = some(-32, 95);
        t->frame = (float)random_long(1, 8);
        t->flags = FALLS_SLOWLY | BOUNCES;
    }
}

void effects_message(const uint8_t *data, int bytes) {
    enum { BEAMPOINTS = 0, BEAMENTPOINT, GUNSHOT, EXPLOSION, TAREXPLOSION, SMOKE, TRACER, LIGHTNING, BEAMENTS, SPARKS, EXPLOSION2 = 12, BSPDECAL,
           IMPLOSION, SPRITETRAIL, SPRITE = 17, BEAMTORUS = 19, BEAMDISK, BEAMCYLINDER, BEAMFOLLOW, GLOWSPRITE, BEAMRING, STREAK_SPLASH, DLIGHT = 27,
           ELIGHT, KILLBEAM = 99, LARGEFUNNEL, BLOODSTREAM, BLOOD = 103, DECAL, FIZZ, MODEL, BREAKMODEL = 108, GUNSHOTDECAL, SPRITE_SPRAY,
           ARMOR_RICOCHET, BUBBLES = 113, BUBBLETRAIL, BLOODSPRITE, WORLDDECAL, WORLDDECALHIGH, DECALHIGH };
    float p[3] = {0, 0, 0}, q[3] = {0, 0, 0};
    Temp *t;
    if (bytes < 1 || bytes > 600) return;
    in = data + 1;
    in_end = data + bytes;
    switch (data[0]) {
    case BEAMPOINTS: { Beam *b = beam_new(); get_place(b->a); get_place(b->b); get_beam(b); break; }
    case BEAMENTPOINT: { Beam *b = beam_new(); b->from = (int16_t)get_short(); get_place(b->b); get_beam(b); break; }
    case BEAMENTS: case BEAMRING: {
        Beam *b = beam_new();
        b->from = (int16_t)get_short();
        b->to = (int16_t)get_short();
        get_beam(b);
        if (data[0] == BEAMRING) b->ring = 2;
        break;
    }
    case BEAMTORUS: case BEAMDISK: case BEAMCYLINDER: { Beam *b = beam_new(); get_place(b->a); get_place(b->b); get_beam(b); b->ring = 1; break; }
    case LIGHTNING: {
        Beam *b = beam_new();
        get_place(b->a);
        get_place(b->b);
        b->die = server.time + (float)get_byte() * 0.1f;
        b->width = (float)get_byte() * 0.1f;
        b->noise = (float)get_byte() * 0.01f;
        b->sprite = (int16_t)sprite_of(get_short());
        b->rgb = WHITE;
        b->amount = 255;
        b->scroll = 3.5f;
        break;
    }
    case KILLBEAM: {
        int entity = get_short() & 0xfff;
        for (int i = 0; i < BEAMS; ++i) if ((beams[i].from & 0xfff) == entity || (beams[i].to & 0xfff) == entity) beams[i].on = 0;
        for (int i = 0; i < TRAILS; ++i) if (trails[i].entity == entity) trails[i].on = 0;
        break;
    }
    case BEAMFOLLOW: {
        Trail *r = NULL;
        int entity = get_short() & 0xfff, sprite = sprite_of(get_short());
        for (int i = 0; i < TRAILS; ++i) if (!trails[i].on && !r) r = &trails[i]; else if (trails[i].on && trails[i].entity == entity) r = &trails[i];
        if (!r) break;
        memset(r, 0, sizeof *r);
        r->entity = (int16_t)entity;
        r->sprite = (int16_t)sprite;
        r->life = (float)get_byte() * 0.1f;
        r->width = (float)get_byte() * 0.1f;
        r->rgb = get_rgb();
        r->amount = (uint8_t)get_byte();
        r->on = 1;
        break;
    }
    case GUNSHOT: get_place(p); effects_particles(p, q, 0, 12); ricochet(p); break;
    case EXPLOSION: {
        get_place(p);
        int sprite = sprite_of(get_short());
        float scale = (float)get_byte() * 0.1f, rate = (float)get_byte();
        explosion(p, sprite, scale, rate, get_byte());
        break;
    }
    case TAREXPLOSION: case EXPLOSION2: get_place(p); explosion(p, sprite_find("sprites/zerogxplode.spr"), 2, 15, 0); break;
    case SMOKE: {
        get_place(p);
        int sprite = sprite_of(get_short()), gray = (int)random_long(20, 35);
        float scale = (float)get_byte() * 0.1f;
        p[2] += 20;
        if ((t = play_sprite(p, sprite, scale, MIX_OVER, 255, (float)get_byte()))) { t->velocity[2] = 30; t->rgb = (uint32_t)gray * 0x10101; }
        break;
    }
    case TRACER: get_place(p); get_place(q); effects_tracer(p, q); break;
    case SPARKS: get_place(p); sparks(p); break;
    case BSPDECAL: {
        get_place(p);
        int decal = get_short(), entity = get_short();
        if (entity >= 0 && entity < server.count) entity_decal(edict_num(entity), decal, p, 1);
        break;
    }
    case GUNSHOTDECAL: {
        get_place(p);
        int entity = get_short(), decal = get_byte();
        if (entity >= 0 && entity < server.count) entity_decal(edict_num(entity), decal, p, 0);
        effects_particles(p, q, 0, 8);
        ricochet(p);
        break;
    }
    case DECAL: case DECALHIGH: {
        get_place(p);
        int decal = get_byte() + (data[0] == DECALHIGH ? 256 : 0), entity = get_short();
        if (entity >= 0 && entity < server.count) entity_decal(edict_num(entity), decal, p, 0);
        break;
    }
    case WORLDDECAL: case WORLDDECALHIGH: get_place(p); entity_decal(edict_num(0), get_byte() + (data[0] == WORLDDECALHIGH ? 256 : 0), p, 0); break;
    case SPRITE: {
        get_place(p);
        int sprite = sprite_of(get_short());
        float scale = (float)get_byte() * 0.1f;
        play_sprite(p, sprite, scale, MIX_ADD, get_byte(), 0);
        break;
    }
    case GLOWSPRITE: {
        get_place(p);
        int sprite = sprite_of(get_short());
        if ((t = temp_new(p, sprite, -1, (float)get_byte() * 0.1f, MIX_ADD, 255))) { t->scale = (float)get_byte() * 0.1f; t->amount = (uint8_t)get_byte(); t->flags = FADES; }
        break;
    }
    case SPRITETRAIL: case IMPLOSION: break;                    // the game does not send them
    case STREAK_SPLASH: {
        get_place(p);
        get_place(q);
        uint32_t rgb = palette_color(get_byte());
        int count = get_short(), base = get_short();
        float wild = (float)get_short();
        for (int i = 0; i < count && i < 40; ++i) {
            float v[3];
            for (int k = 0; k < 3; ++k) v[k] = q[k] * (float)base + some(-wild, wild);
            dot_new(p, v, rgb, 800, some(0.1f, 0.5f))->length = 0.05f;
        }
        break;
    }
    case DLIGHT: {
        get_place(p);
        float radius = (float)get_byte() * 10;
        uint8_t rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = (uint8_t)get_byte();
        get_byte();                                     // brightness, which the original does not use either
        float life = (float)get_byte() * 0.1f;
        glow_new(p, radius, rgb, life, (float)get_byte() * 10, 0, 0);
        break;
    }
    case ELIGHT: {
        int entity = get_short();
        get_place(p);
        float radius = get_coord();
        uint8_t rgb[3];
        for (int k = 0; k < 3; ++k) rgb[k] = (uint8_t)get_byte();
        float life = (float)get_byte() * 0.1f;
        glow_new(p, radius, rgb, life, get_coord(), entity, 1);
        break;
    }
    case LARGEFUNNEL: {
        get_place(p);
        int sprite = sprite_of(get_short()), back = get_short();
        for (int i = 0; i < 48; ++i) {
            float at[3] = {p[0] + some(-256, 256), p[1] + some(-256, 256), p[2] + some(0, 800)}, v[3];
            for (int k = 0; k < 3; ++k) v[k] = back ? at[k] - p[k] : p[k] - at[k];
            float far = sqrtf(DotProduct(v, v)), speed = fmaxf(64, far / 1.6f), life = far / speed;
            VectorScale(v, speed / fmaxf(far, 1), v);
            if (!(t = temp_new(back ? p : at, sprite, -1, life, MIX_ADD, 200))) break;
            VectorCopy(v, t->velocity);
        }
        break;
    }
    case BLOODSTREAM: case BLOOD: {
        get_place(p);
        get_place(q);
        int color = get_byte();
        float speed = (float)get_byte();
        for (int i = 0; i < 28; ++i) {
            float v[3], some_speed = speed * some(0.3f, 1.1f);
            for (int k = 0; k < 3; ++k) v[k] = (q[k] + some(-0.12f, 0.12f)) * some_speed;
            dot_new(p, v, palette_color(color + (int)random_long(0, 9)), 800, some(0.6f, 1.6f));
        }
        break;
    }
    case FIZZ: {
        int entity = get_short(), sprite = sprite_of(get_short()), density = get_byte();
        if (entity <= 0 || entity >= server.count || edict_num(entity)->free) break;
        const edict_t *e = edict_num(entity);
        float high[3] = {e->v.absmax[0], e->v.absmax[1], e->v.absmin[2] + 8};
        rise(e->v.absmin, high, e->v.absmax[2] - e->v.absmin[2], sprite, density + 1, 80);
        break;
    }
    case BUBBLES: {
        get_place(p);
        get_place(q);
        float height = get_coord();
        int sprite = sprite_of(get_short()), count = get_byte();
        rise(p, q, height, sprite, count, get_coord());
        break;
    }
    case BUBBLETRAIL: {
        get_place(p);
        get_place(q);
        float height = get_coord();
        int sprite = sprite_of(get_short()), count = get_byte();
        float speed = get_coord();
        for (int i = 0; i < count && i < 24; ++i) {
            float at[3], part = some(0, 1);
            for (int k = 0; k < 3; ++k) at[k] = p[k] + (q[k] - p[k]) * part;
            rise(at, at, height, sprite, 1, speed);
        }
        break;
    }
    case MODEL: {
        get_place(p);
        get_place(q);
        float yaw = (float)get_byte() * (360.0f / 256);
        Model *m = model_get(get_short());
        int bounce = get_byte();
        if (!m || !(t = temp_new(p, -1, model_figure(m), (float)get_byte() * 0.1f, MIX_SOLID, 255))) break;
        VectorCopy(q, t->velocity);
        t->angles[1] = yaw;
        t->spin[0] = some(-512, 511); t->spin[1] = some(-256, 255); t->spin[2] = some(-256, 255);
        t->flags = FALLS | BOUNCES;
        t->bounce = (uint8_t)(bounce < 3 ? bounce : 0);
        break;
    }
    case BREAKMODEL: breaks(); break;
    case SPRITE_SPRAY: {
        get_place(p);
        get_place(q);
        int sprite = sprite_of(get_short()), count = get_byte();
        float speed = (float)get_byte(), noise = (float)get_byte() * 0.01f;
        for (int i = 0; i < count && i < 24; ++i) {
            if (!(t = temp_new(p, sprite, -1, 0.35f, MIX_OVER, 255))) break;
            float fast = speed * some(0.8f, 1.2f);
            for (int k = 0; k < 3; ++k) t->velocity[k] = (q[k] + some(-noise, noise)) * fast;
            t->flags = FALLS_SLOWLY | FADES;
            t->fade = 2;
            t->scale = 0.5f;
            t->frame = (float)random_long(0, 63);
        }
        break;
    }
    case ARMOR_RICOCHET:
        get_place(p);
        if ((t = spark_flash(p, (float)get_byte() * 0.1f))) t->angles[2] = some(0, 359);
        ricochet(p);
        break;
    case BLOODSPRITE: blood_sprites(); break;
    }
}

// ---- Moving on.

static void bounce_sound(const Temp *t, float much) {
    static const char *const sounds[][3] = {{"", "", ""}, {"player/pl_shell1.wav", "player/pl_shell2.wav", "player/pl_shell3.wav"},
        {"weapons/sshell1.wav", "weapons/sshell2.wav", "weapons/sshell3.wav"}, {"debris/glass1.wav", "debris/glass2.wav", "debris/glass3.wav"},
        {"debris/metal1.wav", "debris/metal2.wav", "debris/metal3.wav"}, {"debris/flesh1.wav", "debris/flesh2.wav", "debris/flesh3.wav"},
        {"debris/wood1.wav", "debris/wood2.wav", "debris/wood3.wav"}, {"debris/concrete1.wav", "debris/concrete2.wav", "debris/concrete3.wav"}};
    if (!t->bounce || much < 0.05f || (t->bounce > CLINK_SHOTGUN && random_long(0, 3))) return;
    sound_play(0, SOUND_AUTO, sounds[t->bounce][random_long(0, 2)], t->origin, much > 1 ? 1 : much, 0.8f, 0, 100);
}

static int move_temp(Temp *t, float seconds) {
    float next[3], left = t->die - server.time;
    if (t->flags & SHOWS_ONCE && t->lit) return 0;
    if (left < 0 && !(t->flags & FADES && left * t->fade > -1)) return 0;
    t->frame += t->rate * seconds;
    if (t->flags & PLAYS_ONCE && t->frame >= (float)sprite_frames(t->sprite)) return 0;
    if (t->flags & (FALLS | FALLS_SLOWLY)) t->velocity[2] -= (t->flags & FALLS ? 800.0f : 400.0f) * seconds;
    VectorMA(t->origin, seconds, t->velocity, next);
    if (t->flags & BOUNCES && !VectorIsNull(t->velocity)) {
        Trace hit;
        trace_move(t->origin, next, HULL_POINT, -2, &hit);
        if (hit.all_solid) { VectorClear(t->velocity); VectorClear(t->spin); t->flags &= (uint16_t)~(FALLS | FALLS_SLOWLY | BOUNCES); return 1; }
        if (hit.fraction < 1) {
            float into = DotProduct(t->velocity, hit.normal), speed = sqrtf(DotProduct(t->velocity, t->velocity));
            VectorMA(hit.end, 0.5f, hit.normal, next);
            bounce_sound(t, speed * (1.0f / 250));
            VectorMA(t->velocity, -2 * into, hit.normal, t->velocity);
            VectorScale(t->velocity, 0.5f, t->velocity);
            if (hit.normal[2] > 0.9f && fabsf(t->velocity[2]) < 60) {     // it comes to rest
                VectorClear(t->velocity);
                VectorClear(t->spin);
                t->angles[0] = t->angles[2] = 0;
                t->flags &= (uint16_t)~(FALLS | FALLS_SLOWLY | BOUNCES);
            }
        }
    }
    VectorCopy(next, t->origin);
    VectorMA(t->angles, seconds, t->spin, t->angles);
    return 1;
}

static int entity_place(int packed, float p[3]) { return scene_attachment(packed & 0xfff, (packed >> 12 & 15) - 1, p); }

static void move_trail(Trail *r) {
    const edict_t *e = edict_num(r->entity);
    int alive = r->entity > 0 && r->entity < server.count && !e->free && e->v.modelindex;
    while (r->count && server.time - r->point[r->count - 1].time > r->life) --r->count;       // the newest is first
    if (!alive) { if (!r->count) r->on = 0; return; }
    float d[3] = {1000, 0, 0};
    if (r->count) VectorSubtract(e->v.origin, r->point[0].at, d);
    if (DotProduct(d, d) < 16 * 16) return;
    if (r->count == TRAIL_POINTS) --r->count;
    memmove(&r->point[1], &r->point[0], (size_t)r->count * sizeof r->point[0]);
    VectorCopy(e->v.origin, r->point[0].at);
    r->point[0].time = server.time;
    ++r->count;
}

// The lights on walls, those that matter most first.
uint16_t effects_lit[MAX_LIT];
int effects_lit_count;
static void set_lights(const float eye[3]) {
    SurfSpot spots[MAX_SPOTS];
    int count = 0;
    const edict_t *player = edict_num(PLAYER);
    if (player->v.effects & EF_DIMLIGHT && player->v.health > 0) {
        float ahead[3], right[3], up[3], end[3], angles[3] = Vec3(view_angles);
        world_axes(angles, ahead, right, up);
        VectorMA(eye, 2048, ahead, end);
        trace_t t = SV_Move(eye, vec3_origin, vec3_origin, end, TRACE_NORMAL, (edict_t *)player, 0);
        const Model *m = t.fraction < 1 && valid_edict(t.ent) ? model_get(t.ent->v.modelindex) : NULL;
        if (m && m->type == MODEL_STUDIO) VectorCopy(t.ent->v.origin, t.endpos);
        VectorSubtract(t.endpos, eye, end);
        float far = sqrtf(DotProduct(end, end)), falloff = far > 500 ? 500 / far : 1;
        SurfSpot *s = &spots[count++];
        VectorCopy(t.endpos, s->origin);
        s->radius = 80;
        s->rgb[0] = s->rgb[1] = s->rgb[2] = (uint8_t)(255 * falloff * falloff);
    }
    for (int i = 0; i < GLOWS && count < MAX_SPOTS; ++i) {
        const Glow *g = &glows[i];
        if (g->die <= server.time || g->radius <= 0 || g->models) continue;
        VectorCopy(g->origin, spots[count].origin);
        spots[count].radius = g->radius;
        memcpy(spots[count++].rgb, g->rgb, 3);
    }
    for (int i = 0; i < effects_lit_count && count < MAX_SPOTS; ++i) {
        const edict_t *e = edict_num(effects_lit[i]);
        if (e->free || !(e->v.effects & (EF_BRIGHTLIGHT | EF_DIMLIGHT | EF_LIGHT)) || e->v.effects & EF_NODRAW) continue;
        SurfSpot *s = &spots[count++];
        VectorCopy(e->v.origin, s->origin);
        s->radius = e->v.effects & EF_BRIGHTLIGHT ? 400 : 200;
        s->rgb[0] = s->rgb[1] = s->rgb[2] = e->v.effects & EF_BRIGHTLIGHT ? 250 : 100;
    }
    surf_set_spots(spots, count);
}

void effects_update(const float eye[3], const float angles[3]) {
    float right[3], up[3];
    VectorCopy(eye, eye_at);
    world_axes(angles, eye_way, right, up);
    float seconds = server.time - last_time;
    last_time = server.time;
    if (seconds < 0 || seconds > 0.25f) seconds = 0;
    for (int i = 0; i < temp_count;) if (move_temp(&temps[i], seconds)) ++i; else temps[i] = temps[--temp_count];
    for (int i = 0; i < dot_count;) {
        Dot *d = &dots[i];
        if (server.time > d->die) { *d = dots[--dot_count]; continue; }
        VectorMA(d->origin, seconds, d->velocity, d->origin);
        d->velocity[2] -= d->fall * seconds;
        ++i;
    }
    for (int i = 0; i < TRAILS; ++i) if (trails[i].on) move_trail(&trails[i]);
    for (int i = 0; i < GLOWS; ++i) if (glows[i].die > server.time) glows[i].radius -= glows[i].decay * seconds;
    set_lights(eye);
}

uint32_t effects_light(const float p[3], uint32_t light) {
    uint32_t more = surf_spots_at(p), out = 0;
    int sum[3] = {(int)(more & 255), (int)(more >> 8 & 255), (int)(more >> 16)};
    for (int i = 0; i < GLOWS; ++i) {
        const Glow *g = &glows[i];
        if (g->die <= server.time || !g->models) continue;
        float d[3];
        VectorSubtract(p, g->origin, d);
        float much = 1 - sqrtf(DotProduct(d, d)) / (g->radius > 1 ? g->radius : 1);
        if (much > 0) for (int k = 0; k < 3; ++k) sum[k] += (int)(much * (float)g->rgb[k]);
    }
    for (int k = 0; k < 3; ++k) { int v = (int)(light >> (k * 8) & 255) + sum[k]; out |= (uint32_t)(v > 255 ? 255 : v) << (k * 8); }
    return out;
}

// ---- Handing them to the renderer.

static void show_streak(const float a[3], const float b[3], float width, int sprite, int frame, float ta, float tb, int mix, int amount_a, int amount_b, uint32_t rgb) {
    if (streak_count >= MAX_STREAKS) return;
    streaks[streak_count++] = (Streak){{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, width, ta, tb, sprite, frame, (uint8_t)mix, {(uint8_t)amount_a, (uint8_t)amount_b}, rgb};
}

// A number that looks random, the same each time for the same two. -1 to 1.
static float scatter(uint32_t seed, int i) {
    uint32_t x = seed + (uint32_t)i * 0x9E3779B9u;
    x = (x ^ x >> 15) * 0x85EBCA6Bu;
    x = (x ^ x >> 13) * 0xC2B2AE35u;
    return (float)(int32_t)(x ^ x >> 16) * (1.0f / 2147483648.0f);
}

// flags: of a beam entity.
enum { WAVES = 0x10, HIDES = 0x20, SHADES_IN = 0x40, SHADES_OUT = 0x80 };
static int shaded(int amount, int flags, float part) {
    if (flags & SHADES_IN && flags & SHADES_OUT) part = part < 0.5f ? part : 1 - part;
    else if (flags & SHADES_OUT) part = 1 - part;
    else if (!(flags & SHADES_IN)) return amount;
    return (int)((float)amount * part);
}

static void show_line(const float a[3], const float b[3], float width, float noise, int sprite, int frame, float scroll, int amount, uint32_t rgb,
                      uint32_t seed, int flags) {
    float d[3], side[3], over[3], before[3];
    VectorSubtract(b, a, d);
    float far = sqrtf(DotProduct(d, d)), shift = -server.time * scroll;
    if (far < 1) return;
    // As a whole, before its parts: lightning has 20 of them.
    float low[3], high[3], most = far * 0.08f > 100 ? 100 : far * 0.08f, reach = width + 1.5f * most * noise;
    for (int k = 0; k < 3; ++k) { low[k] = (a[k] < b[k] ? a[k] : b[k]) - reach; high[k] = (a[k] < b[k] ? b[k] : a[k]) + reach; }
    if (!world_box_ahead(low, high) || !world_box_seen(low, high)) return;
    VectorScale(d, 1 / far, d);
    shift -= floorf(shift);
    if (!sprite_frames(sprite)) return;
    int parts = noise > 0 ? 3 + (int)(far * 0.05f) : 1 + (int)(far * (1.0f / 700));
    if (parts > 20) parts = 20;
    if (parts == 1 && flags & SHADES_IN && flags & SHADES_OUT) parts = 2;
    side[0] = fabsf(d[2]) > 0.8f ? 1 : -d[1]; side[1] = fabsf(d[2]) > 0.8f ? 0 : d[0]; side[2] = 0;
    CrossProduct(d, side, over);
    VectorNormalize(over);
    CrossProduct(over, d, side);
    VectorCopy(a, before);
    seed += (uint32_t)(int)(server.time * 20) * 977;            // lightning finds another way 20 times a second
    for (int i = 1; i <= parts; ++i) {
        float part = (float)i / (float)parts, at[3], swing = i == parts ? 0 : noise * far * 0.08f;
        if (swing > noise * 100) swing = noise * 100;
        float x = flags & WAVES ? sinf(part * 18.8f + server.time * 8) : scatter(seed, i * 2), y = flags & WAVES ? 0 : scatter(seed, i * 2 + 1);
        for (int k = 0; k < 3; ++k) at[k] = a[k] + d[k] * far * part + (side[k] * x + over[k] * y) * swing;
        show_streak(before, at, width, sprite, frame, shift + far * (part - 1 / (float)parts) * 0.01f, shift + far * part * 0.01f,
                    flags & HIDES ? MIX_SOLID : MIX_ADD, shaded(amount, flags, part - 1 / (float)parts), shaded(amount, flags, part), rgb);
        VectorCopy(at, before);
    }
}

static void show_beam(Beam *b) {
    float a[3] = Vec3(b->a), e[3] = Vec3(b->b), age = server.time - b->born;
    int frame = b->frame + (int)(age * b->rate);
    if (b->from && entity_place(b->from, a)) { VectorCopy(a, b->a); }
    if (b->to && entity_place(b->to, e)) { VectorCopy(e, b->b); }
    if (!b->ring) { show_line(a, e, b->width, b->noise, b->sprite, frame, b->scroll, b->amount, b->rgb, b->seed, 0); return; }
    enum { SIDES = 20 };
    float middle[3], radius, before[3] = {0, 0, 0}, at[3];
    if (b->ring == 1) { VectorCopy(a, middle); radius = (e[2] - a[2]) * age / (b->die - b->born); }
    else { VectorAverage(a, e, middle); radius = sqrtf((a[0] - e[0]) * (a[0] - e[0]) + (a[1] - e[1]) * (a[1] - e[1])) * 0.5f; }
    for (int i = 0; i <= SIDES; ++i) {
        float turn = (float)i * (6.2831853f / SIDES);
        at[0] = middle[0] + cosf(turn) * radius;
        at[1] = middle[1] + sinf(turn) * radius;
        at[2] = middle[2] + scatter(b->seed, i % SIDES) * b->noise * 16;
        if (i) show_streak(before, at, b->width, b->sprite, frame, (float)i, (float)(i + 1), MIX_ADD, b->amount, b->amount, b->rgb);
        VectorCopy(at, before);
    }
}

// amount: its renderamt.
static int strength_of(const edict_t *e, float amount) {
    float t = server.time, own = (float)edict_index(e) * 363, r = amount, w;
    switch (e->v.renderfx) {
    case kRenderFxPulseSlow: r += 16 * sinf(t * 2 + own); break;
    case kRenderFxPulseFast: r += 16 * sinf(t * 8 + own); break;
    case kRenderFxPulseSlowWide: r += 64 * sinf(t * 2 + own); break;
    case kRenderFxPulseFastWide: r += 64 * sinf(t * 8 + own); break;
    case kRenderFxFadeSlow: case kRenderFxFadeFast: case kRenderFxSolidSlow: case kRenderFxSolidFast: {
        int i = edict_index(e), fx = e->v.renderfx;
        if (changes[i].serial != (int16_t)e->serialnumber || changes[i].fx != fx || changes[i].amount != (uint8_t)r || changes[i].start > t) {
            changes[i].start = t;
            changes[i].serial = (int16_t)e->serialnumber;
            changes[i].fx = (uint8_t)fx;
            changes[i].amount = (uint8_t)r;
        }
        // The original changes it by 1 or 4 in each frame; 60 of those are a second here.
        w = (t - changes[i].start) * (fx == kRenderFxFadeSlow || fx == kRenderFxSolidSlow ? 60 : 240);
        r += fx == kRenderFxFadeSlow || fx == kRenderFxFadeFast ? -w : w;
        break;
    }
    case kRenderFxHologram: case kRenderFxDistort: {
        float d[3];
        VectorSubtract(e->v.origin, eye_at, d);
        w = e->v.renderfx == kRenderFxDistort ? 1 : DotProduct(d, eye_way);
        if (w <= 0) return 0;
        r = 180 * (w <= 100 ? 1 : 1 - (w - 100) * (1.0f / 400));
        r = r <= 0 ? 0 : r + (float)random_long(-32, 31);
        break;
    }
    case kRenderFxStrobeSlow: if (sinf(t * 4 + own) < 0) r = 0; break;
    case kRenderFxStrobeFast: if (sinf(t * 16 + own) < 0) r = 0; break;
    case kRenderFxStrobeFaster: if (sinf(t * 36 + own) < 0) r = 0; break;
    case kRenderFxFlickerSlow: w = sinf(t * 2) + sinf(t * 17 + own); if (w < 0) r = 0; break;
    case kRenderFxFlickerFast: w = sinf(t * 16) + sinf(t * 23 + own); if (w < 0) r = 0; break;
    }
    return r < 0 ? 0 : r > 255 ? 255 : (int)r;
}
int effect_strength(const edict_t *e) { return e->v.rendermode == kRenderNormal ? 255 : strength_of(e, e->v.renderamt); }
uint32_t effect_color(const edict_t *e) {
    if (VectorIsNull(e->v.rendercolor)) return WHITE;
    return (uint32_t)e->v.rendercolor[0] & 255 | ((uint32_t)e->v.rendercolor[1] & 255) << 8 | ((uint32_t)e->v.rendercolor[2] & 255) << 16;
}

void effects_beam(const edict_t *e) {
    enum { POINTS, POINT_AND_ENTITY, ENTITIES, HOSE };
    float a[3] = Vec3(e->v.origin), b[3] = Vec3(e->v.angles);
    Model *m = model_get(e->v.modelindex);
    int kind = e->v.rendermode & 15, amount = strength_of(e, e->v.renderamt);
    if (!m || amount <= 0 || e->v.effects & EF_NODRAW) return;
    if (kind == POINT_AND_ENTITY || kind == ENTITIES) entity_place(e->v.skin, b);
    if (kind == ENTITIES) entity_place(e->v.sequence, a);
    show_line(a, b, e->v.scale * 0.1f, (float)e->v.body * 0.01f, model_sprite(m), (int)e->v.frame, e->v.animtime * 0.1f, amount, effect_color(e),
              (uint32_t)edict_index(e) * 7919, e->v.rendermode & 0xf0);
}

// Is any of the space around a point in the view and in a visible part of the map?
static int around_seen(const float p[3], float reach) {
    const float low[3] = {p[0] - reach, p[1] - reach, p[2] - reach}, high[3] = {p[0] + reach, p[1] + reach, p[2] + reach};
    return world_box_ahead(low, high) && world_box_seen(low, high);
}

void effects_show(void) {
    for (int i = 0; i < temp_count; ++i) {
        Temp *t = &temps[i];
        float left = t->die - server.time, amount = (float)t->amount;
        int mix = t->mix;
        if (left < 0 && t->flags & FADES) {
            amount *= 1 + left * t->fade;
            if (mix == MIX_SOLID) mix = MIX_OVER;
        }
        if (t->sprite >= 0) {
            int shown = t->flags & HELD || around_seen(t->origin, 64 * t->scale);
            if (t->flags & SHOWS_ONCE && !shown) t->lit = 1;
            if (!shown || sprite_count >= MAX_SPRITES_SHOWN) continue;
            sprites_shown[sprite_count++] = (Sprite){t->sprite, (int)t->frame, {t->origin[0], t->origin[1], t->origin[2]},
                {t->angles[0], t->angles[1], t->angles[2]}, t->scale, (uint8_t)mix, (uint8_t)amount, (t->flags & HELD) != 0, t->rgb};
            if (t->flags & SHOWS_ONCE) t->lit = 1;
        } else if (figure_count < MAX_FIGURES - FIGURES_KEPT) {
            if (!around_seen(t->origin, 16)) continue;
            if (!t->light || server.time - t->lit > 0.5f) {
                float s, u, from[3] = {t->origin[0], t->origin[1], t->origin[2] + 2};
                int face = world_below(from, &s, &u);
                t->light = (face < 0 ? 0x808080 : surf_light_at(face, s, u)) | 0x101010;
                t->lit = server.time;
            }
            Figure *f = &figures[figure_count++];
            memset(f, 0, sizeof *f);
            f->file = t->figure;
            f->body = t->body;
            f->mix = (uint8_t)mix;
            f->amount = (uint8_t)amount;
            VectorCopy(t->origin, f->origin);
            VectorCopy(t->angles, f->angles);
            memset(f->control, 0x7f, 4);
            f->light = effects_light(t->origin, t->light);
        }
    }
    for (int i = 0; i < dot_count; ++i) {
        const Dot *d = &dots[i];
        // Sparks lose their light in the last half second, tracers keep it; dots go in the last instant.
        float b[3], left = (d->die - server.time) * (d->length <= 0 ? 16 : d->fall > 0 ? 2 : 1000);
        int amount = left >= 1 ? 255 : left <= 0 ? 0 : (int)(255 * left);
        if (d->length > 0) { VectorMA(d->origin, -d->length, d->velocity, b); show_streak(d->origin, b, 0.8f, -1, 0, 0, 0, MIX_ADD, amount, amount, d->rgb); }
        else { VectorCopy(d->origin, b); b[2] += 1.2f; show_streak(d->origin, b, 1.2f, -1, 0, 0, 0, MIX_OVER, amount, amount, d->rgb); }
    }
    for (int i = 0; i < BEAMS; ++i) {
        if (!beams[i].on) continue;
        if (beams[i].die <= server.time) { beams[i].on = 0; continue; }
        show_beam(&beams[i]);
    }
    for (int i = 0; i < TRAILS; ++i) {
        const Trail *r = &trails[i];
        if (!r->on || !r->count) continue;
        const edict_t *e = edict_num(r->entity);
        float head[3], bright = (float)(!e->free && e->v.rendermode != kRenderNormal ? effect_strength(e) : r->amount), before = bright;
        VectorCopy(r->point[0].at, head);
        for (int k = 1; k < r->count; ++k) {
            float left = 1 - (server.time - r->point[k].time) / r->life, now = bright * (left > 0 ? left : 0);
            if (before > 0) show_streak(r->point[k - 1].at, r->point[k].at, r->width, r->sprite, 0, (float)k * 0.25f, (float)k * 0.25f + 0.25f, MIX_ADD, (int)before, (int)now, r->rgb);
            before = now;
        }
        if (!e->free) show_streak(e->v.origin, head, r->width, r->sprite, 0, 0, 0.25f, MIX_ADD, (int)bright, (int)bright, r->rgb);
    }
}
