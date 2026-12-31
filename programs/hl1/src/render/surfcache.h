// Lit surfaces and plain textures in graphics memory, made when first needed.
#ifndef HL_SURFCACHE_H
#define HL_SURFCACHE_H
#include "records.h"
#include "../core/hl_map.h"

typedef struct { uint32_t uploaded, made, reused, late, relit, waiting, bake_us; } SurfStats;    // bytes, then surfaces; late: over budget; relit: changed in place; waiting: to be
extern SurfStats surf_stats;

int  surf_init(const HlMap *map);               // after brushes_load; 0 if the arena is full
void surf_begin_frame(uint32_t upload_budget);  // bytes
void surf_forget_all(void);                     // graphics memory was lost
// The surface with its light. Falls back to another mip that is there already; 0: draw the average color.
int  surf_get(int face, int mip, GpuTexture *out);
// A texture without light, repeating. May use twice the budget, as it stands in for many surfaces. small: for polygons that repeat it many times.
int  surf_plain(int texture, int small, GpuTexture *out);
// Brightness of each light style: now, and the most a flickering one reaches. Surfaces are made with the latter and follow
// it as the budget allows; surf_tint has what is missing to the light now.
void surf_set_light(const float now[64], const float most[64]);
uint32_t surf_light_at(int face, float s, float t);     // now, 0xBBGGRR
uint32_t surf_light_near(int face, float s, float t);   // of the closest sample: for corners of a surface that is still to be made
int  surf_tint(int face, const ScreenVert *v, int count, uint32_t *colors);     // for each corner. 0: nothing is missing
// Lights that move or last a moment. Surfaces near them change in place, as a second budget allows.
typedef struct { float origin[3], radius; uint8_t rgb[3], zero; } SurfSpot;
enum { MAX_SPOTS = 12 };
void surf_set_spots(const SurfSpot *from, int count);
uint32_t surf_spots_at(const float p[3]);               // what they add to the light at a point, 0xBBGGRR
void surf_unlit(int on);                                // the next faces are at full brightness, with their decals
void surf_moved(const float origin[3]);                 // the brush model that the next faces belong to; NULL: the world
void surf_touch(int face, int low, int high);           // these rows of light samples have new decals
// Room for the texture of a sprite's frame. Returns 0: none now; 1: it is there; 2: fill `texels`, width * height.
int  surf_holds(int owner);              // is it there now?
int  surf_sprite(int owner, int width, int height, GpuTexture *out, uint16_t **texels);
enum { SPRITE_OWNERS = 8192 };
int  surf_flush(void);                          // sends this frame's new texels; negative on failure
#endif
