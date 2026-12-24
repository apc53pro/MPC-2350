// The map's brush entities (doors, walls, water, ladders). brushes_load puts them where the map does;
// in the game scene_update keeps them where they are now.
#ifndef HL_BRUSHES_H
#define HL_BRUSHES_H
#include "hl_map.h"
enum { MAX_BRUSHES = 512 };
enum { BRUSH_SOLID = 1, BRUSH_LADDER = 2, BRUSH_LIQUID = 4, BRUSH_DRAWN = 8, BRUSH_GLASS = 16, BRUSH_FLAT = 32 };      // flat: drawn in one color
typedef struct { uint16_t model; uint8_t flags; int8_t contents; float origin[3], angles[3]; uint32_t color; } HlBrush;     // color: 0xBBGGRR
extern HlBrush brushes[MAX_BRUSHES];
extern int brush_count;
void brushes_load(const HlMap *map);
#endif
