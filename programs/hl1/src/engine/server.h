// The engine side of Valve's game code: shared state, and the names that code
// adapted from Xash3D expects.
#ifndef HL_SERVER_H
#define HL_SERVER_H
#include "../core/valve.h"
#include "../core/hl_map.h"
#include "../core/trace.h"
#include "mathlib.h"
#include "const.h"
#include "usercmd.h"            // before eiface.h, which only mentions its type
#include "progdefs.h"
#include "edict.h"
#include "eiface.h"

// Valve's header has these commented out.
#ifndef CONTENTS_CURRENT_0
enum { CONTENTS_CURRENT_0 = -9, CONTENTS_CURRENT_DOWN = -14, CONTENTS_TRANSLUCENT = -15 };
#endif

enum { MAX_ENTITIES = 900, PLAYER = 1, STRING_BYTES = 128 << 10, HEAP_BYTES = 1152 << 10, HEAP_RESERVE = 48 << 10, STEP_SIZE = 18, MAX_VELOCITY = 2000,
       STOP_SPEED = 100, FRICTION = 4 };
enum { WALK_NORMAL, WALK_WORLD_ONLY, WALK_CHECK_ONLY };
enum { TRACE_NORMAL, TRACE_NO_MONSTERS, TRACE_MISSILE };

typedef enum { MODEL_BRUSH, MODEL_SPRITE, MODEL_STUDIO } ModelType;
typedef struct {
    const char *name;
    ModelType type;
    int submodel, frames;
    vec3_t mins, maxs;
    int figure, sprite;                         // for figure.h and sprite.h: its number + 1, -1 if there is none, 0 if not asked yet
    const void *tables;                         // for model_tables, once `looked` is set
    int looked, size;                           // size: the largest side of its smallest pose
} Model;

typedef struct {
    edict_t *edicts;
    int count;                                  // entities that may be in use
    globalvars_t *globals;
    DLL_FUNCTIONS dll;
    float time, frametime;                      // seconds
    int active;                                 // 0 while the map loads
    const HlMap *map;
} Server;
extern Server server;

typedef struct { int entities, skipped, thinks, private_bytes, string_bytes; const char *unknown[8]; } GameStats;
extern GameStats game_stats;                    // skipped: entities of a class the game does not have

// edict.c
int  game_init(void);                           // once, before any map is loaded; 0 if memory is short
// Loading a map: prepare, then spawn or save_restore, then activate.
void game_prepare(const HlMap *map, const char *name, const char *landmark);    // landmark: where the player arrives, or ""
void game_spawn(void);                          // from the map's entity text
void game_activate(int settle);                 // settle: for entities that are new
int  valid_edict(const edict_t *e);
int  edict_index(const edict_t *e);
edict_t *edict_alloc(void);                     // NULL if there is no room
void edict_free(edict_t *e);
void edict_free_marked(void);                   // those the game no longer wants
void *file_memory(uint32_t bytes);              // NULL if the heap is nearly full; give back with pool_free
void *edict_private(edict_t *e, int bytes);
edict_t *edict_create(string_t classname);      // NULL if the class is unknown or there is no room
edict_t *edict_create_at(edict_t *e, string_t classname);      // in this record, whatever it held
edict_t *edict_find(edict_t *after, const char *field, const char *value);
string_t string_alloc(const char *text);        // the same text always gives the same string
const char *string_text(string_t s);
string_t string_of(const char *text);           // text that stays where it is

edict_t *edict_spare(void);                     // for game code that cannot cope with "no entity"

// callbacks.c
void callbacks_connect(void);                   // hands the function table to the game
void callbacks_new_map(void);
void game_print(const char *text);              // messages from the game code, kept in game_log
extern char game_log[4096];
int  sound_place(int entity, float place[3]);   // where its sounds come from; 0 if it is gone
const char *entity_texture(const edict_t *e, const float *a, const float *b);     // on the way from a to b; NULL if none
void sound_start(edict_t *e, int channel, const char *name, float volume, float falloff, int flags, int pitch);
int32 random_long(int32 low, int32 high);
extern edict_t *view_entity;                    // whose eyes the player sees through
extern char player_info[256];                   // name and value pairs PM_Move reads
// What the game asked for. next_map: to go to, with the player keeping the place relative to the landmark.
extern struct GameEvents { int reload, autosave, ended; char next_map[32], landmark[32]; } game_events;
void setting_put(const char *name, float value);
float setting(const char *name);
enum { LIGHT_PATTERN = 64 };
extern char light_pattern[64][LIGHT_PATTERN];   // of each light style: a letter for each tenth of a second, 'a' dark, 'm' normal
void light_levels(float now[64], float most[64]);       // brightness, 1 is normal; most: the brightest it was in the last seconds

// models.c
void models_new_map(void);
int  model_index(const char *name);             // 0 if it was not precached
int  model_precache(const char *name);
void *model_tables(int index);                  // a studiohdr_t, or NULL
Model *model_get(int index);                    // NULL if there is none
int  model_figure(Model *m);                    // its number for figure.h, or -1
int  model_sprite(Model *m);                    // for sprite.h, or -1

// body.c
void body_new_map(void);
int  body_blocks(const edict_t *e);             // do its hit boxes stop everything, not only shots?
struct Trace;
// The move of a box, from its middle to `half`, against the entity's hit boxes. 0: use its bounds instead.
int  body_trace(const edict_t *e, const float *start, const float *end, const float *half, struct Trace *out, int *group);

// link.c
void link_new_map(void);
void SV_LinkEdict(edict_t *e, int touch_triggers);
void SV_UnlinkEdict(edict_t *e);
trace_t SV_Move(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore, int monster_clip);
trace_t SV_MoveNoEnts(const float *start, const float *mins, const float *maxs, const float *end, int type, edict_t *ignore);
void SV_ClipMoveToEntity(edict_t *e, const float *start, const float *mins, const float *maxs, const float *end, trace_t *out);
int  SV_PointContents(const float *p);          // moving water counts as water
int  SV_TruePointContents(const float *p);
void trace_to_globals(const trace_t *t);
void set_size(edict_t *e, const float *mins, const float *maxs, int relink);
// Linked entities whose box touches the given one, in the order of their numbers. PLACE_CONTENTS: water and ladders;
// PLACE_PASSIVE: what nothing collides with.
enum { PLACE_NONE, PLACE_SOLID, PLACE_TRIGGER, PLACE_CONTENTS, PLACE_PASSIVE };
int  link_next(int after, int kind, const float *low, const float *high);       // an entity number, or 0
int  link_list(uint16_t *out, const float *low, const float *high, int flags);      // all kinds, with one of these flags or any if 0
int  link_box(int i, float low[3], float high[3]);      // around where it was linked, from fast memory. 0: it is not

// client.c
#include "../core/move.h"
void client_spawn(void);                        // a new player
void client_restore(void);                      // one that came out of a saved game
void client_run(const char *text);              // a command as typed: weapon_shotgun
void client_kick(int axis, float degrees);      // of the view, by a shot
extern int view_fov;                            // degrees; less through a sight
void client_command(const MoveInput *in, int ms);
void game_frame(const MoveInput *in, float seconds);    // the player, then everything else
void client_fly(int on);                        // through walls
void client_view(float eye[3], float angles[3]);
extern float view_angles[3];                    // where the player looks
extern struct Spot { int set; float origin[3], yaw; } go_to;     // for tests: put the player there, flying

// scene.c
void scene_new_map(void);
void scene_update(void);                        // hands what the player can see to the renderer

int  scene_attachment(int entity, int number, float place[3]);      // of its model: the end of a gun, for example. 0: the entity's middle

int  scene_pose(const edict_t *e);              // fills figure_bone. 0 if its model is not known
int  scene_bone(const edict_t *e, int number, float place[3]);     // 0 if it is not known

// effects.c: what lasts a moment: explosions, sparks, smoke, beams, splinters and light.
void effects_new_map(void);
enum { MAX_LIT = 64, EF_LIGHTS = EF_BRIGHTLIGHT | EF_DIMLIGHT | EF_LIGHT };
extern uint16_t effects_lit[MAX_LIT];           // entities that give light, as scene_update found them in the last frame
extern int effects_lit_count;
void effects_message(const uint8_t *data, int bytes);   // a temporary entity
void effects_update(const float eye[3], const float angles[3]);     // moves them on. Sets the lights of this frame
void effects_show(void);                        // hands them to the renderer
void effects_flash(const float p[3], int type, int held);       // at the end of a gun
void effects_particles(const float p[3], const float direction[3], int color, int count);
void effects_hit(const float from[3], const trace_t *t);        // a bullet: its mark, dust and sparks
void effects_tracer(const float a[3], const float b[3]);
void effects_shell(const float p[3], const float velocity[3], float yaw, const char *model, int shotgun);
void effects_gauss(const float from[3], const float direction[3], int primary, float damage);
void effects_beam(const edict_t *e);            // one that stays
uint32_t effects_light(const float p[3], uint32_t light);       // with that of moving lights added
void entity_decal(const edict_t *e, int texture, const float p[3], int lasting);
int  effect_strength(const edict_t *e);         // renderamt as its renderfx changes it now, 0 to 255
uint32_t effect_color(const edict_t *e);

// events.c: what the original's client does when a weapon fires or a train changes speed.
int  event_number(const char *name);
void event_play(int number, const edict_t *by, const float *angles, const float spread[2], int i1, int i2, int b1, int b2);

// hud.c
enum { HUD_MESSAGES = 128 };                    // numbers from here on belong to it
int  hud_message_number(const char *name);      // 0 if the display does not use it
void hud_message(int number, const uint8_t *data, int bytes);
void hud_reset(void);                           // for a new or loaded game
void hud_draw(int crosshair);
void hud_geiger(float seconds);
// Choosing weapons: a number key's slot, or steps of the wheel. hud_choose returns the command, or NULL.
void hud_slot(int slot);
void hud_step(int steps);
int  hud_choosing(void);
const char *hud_choose(void);
typedef struct { int sequence, body; float start; } HeldWeapon;
extern HeldWeapon held_weapon;                  // its animation
void held_animate(int sequence, int body);

// save.c: levels and games on the card, in /hl.
enum { SAVE_AUTO, SAVE_QUICK, SAVE_SLOTS = 7 };
typedef struct { int used; char map[32]; float time; } SaveInfo;
void save_forget_levels(void);                  // for a new game
int  save_level(void);                          // the map as it is now, before leaving it. 0 if it could not be written
int  save_restore(const char *map);             // after game_prepare. 0 if the map was not visited yet
int  save_neighbors(const char *from, const char *landmark);     // the player and what comes along. 0: the player is not there
int  save_game(int slot);
int  save_open(int slot, SaveInfo *info);       // unpacks a saved game's levels
void save_look(int slot, SaveInfo *info);
int  save_newest(void);                         // the slot used last, or -1
uint32_t method_number(const char *name);
const char *method_name(uint32_t method);

// messages.c
void message_begin(int type);
void message_byte(int v);
void message_short(int v);
void message_text(const char *s);
void message_end(void);
int  message_number(const char *name);
void messages_clear(void);
int  title_text(const char *name, char *to, int size);      // the first line of a text in titles.txt; 0 if there is none
enum { MESSAGE_CHANNELS = 5 };
typedef struct { char text[512]; float x, y, start, fade_in, hold, fade_out; uint8_t color[3], start_color[3]; float letter, bright; uint8_t flicker; } GameText;     // letter: seconds from one to the next, each bright in start_color at first
void message_title(const char *name);           // shows a text of titles.txt
const GameText *message_shown(int channel, float *strength);        // NULL if it shows nothing now
int  message_fade(uint8_t color[3], int *times);        // how much the screen is covered, 0 to 255, or multiplied

// physics.c, monster_move.c
void physics_frame(float seconds);
void SV_Impact(edict_t *a, edict_t *b, trace_t *t);
int  SV_PlayerRunThink(edict_t *e, float seconds, float time);
void SV_UpdateBaseVelocity(edict_t *e);
void SV_CheckVelocity(edict_t *e);
int  SV_CheckBottom(edict_t *e, int mode);
void SV_WaterMove(edict_t *e);
float SV_VecToYaw(const float *v);
int  SV_MoveStep(edict_t *e, float *move, int relink);
int  SV_MoveTest(edict_t *e, float *move, int relink);
void SV_MoveToOrigin(edict_t *e, const float *goal, float distance, int type);

static inline edict_t *edict_num(int i) { return server.edicts + i; }
#define FBitSet(flags, bits) ((flags) & (bits))
#define SetBits(flags, bits) ((flags) |= (bits))
#define ClearBits(flags, bits) ((flags) &= ~(bits))
#define VectorIsNull(v) ((v)[0] == 0 && (v)[1] == 0 && (v)[2] == 0)
#define VectorAverage(a, b, o) ((o)[0] = ((a)[0] + (b)[0]) * 0.5f, (o)[1] = ((a)[1] + (b)[1]) * 0.5f, (o)[2] = ((a)[2] + (b)[2]) * 0.5f)
#define Vec3(v) {(v)[0], (v)[1], (v)[2]}
#define DEG2RAD(a) ((a) * 0.0174532925199433f)
static inline int boxes_touch(const float *amin, const float *amax, const float *bmin, const float *bmax) {
    return !(amin[0] > bmax[0] || amin[1] > bmax[1] || amin[2] > bmax[2] || amax[0] < bmin[0] || amax[1] < bmin[1] || amax[2] < bmin[2]);
}
#endif
