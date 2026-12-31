// Valve's own player movement code, and its view of the things around the player.
#ifndef HL_MOVE_H
#define HL_MOVE_H
#include "hl_map.h"
enum { MOVE_ATTACK = 1, MOVE_JUMP = 2, MOVE_CROUCH = 4, MOVE_FORWARD = 8, MOVE_BACK = 16, MOVE_USE = 32,
       MOVE_LEFT = 512, MOVE_RIGHT = 1024, MOVE_ATTACK2 = 2048, MOVE_RELOAD = 8192 };        // the SDK's button bits
typedef struct { float forward, side, up; unsigned buttons; int impulse; } MoveInput;     // impulse: the game's number for a single action
struct playermove_s;
struct Trace;                                       // trace.h
extern struct playermove_s pm;                      // see pm_defs.h
// contents: what is at a point, water brushes included.
void move_init(const HlMap *map, int (*contents)(const float *p));
// Against the hit boxes of a physent that has a studiomodel, for a mover of this half size.
extern int (*move_body)(int entity, const float *start, const float *end, const float *half, struct Trace *out, int *group);
struct model_s *move_model(int submodel);           // for the physent field of that name
const char *info_value(const char *info, const char *key);       // from a list of \name\value pairs
#endif
