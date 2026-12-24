// Bullet marks, blood, scorches and painted signs. They become part of a surface's texels, so drawing them costs nothing.
#ifndef HL_DECALS_H
#define HL_DECALS_H
#include "../core/hl_map.h"

enum { MAX_DECALS = 1024 };
// On one face. s, t: the middle, in full-size texels from the face's first light sample. lasting: 0 may be replaced by later ones.
typedef struct { uint16_t face; uint8_t texture, lasting; int16_t s, t; } Decal;

int  decals_init(const HlMap *map);         // for a new map, which has none; 0 if the arena is full
int  decal_number(const char *name);        // "{shot1". -1 if there is none
// On the surfaces of a brush model close to a point, which is in the model's own space. submodel 0: the world.
void decal_add(int texture, int submodel, const float p[3], int lasting);
int  decals_copy(Decal *to);                // all of them, for a saved game. Returns how many
void decals_put(const Decal *from, int count);
// For baking a face in one mip: 0 if none is on it. Then decals_mix puts them over a row of the texture's colors.
int  decals_begin(int face, int mip);
int  decals_on_row(int y);
void decals_mix(int y, uint16_t *row, int width);
#endif
