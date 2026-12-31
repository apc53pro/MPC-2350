// The functions Valve's game code calls. Drawing, networking and
// multiplayer requests are accepted and ignored.
#include "server.h"
#include "cvardef.h"
#include "../core/assets.h"
#include "../core/pool.h"
#include "../platform/plat.h"
#include "../render/decals.h"
#include "../sound/sound.h"
#include <stdarg.h>

int GetEntityAPI(DLL_FUNCTIONS *table, int version);
void GiveFnptrsToDll(enginefuncs_t *functions, globalvars_t *globals);

edict_t *view_entity;
char player_info[256];
char game_log[4096];
struct GameEvents game_events;
char light_pattern[64][LIGHT_PATTERN];
static int log_length;

void game_print(const char *text) {             // keeps the last 2 to 4 KB
    int n = (int)strlen(text);
    if (n > 1000) return;
    if (log_length + n >= (int)sizeof game_log) {
        log_length -= (int)sizeof game_log / 2;
        memmove(game_log, game_log + sizeof game_log / 2, (size_t)log_length);
    }
    memcpy(game_log + log_length, text, (size_t)n + 1);
    log_length += n;
}

void sound_start(edict_t *e, int channel, const char *name, float volume, float falloff, int flags, int pitch) {
    sound_play(valid_edict(e) ? edict_index(e) : 0, channel, name, NULL, volume, falloff, flags, pitch);
}

static void sound_at_place(edict_t *e, float *place, const char *name, float volume, float falloff, int flags, int pitch) {
    sound_play(valid_edict(e) ? edict_index(e) : 0, SOUND_STATIC, name, place, volume, falloff, flags, pitch);
}

int sound_place(int entity, float place[3]) {
    const edict_t *e = edict_num(entity);
    if (entity <= 0 || entity >= server.count || e->free) return 0;
    for (int i = 0; i < 3; ++i) place[i] = e->v.origin[i] + (e->v.mins[i] + e->v.maxs[i]) * 0.5f;     // a door's origin can be far from it
    return 1;
}

// ---- Settings.

static cvar_t *cvars;
static cvar_t own_cvars[] = {
    {"skill", "1", 0, 1, NULL}, {"sv_gravity", "800", 0, 800, NULL}, {"sv_aim", "0", 0, 0, NULL},
    {"sv_allow_autoaim", "0", 0, 0, NULL}, {"mp_footsteps", "1", 0, 1, NULL}, {"violence_hblood", "1", 0, 1, NULL},
    {"violence_ablood", "1", 0, 1, NULL}, {"violence_hgibs", "1", 0, 1, NULL}, {"violence_agibs", "1", 0, 1, NULL},
    {"sv_newunit", "0", 0, 0, NULL}, {"sv_cheats", "0", 0, 0, NULL}, {"suitvolume", "0.25", 0, 0.25f, NULL}, {"sv_alltalk", "0", 0, 0, NULL}, {"voice_serverdebug", "0", 0, 0, NULL}};

static cvar_t *cvar_find(const char *name) {
    static struct { const char *name; cvar_t *is; } last[4];     // asked for again in each frame, by the same constant
    static unsigned next;
    for (int i = 0; i < 4; ++i) if (last[i].name == name && last[i].is && !strcmp(last[i].is->name, name)) return last[i].is;
    for (cvar_t *c = cvars; c; c = c->next) if (!strcmp(c->name, name)) {
        last[next].name = name;
        last[next++ & 3].is = c;
        next &= 3;
        return c;
    }
    return NULL;
}
static void cvar_register(cvar_t *c) {
    if (cvar_find(c->name)) return;
    c->value = (float)atof(c->string);
    c->next = cvars;
    cvars = c;
}
static float cvar_float(const char *name) { cvar_t *c = cvar_find(name); return c ? c->value : 0; }
static const char *cvar_string(const char *name) { cvar_t *c = cvar_find(name); return c ? c->string : ""; }
static void cvar_set(cvar_t *c, char *value) {
    if (!c) return;
    char *copy = pool_alloc((uint32_t)strlen(value) + 1);
    if (!copy) return;
    strcpy(copy, value);
    pool_free(c->string);                       // ignores text that is part of the program
    c->string = copy;
    c->value = (float)atof(copy);
}
static void cvar_set_string(const char *name, const char *value) { cvar_set(cvar_find(name), (char *)value); }
static void cvar_set_float(const char *name, float value) {
    char text[32];
    snprintf(text, sizeof text, "%f", (double)value);
    cvar_set_string(name, text);
}

// ---- Files: those in flash with the program, then /hl on the card. The game may change its copy.

static byte *file_load(char *name, int *length) {
    char path[96];
    uint32_t bytes;
    if (length) *length = 0;
    const void *asset = asset_find(name, &bytes);
    snprintf(path, sizeof path, "/hl/%s", name);
    if (!asset && (plat_file_size(path, &bytes) || !bytes)) return NULL;
    char *data = file_memory(bytes + 1);
    if (!data) return NULL;
    if (asset) memcpy(data, asset, bytes);
    else if (plat_file_read(path, data, 0, bytes)) { pool_free(data); return NULL; }
    if (length) *length = (int)bytes;
    return (byte *)data;
}
static void file_free(void *data) { pool_free(data); }
static int file_size(char *name) {
    char path[96];
    uint32_t bytes;
    if (asset_find(name, &bytes)) return (int)bytes;
    snprintf(path, sizeof path, "/hl/%s", name);
    return plat_file_size(path, &bytes) ? 0 : (int)bytes;
}
static int file_times(char *a, char *b, int *order) { (void)a; *order = -1; return file_size(b) > 0; }
static void game_folder(char *to) { strcpy(to, "hl"); }

// Lines of: name "value"
static void run_settings(char *file) {
    char *text = (char *)file_load(file, NULL), *s = text;
    if (!text) { game_print(file); game_print(" is missing\n"); return; }
    while (*s) {
        char *name, *value, *end;
        while (isspace((unsigned char)*s)) ++s;
        name = s;
        while (*s && !isspace((unsigned char)*s)) ++s;
        char *name_end = s;
        while (*s == ' ' || *s == '\t') ++s;
        if (*s == '"') ++s;
        value = s;
        while (*s && *s != '"' && *s != '\r' && *s != '\n') ++s;
        end = s;
        while (*s && *s != '\n') ++s;
        if (name[0] == '/' || name_end == name || end == value) continue;
        char last = *end;
        *name_end = *end = 0;
        cvar_set(cvar_find(name), value);
        *end = last;
        if (last == 0) break;
    }
    pool_free(text);
}

static void command(char *text) {
    if (!strncmp(text, "exec skill.cfg", 14)) run_settings("skill.cfg");
    else if (!strncmp(text, "reload", 6)) game_events.reload = 1;
    else if (!strncmp(text, "autosave", 8)) game_events.autosave = 1;
}
static void change_level(char *map, char *landmark) {
    if (game_events.next_map[0]) return;
    strncpy(game_events.next_map, map, sizeof game_events.next_map - 1);
    if (landmark) strncpy(game_events.landmark, landmark, sizeof game_events.landmark - 1);
}
static void end_section(const char *name) { (void)name; game_events.ended = 1; }

// The words of the command that client_run hands to the game.
static char command_text[64], *command_word[4];
static int command_words;
static const char *argument(int i) { return i >= 0 && i < command_words ? command_word[i] : ""; }
static const char *arguments(void) { return argument(1); }
static int argument_count(void) { return command_words; }
void client_run(const char *text) {
    strncpy(command_text, text, sizeof command_text - 1);
    command_words = 0;
    for (char *s = command_text; *s && command_words < 4;) {
        while (*s == ' ') *s++ = 0;
        if (*s) command_word[command_words++] = s;
        while (*s && *s != ' ') ++s;
    }
    if (command_words) server.dll.pfnClientCommand(edict_num(PLAYER));
}
void setting_put(const char *name, float value) { cvar_set_float(name, value); }
float setting(const char *name) { return cvar_float(name); }

static void play_event(int flags, const edict_t *by, unsigned short number, float delay, float *origin, float *angles,
                       float x, float y, int i1, int i2, int b1, int b2) {
    (void)flags; (void)delay; (void)origin;
    event_play(number, by, angles, (const float[2]){x, y}, i1, i2, b1, b2);
}
static unsigned short precache_event(int type, const char *name) { (void)type; return (unsigned short)event_number(name); }

// ---- Entities.

static void set_model(edict_t *e, const char *name) {
    if (!valid_edict(e) || !name || !name[0]) return;
    int index = model_index(name);
    Model *m = model_get(index);
    if (!m) { game_print("model was not loaded: "); game_print(name); game_print("\n"); return; }
    e->v.model = string_of(m->name);
    e->v.modelindex = index;
    if (m->type == MODEL_STUDIO) set_size(e, vec3_origin, vec3_origin, 1);
    else set_size(e, m->mins, m->maxs, 1);
}
static int model_frames(int index) { Model *m = model_get(index); return m ? m->frames : 1; }
static void *model_data(edict_t *e) { return valid_edict(e) ? model_tables(e->v.modelindex) : NULL; }
static void pf_set_size(edict_t *e, const float *mins, const float *maxs) { if (valid_edict(e)) set_size(e, mins, maxs, 1); }
static void set_origin(edict_t *e, const float *p) {
    if (!valid_edict(e)) return;
    VectorCopy(p, e->v.origin);
    SV_LinkEdict(e, 0);
}
static edict_t *create_entity(void) { edict_t *e = edict_alloc(); return e ? e : edict_spare(); }
static edict_t *create_named(int classname) { return edict_create((string_t)classname); }
static void remove_entity(edict_t *e) { if (valid_edict(e) && edict_index(e) > PLAYER) edict_free(e); }
static void make_static(edict_t *e) { if (valid_edict(e)) e->v.flags |= FL_KILLME; }

static edict_t *find_in_sphere(edict_t *after, const float *p, float radius) {
    radius *= radius;
    for (int i = edict_index(after) + 1; i < server.count; ++i) {
        edict_t *e = edict_num(i);
        if (e->free || (i == PLAYER && !e->pvPrivateData)) continue;
        float far = 0;
        for (int k = 0; k < 3 && far <= radius; ++k) {
            float d = p[k] < e->v.absmin[k] ? p[k] - e->v.absmin[k] : p[k] > e->v.absmax[k] ? p[k] - e->v.absmax[k] : 0;
            far += d * d;
        }
        if (far < radius) return e;
    }
    return edict_num(0);
}

// Leafs seen from the player's eyes, and for monsters also from the camera in use.
static uint8_t seen[2][1024];
static float seen_time;

static void see_from(const edict_t *e, uint8_t *bits, int add) {
    const HlMap *map = server.map;
    vec3_t eye;
    VectorAdd(e->v.origin, e->v.view_ofs, eye);
    const HlLeaf *leaf = &map->leafs[trace_leaf(eye)];
    int bytes = (map->submodels[0].vis_leafs + 7) / 8, at = 0;
    if (bytes > (int)sizeof seen[0]) bytes = sizeof seen[0];
    if (!add) memset(bits, 0, sizeof seen[0]);
    if (leaf->vis_ofs < 0 || (uint32_t)leaf->vis_ofs >= map->count[SEC_VIS]) { memset(bits, 0xff, (size_t)bytes); return; }
    const uint8_t *in = map->vis + leaf->vis_ofs, *end = map->vis + map->count[SEC_VIS];
    while (at < bytes && in < end) {
        if (*in) bits[at++] |= *in++;
        else if (in + 1 < end) { at += in[1]; in += 2; } else break;
    }
}
static int sees(const uint8_t *bits, const float *p) {
    int bit = trace_leaf(p) - 1;                // leaf 0 is the solid outside
    return bit >= 0 && bit < (int)sizeof seen[0] * 8 && bits[bit >> 3] >> (bit & 7) & 1;
}
static edict_t *find_client(edict_t *e) {
    edict_t *p = edict_num(PLAYER);
    if (!valid_edict(e) || !p->pvPrivateData || p->v.flags & FL_NOTARGET) return edict_num(0);
    if (server.time < seen_time || server.time - seen_time >= 0.1f) {
        seen_time = server.time;
        see_from(p, seen[0], 0);
        memcpy(seen[1], seen[0], sizeof seen[0]);
        if (valid_edict(view_entity)) see_from(view_entity, seen[1], 1);
    }
    vec3_t eye;
    VectorAdd(e->v.origin, e->v.view_ofs, eye);
    return sees(seen[!!(e->v.flags & FL_MONSTER)], eye) ? p : edict_num(0);
}
static edict_t *entities_in_view(edict_t *from) {
    static uint8_t bits[1024];
    edict_t *chain = edict_num(0);
    if (!valid_edict(from)) return NULL;
    see_from(from, bits, 0);
    for (int i = 1; i < server.count; ++i) {
        edict_t *e = edict_num(i);
        vec3_t middle;
        if (e->free) continue;
        VectorAverage(e->v.absmin, e->v.absmax, middle);
        if (sees(bits, middle)) { e->v.chain = chain; chain = e; }
    }
    return chain;
}

// ---- Turning and walking.

static float turn(float ideal, float now, float speed) {
    now = anglemod(now);
    if (now == ideal) return now;
    float move = ideal - now;
    if (move >= 180) move -= 360;
    else if (move <= -180) move += 360;
    if (move > speed) move = speed;
    if (move < -speed) move = -speed;
    return anglemod(now + move);
}
static void change_yaw(edict_t *e) { e->v.angles[1] = turn(e->v.ideal_yaw, e->v.angles[1], e->v.yaw_speed); }
static void change_pitch(edict_t *e) { e->v.angles[0] = turn(e->v.idealpitch, e->v.angles[0], e->v.pitch_speed); }
static void make_vectors(const float *a) { globalvars_t *g = server.globals; AngleVectors(a, g->v_forward, g->v_right, g->v_up); }
static void angle_vectors(const float *a, float *f, float *r, float *u) { AngleVectors(a, f, r, u); }
static void vec_to_angles(const float *in, float *out) { VectorAngles(in, out); }
static int on_floor(edict_t *e) { return valid_edict(e) && SV_CheckBottom(e, WALK_NORMAL); }

static int drop_to_floor(edict_t *e) {
    if (!valid_edict(e)) return 0;
    vec3_t end = {e->v.origin[0], e->v.origin[1], e->v.origin[2] - 256};
    trace_t t = SV_Move(e->v.origin, e->v.mins, e->v.maxs, end, TRACE_NORMAL, e, e->v.flags & FL_MONSTERCLIP);
    if (t.allsolid) return -1;
    if (t.fraction == 1) return 0;
    VectorCopy(t.endpos, e->v.origin);
    SV_LinkEdict(e, 0);
    e->v.flags |= FL_ONGROUND;
    e->v.groundentity = t.ent;
    return 1;
}
static int walk_move(edict_t *e, float yaw, float distance, int mode) {
    if (!valid_edict(e) || !(e->v.flags & (FL_FLY | FL_SWIM | FL_ONGROUND))) return 0;
    yaw = DEG2RAD(yaw);
    vec3_t move = {cosf(yaw) * distance, sinf(yaw) * distance, 0};
    return mode == WALK_WORLD_ONLY ? SV_MoveTest(e, move, 1) : SV_MoveStep(e, move, mode == WALK_NORMAL);
}

// ---- Traces.

static void convert(const trace_t *t, TraceResult *r) {
    r->fAllSolid = t->allsolid; r->fStartSolid = t->startsolid;
    r->fInOpen = t->inopen; r->fInWater = t->inwater;
    r->flFraction = t->fraction;
    VectorCopy(t->endpos, r->vecEndPos);
    r->flPlaneDist = t->plane.dist;
    VectorCopy(t->plane.normal, r->vecPlaneNormal);
    r->pHit = valid_edict(t->ent) ? t->ent : edict_num(0);
    r->iHitgroup = t->hitgroup;
}
static void trace_line(const float *a, const float *b, int type, edict_t *skip, TraceResult *r) {
    trace_t t = SV_Move(a, vec3_origin, vec3_origin, b, type, skip, 0);
    convert(&t, r);
}
static void trace_hull_size(const float *a, const float *b, int type, int size, edict_t *skip, TraceResult *r) {
    // The game counts hulls as the map file does: point, human, large, head.
    static const uint8_t ours[4] = {HULL_POINT, HULL_STAND, HULL_LARGE, HULL_CROUCH};
    const Hull *h = trace_hull(0, ours[size < 0 || size > 3 ? 0 : size]);
    trace_t t = SV_Move(a, h->mins, h->maxs, b, type, skip, 0);
    convert(&t, r);
}
static int trace_monster(edict_t *e, const float *a, const float *b, int type, edict_t *skip, TraceResult *r) {
    if (!valid_edict(e)) return 0;
    trace_t t = SV_Move(a, e->v.mins, e->v.maxs, b, type, skip, e->v.flags & FL_MONSTERCLIP);
    convert(&t, r);
    return t.allsolid || t.fraction != 1;
}
static void trace_model(const float *a, const float *b, int size, edict_t *e, TraceResult *r) {
    static const uint8_t ours[4] = {HULL_POINT, HULL_STAND, HULL_LARGE, HULL_CROUCH};
    const Hull *h = trace_hull(0, ours[size < 0 || size > 3 ? 0 : size]);
    trace_t t;
    if (!valid_edict(e)) return;
    Model *m = model_get(e->v.modelindex);
    int solid = e->v.solid;
    if (m && m->type == MODEL_BRUSH) e->v.solid = SOLID_BSP;
    SV_ClipMoveToEntity(e, a, h->mins, h->maxs, b, &t);
    e->v.solid = solid;
    convert(&t, r);
}
static void trace_toss(edict_t *e, edict_t *skip, TraceResult *r) {
    (void)skip;
    if (!valid_edict(e)) return;
    vec3_t velocity = Vec3(e->v.velocity), at = Vec3(e->v.origin), end;
    trace_t t;
    for (int i = 0; i < 200; ++i) {
        velocity[2] -= e->v.gravity * 800 * 0.05f;
        VectorMA(at, 0.05f, velocity, end);
        t = SV_Move(at, e->v.mins, e->v.maxs, end, TRACE_NORMAL, e, 0);
        VectorCopy(t.endpos, at);
        if (t.fraction < 1) break;
    }
    convert(&t, r);
}
const char *entity_texture(const edict_t *e, const float *a, const float *b) {
    const Model *m = valid_edict(e) ? model_get(e->v.modelindex) : model_get(1);
    float turn[3][4], start[3], end[3];
    if (!m || m->type != MODEL_BRUSH) return NULL;
    turn_matrix(e ? e->v.angles : vec3_origin, e ? e->v.origin : vec3_origin, turn);
    turn_into(turn, a, start);
    turn_into(turn, b, end);
    return trace_texture_name(m->submodel, start, end);
}
static void trace_sphere(const float *a, const float *b, int type, float radius, edict_t *skip, TraceResult *r) {
    (void)radius;
    trace_line(a, b, type, skip, r);
}
static void aim(edict_t *e, float speed, float *out) { (void)e; (void)speed; VectorCopy(server.globals->v_forward, out); }

// ---- Messages to the player.

static void put_message(int to, int type, const float *p, edict_t *e) { (void)to; (void)p; (void)e; message_begin(type); }
static void put_byte(int v) { message_byte(v); }
static void put_long(int v) { message_short(v); message_short(v >> 16); }
static void put_angle(float v) { message_byte((int)(v * (256.0f / 360.0f))); }
static void put_coord(float v) { message_short((int)(v * 8)); }
static int user_message(const char *name, int size) { (void)size; return message_number(name); }

static void alert(ALERT_TYPE type, char *format, ...) {
    char text[512];
    va_list args;
    if (type == at_aiconsole || type == at_logged) return;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    game_print(text);
}
static void light_style(int style, char *pattern) {     // one letter per tenth of a second, 'a' is dark, 'm' normal
    if (style >= 0 && style < 64) strncpy(light_pattern[style], pattern, LIGHT_PATTERN - 1);
}
// Walls are made for the brightest level of a style and drawn darker below it. Some lights are switched on and off all the
// time, so that level stays for a while: a wall made again at each switch costs far more.
enum { LIGHT_STAYS = 10 };
static float light_top[64], light_until[64];
void light_levels(float now[64], float most[64]) {
    for (int i = 0; i < 64; ++i) {
        const char *p = light_pattern[i];
        int n = (int)strlen(p), top = 0;
        for (int k = 0; k < n; ++k) if (p[k] - 'a' > top) top = p[k] - 'a';
        now[i] = n ? (float)(p[(unsigned)(int)(server.time * 10) % (unsigned)n] - 'a') * (1.0f / 12) : 1;
        float level = n ? (float)top * (1.0f / 12) : 1;
        if (level >= light_top[i] || server.time > light_until[i]) { light_top[i] = level; light_until[i] = server.time + LIGHT_STAYS; }
        most[i] = light_top[i];
    }
}

// ---- Marks, particles and bones.

static void particles(const float *p, const float *direction, float color, float count) { effects_particles(p, direction, (int)color, (int)count); }
static int decal_index(const char *name) { return decal_number(name); }
static void static_decal(const float *p, int decal, int entity, int model) {
    (void)model;
    if (entity >= 0 && entity < server.count) entity_decal(edict_num(entity), decal, p, 1);
}
static void bone(const edict_t *e, int i, float *p, float *a) {
    if (!scene_bone(e, i, p)) VectorCopy(e->v.origin, p);
    if (a) VectorCopy(e->v.angles, a);
}
static void attachment(const edict_t *e, int i, float *p, float *a) {
    if (!valid_edict(e) || !scene_attachment(edict_index(e), i, p)) VectorCopy(e->v.origin, p);
    if (a) VectorCopy(e->v.angles, a);
}
static int game_track(const char *number) { int track = atoi(number); return track == 1 ? 0 : track; }     // 1 is not a map's

static void client_text(edict_t *e, const char *format, ...) {      // the only ones sent are for the music
    char text[64];
    va_list args;
    (void)e;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    if (strncmp(text, "cd ", 3)) return;
    if (!strncmp(text + 3, "play", 4)) music_play(game_track(text + 7), 0);
    else if (!strncmp(text + 3, "loop", 4)) music_play(game_track(text + 7), 1);
    else if (!strncmp(text + 3, "stop", 4)) music_play(0, 0);
}

// ---- The rest.

static void *private_alloc(edict_t *e, int32 bytes) { return edict_private(e, bytes); }
static void *private_data(edict_t *e) { return e ? e->pvPrivateData : NULL; }
static void private_free(edict_t *e) { if (e) { pool_free(e->pvPrivateData); e->pvPrivateData = NULL; } }
static const char *text_at(int s) { return string_text((string_t)s); }
static int text_alloc(const char *s) { return (int)string_alloc(s); }
static entvars_t *vars_of(edict_t *e) { return e ? &e->v : NULL; }
static edict_t *at_offset(int offset) { return (edict_t *)((char *)server.edicts + offset); }
static int offset_of(const edict_t *e) { return (int)((const char *)e - (const char *)server.edicts); }
static edict_t *at_index(int i) { return i >= 0 && i < MAX_ENTITIES && !edict_num(i)->free ? edict_num(i) : NULL; }
static edict_t *by_vars(entvars_t *v) { return v ? v->pContainingEntity : NULL; }
static float random_float(float low, float high) { return low + (high - low) * (float)random_long(0, 0xffff) * (1.0f / 65535.0f); }
static void set_view(const edict_t *client, const edict_t *e) { view_entity = client == e ? NULL : (edict_t *)e; }
static float seconds(void) { return server.time; }
static char *info_buffer(edict_t *e) { static char info[] = "\\name\\Player\\model\\gordon"; (void)e; return info; }
static char *pf_info_value(char *info, char *key) { return (char *)info_value(info, key); }
static const char *physics_value(const edict_t *e, const char *key) { (void)e; return info_value(player_info, key); }
static const char *physics_text(const edict_t *e) { (void)e; return player_info; }
static void set_physics_value(const edict_t *e, const char *key, const char *value) {
    static const char *const keys[] = {"hl", "slj", "bj"};
    char kept[3][32];
    (void)e;
    for (int i = 0; i < 3; ++i) {
        strncpy(kept[i], strcmp(keys[i], key) ? info_value(player_info, keys[i]) : value, sizeof kept[i] - 1);
        kept[i][sizeof kept[i] - 1] = 0;
    }
    snprintf(player_info, sizeof player_info, "\\hl\\%s\\slj\\%s\\bj\\%s", kept[0], kept[1], kept[2]);
}
static void set_speed(const edict_t *e, float speed) { ((edict_t *)e)->v.maxspeed = speed; }

// Functions with nothing to do. The board's calling convention lets one serve any argument list.
static int zero(void) { return 0; }
static int one(void) { return 1; }
static const char *blank(void) { return ""; }
static int half_light(void) { return 128; }
static int entity_count(void) { return server.count; }

// The usual CRC-32. The path graph files hold tables ordered by it.
static void crc_begin(CRC32_t *crc) { *crc = 0xFFFFFFFF; }
static void crc_add_byte(CRC32_t *crc, unsigned char byte) {
    static const uint32_t table[16] = {     // half a byte at a time
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    uint32_t c = *crc ^ byte;
    c = c >> 4 ^ table[c & 15];
    *crc = c >> 4 ^ table[c & 15];
}
static void crc_add(CRC32_t *crc, void *data, int length) {
    for (const unsigned char *p = data; length-- > 0; ++p) crc_add_byte(crc, *p);
}
static CRC32_t crc_end(CRC32_t crc) { return crc ^ 0xFFFFFFFF; }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"
#pragma GCC diagnostic ignored "-Wcast-function-type"
#define NOTHING ((void *)zero)
static enginefuncs_t functions = {
    .pfnPrecacheModel = (void *)model_precache, .pfnPrecacheSound = (void *)one, .pfnSetModel = set_model,
    .pfnModelIndex = model_index, .pfnModelFrames = model_frames, .pfnSetSize = pf_set_size, .pfnChangeLevel = change_level,
    .pfnGetSpawnParms = NOTHING, .pfnSaveSpawnParms = NOTHING, .pfnVecToYaw = SV_VecToYaw, .pfnVecToAngles = vec_to_angles,
    .pfnMoveToOrigin = SV_MoveToOrigin, .pfnChangeYaw = change_yaw, .pfnChangePitch = change_pitch,
    .pfnFindEntityByString = edict_find, .pfnGetEntityIllum = (void *)half_light, .pfnFindEntityInSphere = find_in_sphere,
    .pfnFindClientInPVS = find_client, .pfnEntitiesInPVS = entities_in_view, .pfnMakeVectors = make_vectors,
    .pfnAngleVectors = angle_vectors, .pfnCreateEntity = create_entity, .pfnRemoveEntity = remove_entity,
    .pfnCreateNamedEntity = create_named, .pfnMakeStatic = make_static, .pfnEntIsOnFloor = on_floor,
    .pfnDropToFloor = drop_to_floor, .pfnWalkMove = walk_move, .pfnSetOrigin = set_origin, .pfnEmitSound = sound_start,
    .pfnEmitAmbientSound = sound_at_place, .pfnTraceLine = trace_line, .pfnTraceToss = trace_toss, .pfnTraceMonsterHull = trace_monster,
    .pfnTraceHull = trace_hull_size, .pfnTraceModel = trace_model, .pfnTraceTexture = entity_texture,
    .pfnTraceSphere = trace_sphere, .pfnGetAimVector = aim, .pfnServerCommand = command, .pfnServerExecute = NOTHING,
    .pfnClientCommand = (void *)client_text, .pfnParticleEffect = particles, .pfnLightStyle = light_style, .pfnDecalIndex = decal_index,
    .pfnPointContents = SV_PointContents, .pfnMessageBegin = put_message, .pfnMessageEnd = message_end,
    .pfnWriteByte = put_byte, .pfnWriteChar = put_byte, .pfnWriteShort = message_short, .pfnWriteLong = put_long,
    .pfnWriteAngle = put_angle, .pfnWriteCoord = put_coord, .pfnWriteString = message_text, .pfnWriteEntity = message_short,
    .pfnCVarRegister = cvar_register, .pfnCVarGetFloat = cvar_float, .pfnCVarGetString = cvar_string,
    .pfnCVarSetFloat = cvar_set_float, .pfnCVarSetString = cvar_set_string, .pfnAlertMessage = alert,
    .pfnEngineFprintf = NOTHING, .pfnPvAllocEntPrivateData = private_alloc, .pfnPvEntPrivateData = private_data,
    .pfnFreeEntPrivateData = private_free, .pfnSzFromIndex = text_at, .pfnAllocString = text_alloc, .pfnGetVarsOfEnt = vars_of,
    .pfnPEntityOfEntOffset = at_offset, .pfnEntOffsetOfPEntity = offset_of, .pfnIndexOfEdict = edict_index,
    .pfnPEntityOfEntIndex = at_index, .pfnFindEntityByVars = by_vars, .pfnGetModelPtr = model_data, .pfnRegUserMsg = user_message,
    .pfnAnimationAutomove = NOTHING, .pfnGetBonePosition = bone, .pfnFunctionFromName = method_number, .pfnNameForFunction = method_name,
    .pfnClientPrintf = NOTHING, .pfnServerPrint = game_print, .pfnCmd_Args = arguments, .pfnCmd_Argv = argument,
    .pfnCmd_Argc = argument_count, .pfnGetAttachment = attachment, .pfnCRC32_Init = crc_begin, .pfnCRC32_ProcessBuffer = crc_add,
    .pfnCRC32_ProcessByte = crc_add_byte, .pfnCRC32_Final = crc_end, .pfnRandomLong = random_long, .pfnRandomFloat = random_float,
    .pfnSetView = set_view, .pfnTime = seconds, .pfnCrosshairAngle = NOTHING, .pfnLoadFileForMe = file_load,
    .pfnFreeFile = file_free, .pfnEndSection = end_section, .pfnCompareFileTime = file_times, .pfnGetGameDir = game_folder,
    .pfnCvar_RegisterVariable = cvar_register, .pfnFadeClientVolume = NOTHING, .pfnSetClientMaxspeed = set_speed,
    .pfnCreateFakeClient = NOTHING, .pfnRunPlayerMove = NOTHING, .pfnNumberOfEntities = entity_count,
    .pfnGetInfoKeyBuffer = info_buffer, .pfnInfoKeyValue = pf_info_value, .pfnSetKeyValue = NOTHING,
    .pfnSetClientKeyValue = NOTHING, .pfnIsMapValid = (void *)one, .pfnStaticDecal = static_decal, .pfnPrecacheGeneric = (void *)one,
    .pfnGetPlayerUserId = (void *)one, .pfnBuildSoundMsg = NOTHING, .pfnIsDedicatedServer = zero, .pfnCVarGetPointer = cvar_find,
    .pfnGetPlayerWONId = NOTHING, .pfnInfo_RemoveKey = NOTHING, .pfnGetPhysicsKeyValue = physics_value,
    .pfnSetPhysicsKeyValue = set_physics_value, .pfnGetPhysicsInfoString = physics_text, .pfnPrecacheEvent = precache_event,
    .pfnPlaybackEvent = play_event, .pfnSetFatPVS = NOTHING, .pfnSetFatPAS = NOTHING, .pfnCheckVisibility = (void *)one,
    .pfnDeltaSetField = NOTHING, .pfnDeltaUnsetField = NOTHING, .pfnDeltaAddEncoder = NOTHING, .pfnGetCurrentPlayer = zero,
    .pfnCanSkipPlayer = NOTHING, .pfnDeltaFindField = NOTHING, .pfnDeltaSetFieldByIndex = NOTHING,
    .pfnDeltaUnsetFieldByIndex = NOTHING, .pfnSetGroupMask = NOTHING, .pfnCreateInstancedBaseline = NOTHING,
    .pfnCvar_DirectSet = cvar_set, .pfnForceUnmodified = NOTHING, .pfnGetPlayerStats = NOTHING, .pfnAddServerCommand = NOTHING,
    .pfnVoice_GetClientListening = NOTHING, .pfnVoice_SetClientListening = NOTHING, .pfnGetPlayerAuthId = (void *)blank,
    .pfnSequenceGet = NOTHING, .pfnSequencePickSentence = NOTHING, .pfnGetFileSize = file_size,
    .pfnGetApproxWavePlayLen = NOTHING, .pfnIsCareerMatch = zero, .pfnGetLocalizedStringLength = NOTHING,
    .pfnRegisterTutorMessageShown = NOTHING, .pfnGetTimesTutorMessageShown = NOTHING, .ProcessTutorMessageDecayBuffer = NOTHING,
    .ConstructTutorMessageDecayBuffer = NOTHING, .ResetTutorMessageDecayData = NOTHING, .pfnQueryClientCvarValue = NOTHING,
    .pfnQueryClientCvarValue2 = NOTHING, .pfnCheckParm = NOTHING, .pfnPEntityOfEntIndexAllEntities = at_index};
#pragma GCC diagnostic pop

void callbacks_connect(void) {
    for (unsigned i = 0; i < sizeof own_cvars / sizeof *own_cvars; ++i) cvar_register(&own_cvars[i]);
    GiveFnptrsToDll(&functions, server.globals);
    GetEntityAPI(&server.dll, INTERFACE_VERSION);
}

void callbacks_new_map(void) {
    view_entity = NULL;
    seen_time = -1;
    memset(&game_events, 0, sizeof game_events);
    player_info[0] = 0;
    log_length = 0;
    game_log[0] = 0;
    memset(light_pattern, 0, sizeof light_pattern);
    memset(light_top, 0, sizeof light_top);
    messages_clear();
}

// Heap calls made by the C++ code itself.
void *calloc(size_t n, size_t size) { return pool_alloc((uint32_t)(n * size)); }
void *malloc(size_t size) { return pool_alloc((uint32_t)size); }
void free(void *p) { pool_free(p); }
void *_Znwj(unsigned size) { return pool_alloc(size); }
void *_Znaj(unsigned size) { return pool_alloc(size); }
void _ZdlPv(void *p) { pool_free(p); }
void _ZdaPv(void *p) { pool_free(p); }
void _ZdlPvj(void *p, unsigned size) { (void)size; pool_free(p); }
void _ZdaPvj(void *p, unsigned size) { (void)size; pool_free(p); }
