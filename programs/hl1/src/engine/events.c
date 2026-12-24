// What the game leaves to the player's side when a weapon fires or a train changes speed: the sound, the weapon's
// movement and the kick of the view. The values are those of Valve's cl_dll/ev_hldm.cpp.
#include "server.h"
#include "../sound/sound.h"

enum { ON_WEAPON = 1, ON_ITEM = 3 };
enum { GLOCK1 = 1, GLOCK2, SHOTGUN1, SHOTGUN2, MP5, MP5_GRENADE, PYTHON, GAUSS, GAUSS_SPIN, CROWBAR, CROSSBOW, CROSSBOW_ZOOMED,
       RPG, EGON, EGON_STOP, HORNET, TRIPMINE, SNARK, TRAIN, EVENTS };
static const char *const names[EVENTS] = {"", "glock1", "glock2", "shotgun1", "shotgun2", "mp5", "mp52", "python", "gauss", "gaussspin",
    "crowbar", "crossbow1", "crossbow2", "rpg", "egon_fire", "egon_stop", "firehornet", "tripfire", "snarkfire", "train"};

// Weapons that only play something. More than one sound: a random one of them.
static const struct Shot { uint8_t animation, animations, pitch, pitches, sounds, bullet; float up; const char *sound[3]; } shots[EVENTS] = {
    [GLOCK1] = {3, 1, 98, 4, 1, 1, -2, {"weapons/pl_gun3.wav"}},
    [GLOCK2] = {3, 1, 98, 4, 1, 1, -2, {"weapons/pl_gun3.wav"}},
    [SHOTGUN1] = {1, 1, 93, 32, 1, 1, -5, {"weapons/sbarrel1.wav"}},
    [SHOTGUN2] = {2, 1, 85, 32, 1, 1, -10, {"weapons/dbarrel1.wav"}},
    [MP5] = {5, 3, 94, 16, 2, 1, 0, {"weapons/hks1.wav", "weapons/hks2.wav"}},
    [MP5_GRENADE] = {2, 1, 94, 16, 2, 0, -10, {"weapons/glauncher.wav", "weapons/glauncher2.wav"}},
    [PYTHON] = {2, 1, 100, 1, 2, 1, -10, {"weapons/357_shot1.wav", "weapons/357_shot2.wav"}},
    [RPG] = {3, 1, 100, 1, 1, 0, -5, {"weapons/rocketfire1.wav"}},
    [HORNET] = {5, 1, 100, 1, 3, 0, 0, {"agrunt/ag_fire1.wav", "agrunt/ag_fire2.wav", "agrunt/ag_fire3.wav"}},
    [SNARK] = {5, 1, 100, 1, 0, 0, 0, {0}},
};

HeldWeapon held_weapon;
void held_animate(int sequence, int body) { held_weapon = (HeldWeapon){sequence, body, server.time}; }

int event_number(const char *name) {
    const char *from = strrchr(name, '/');
    from = from ? from + 1 : name;
    for (int i = 1; i < EVENTS; ++i) {
        size_t n = strlen(names[i]);
        if (!strncmp(from, names[i], n) && from[n] == '.') return i;
    }
    return 0;
}

// Valve's code picks the sound for what a bullet meets.
float surface_sound(TraceResult *hit, const float *from, const float *to, int bullet) __asm__("_Z21TEXTURETYPE_PlaySoundP11TraceResult6VectorS1_i");

static void gun_end(const edict_t *by, float place[3]) {
    if (!scene_attachment(edict_index(by), 0, place)) VectorAdd(by->v.origin, by->v.view_ofs, place);
}

static void bullet(const edict_t *by, const float spread[2], int sounds, int tracer) {
    vec3_t eye, angles, ahead, right, up, end;
    TraceResult hit;
    memset(&hit, 0, sizeof hit);
    VectorAdd(by->v.origin, by->v.view_ofs, eye);
    VectorAdd(by->v.v_angle, by->v.punchangle, angles);
    AngleVectors(angles, ahead, right, up);
    for (int i = 0; i < 3; ++i) end[i] = eye[i] + 8192 * (ahead[i] + spread[0] * right[i] + spread[1] * up[i]);
    trace_t t = SV_Move(eye, vec3_origin, vec3_origin, end, TRACE_NORMAL, (edict_t *)by, 0);
    if (tracer) { vec3_t gun; gun_end(by, gun); effects_tracer(gun, t.endpos); }
    if (t.fraction >= 1 || !valid_edict(t.ent)) return;
    effects_hit(eye, &t);
    if (!sounds) return;
    hit.flFraction = t.fraction;
    hit.pHit = t.ent;
    VectorCopy(t.endpos, hit.vecEndPos);
    surface_sound(&hit, eye, end, 1);
    if (t.ent->v.solid == SOLID_BSP && random_long(0, 1)) {
        static const char *const ricochets[5] = {"weapons/ric1.wav", "weapons/ric2.wav", "weapons/ric3.wav", "weapons/ric4.wav", "weapons/ric5.wav"};
        sound_play(0, SOUND_AUTO, ricochets[random_long(0, 4)], t.endpos, 1, 0.8f, 0, 100);
    }
}

static void shell(const edict_t *by, int shotgun) {
    vec3_t ahead, right, up, at, velocity;
    AngleVectors(by->v.v_angle, ahead, right, up);
    float side = (float)random_long(50, 70), high = (float)random_long(100, 150);
    for (int i = 0; i < 3; ++i) {
        at[i] = by->v.origin[i] + by->v.view_ofs[i] - 12 * up[i] + 20 * ahead[i] + 4 * right[i];
        velocity[i] = by->v.velocity[i] + right[i] * side + up[i] * high + ahead[i] * 25;
    }
    effects_shell(at, velocity, by->v.v_angle[1], shotgun ? "models/shotgunshell.mdl" : "models/shell.mdl", shotgun);
}

static void train(int entity, unsigned packed, int stop) {
    static const char *const engines[8] = {"", "plats/ttrain1.wav", "plats/ttrain2.wav", "plats/ttrain3.wav", "plats/ttrain4.wav",
                                           "plats/ttrain6.wav", "plats/ttrain7.wav", ""};
    // Volume in fortieths (6 bits), pitch in tens (6 bits), the engine (4 bits).
    const char *name = engines[packed >> 12 & 7];
    float volume = (float)(packed & 63) / 40;
    int pitch = (int)(packed >> 6 & 63) * 10;
    if (!*name) return;
    if (stop) { sound_play(entity, SOUND_STATIC, name, NULL, 0, 0, SOUND_STOP, 100); return; }
    static uint8_t running[MAX_ENTITIES / 8 + 1];
    static const HlMap *of;
    if (of != server.map) { memset(running, 0, sizeof running); of = server.map; }
    int on = running[entity >> 3] >> (entity & 7) & 1;
    running[entity >> 3] |= (uint8_t)(1 << (entity & 7));
    sound_play(entity, SOUND_STATIC, name, NULL, volume, 0.8f, on ? SOUND_VOLUME | SOUND_PITCH : 0, pitch);
}

void event_play(int number, const edict_t *by, const float *angles, const float spread[2], int i1, int i2, int b1, int b2) {
    (void)angles;
    int entity = edict_index(by);
    if (number <= 0 || number >= EVENTS || !valid_edict(by)) return;
    if (number == TRAIN) { train(entity, (unsigned)i1 & 0xffff, b1); return; }
    if (entity != PLAYER) return;
    const struct Shot *s = &shots[number];
    if (s->animations) {
        int animation = s->animation + (int)random_long(0, s->animations - 1);
        if ((number == GLOCK1 || number == GLOCK2) && b1) animation = 4;        // the last round leaves it open
        held_animate(animation, held_weapon.body);
        if (s->sounds) sound_play(entity, ON_WEAPON, s->sound[random_long(0, s->sounds - 1)], NULL, 1, 0.8f, 0, s->pitch + (int)random_long(0, s->pitches - 1));
        if (number == RPG) sound_play(entity, ON_ITEM, "weapons/glauncher.wav", NULL, 0.7f, 0.8f, 0, 100);
        client_kick(0, number == MP5 ? (float)random_long(-2, 2) : number == HORNET ? (float)random_long(0, 2) : s->up);
        if (number == SHOTGUN1 || number == SHOTGUN2) {
            for (int i = 0; i < (number == SHOTGUN1 ? 6 : 12); ++i) {
                float cone[2];
                for (int k = 0; k < 2; ++k) cone[k] = 0.08716f * (float)(random_long(-500, 500) + random_long(-500, 500)) * 0.001f;
                bullet(by, cone, i < 2, 0);
            }
            for (int i = 0; i < number - SHOTGUN1 + 1; ++i) shell(by, 1);
        } else if (s->bullet) {
            static int shots_fired;
            bullet(by, spread, 1, number == MP5 && ++shots_fired % 2 == 0);
            if (number != PYTHON) shell(by, 0);
        }
        return;
    }
    static int swing;
    switch (number) {
    case GAUSS:
        if (b2) { sound_play(entity, ON_WEAPON, "ambience/pulsemachine.wav", NULL, 0, 0, SOUND_STOP, 100); return; }
        held_animate(6, held_weapon.body);
        client_kick(0, -2);
        sound_play(entity, ON_WEAPON, "weapons/gauss2.wav", NULL, fminf(1, 0.5f + spread[0] / 400), 0.8f, 0, 85 + (int)random_long(0, 31));
        {
            vec3_t eye, ahead, right, up;
            VectorAdd(by->v.origin, by->v.view_ofs, eye);
            AngleVectors(by->v.v_angle, ahead, right, up);
            effects_gauss(eye, ahead, b1, spread[0]);
        }
        break;
    case GAUSS_SPIN: sound_play(entity, ON_WEAPON, "ambience/pulsemachine.wav", NULL, 1, 0.8f, b1 ? SOUND_PITCH : 0, i1); break;
    case CROWBAR: {
        static const uint8_t swings[3] = {4, 5, 7};
        sound_play(entity, ON_WEAPON, "weapons/cbar_miss1.wav", NULL, 1, 0.8f, 0, 100);
        held_animate(swings[swing++ % 3], held_weapon.body);
        break;
    }
    case CROSSBOW: case CROSSBOW_ZOOMED:
        sound_play(entity, ON_WEAPON, "weapons/xbow_fire1.wav", NULL, 1, 0.8f, 0, 93 + (int)random_long(0, 15));
        sound_play(entity, ON_ITEM, "weapons/xbow_reload1.wav", NULL, 0.9f, 0.8f, 0, 93 + (int)random_long(0, 15));
        if (i1) held_animate(4, held_weapon.body);
        else if (i2) held_animate(6, held_weapon.body);
        client_kick(0, -2);
        break;
    case EGON:
        sound_play(entity, b1 ? ON_WEAPON : SOUND_STATIC, b1 ? "weapons/egon_windup2.wav" : "weapons/egon_run3.wav", NULL, 0.98f, 0.8f, 0, 100);
        held_animate(5 + (int)random_long(0, 3), held_weapon.body);
        break;
    case EGON_STOP:
        sound_play(entity, SOUND_STATIC, "weapons/egon_run3.wav", NULL, 0, 0, SOUND_STOP, 100);
        if (i1) sound_play(entity, ON_WEAPON, "weapons/egon_off1.wav", NULL, 0.98f, 0.8f, 0, 100);
        break;
    case TRIPMINE: held_animate(6, held_weapon.body); break;
    }
}
