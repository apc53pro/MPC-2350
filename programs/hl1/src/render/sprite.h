// Explosions, flashes, glows and streaks of light. They stand in the map and face the player.
#ifndef HL_SPRITE_H
#define HL_SPRITE_H
#include <stdint.h>
#include "../core/mix.h"

typedef struct {
    int sprite, frame;              // from sprite_find
    float origin[3], angles[3], scale;
    uint8_t mix, amount, over;      // amount: how much of it, 0 to 255; over: in front of everything
    uint32_t rgb;                   // 0xBBGGRR
} Sprite;
// A line facing the player, in one color or with a sprite along it: t is how many times the sprite has repeated at each end.
typedef struct { float a[3], b[3], width, ta, tb; int sprite, frame; uint8_t mix, amount[2]; uint32_t rgb; } Streak;     // sprite: -1 for none; amount: at each end
enum { MAX_SPRITES_SHOWN = 160, MAX_STREAKS = 700 };
extern Sprite sprites_shown[MAX_SPRITES_SHOWN];         // filled each frame, like the figures
extern Streak streaks[MAX_STREAKS];
extern int sprite_count, streak_count;

int  sprite_find(const char *name);         // "sprites/blood.spr". A number that holds for this map, or -1
int  sprite_frames(int sprite);
void sprites_new_map(void);
// After world_draw and everything solid, the farthest first.
void sprites_begin(const float eye[3], const float angles[3]);
void sprite_draw(const Sprite *s);
void streaks_draw(void);
#endif
