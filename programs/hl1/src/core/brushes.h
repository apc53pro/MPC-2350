// The map's brush entities (doors, walls, water, ladders). brushes_load puts them where the map does;
// in the game scene_update keeps them where they are now.
#ifndef HL_BRUSHES_H
#define HL_BRUSHES_H
#include "hl_map.h"
#include "mix.h"
enum { MAX_BRUSHES = 512 };
enum { BRUSH_SOLID = 1, BRUSH_LADDER = 2, BRUSH_LIQUID = 4, BRUSH_DRAWN = 8, BRUSH_FLAT = 16, BRUSH_UNLIT = 32 };      // flat: drawn in one color; unlit: at full brightness, as see-through ones are
typedef struct { uint16_t model; uint8_t flags; int8_t contents; uint8_t mix, amount; float origin[3], angles[3]; uint32_t color; } HlBrush;     // color: 0xBBGGRR; amount: 0 to 255
extern HlBrush brushes[MAX_BRUSHES];
extern int brush_count;
void brush_shown(HlBrush *b, int render_mode, int amount, uint32_t color, int liquid);       // sets how it is drawn
void brushes_load(const HlMap *map);
#endif
