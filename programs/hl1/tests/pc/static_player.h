// A player who walks among brushes that never move, for testing move.c without the game code.
#include "../../src/core/move.h"
typedef struct {
    float origin[3], velocity[3], angles[3], eye;
    int hull, on_ground, water_level, fly;
} Player;
void static_init(const HlMap *map);             // after brushes_load
int  move_spawn(Player *p);                     // at info_player_start; 0 if there is none
void move_player(Player *p, const MoveInput *in, float seconds);
// The movement code's own trace, for comparison with trace_move. Returns the brush, as Trace does.
int  static_trace(const float start[3], const float end[3], int size, float *fraction, float normal[3]);
