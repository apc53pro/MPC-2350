// Finds the map surfaces in view, nearest first, as clipped screen polygons.
#ifndef HL_WORLD_H
#define HL_WORLD_H
#include "../core/hl_map.h"

enum { SCREEN_W = 640, SCREEN_H = 480, MAX_POLY = 64 };
#define NEAR_W 4.0f
#define MAX_W_RATIO 60.0f       // the GPU allows 64 within one triangle

typedef struct { float x, y, w, s, t; } ViewVert;       // in view when |x| <= w and |y| <= w
typedef struct { float x, y, z, inv_w, s, t; } ScreenVert;     // pixels, depth 0..1, texels of the full-size texture
// nearest: view depth of the closest corner. brush: index into brushes, -1 for the world.
// face: ~side for a box, whose number is then in brush. Sides: 0 to 3 around, 4 top, 5 bottom.
typedef void (*FaceSink)(int face, int brush, const ScreenVert *v, int count, float nearest);

int  world_init(const HlMap *map);                          // 0 if the arena is full
void world_draw(const float eye[3], const float angles[3], float fov, FaceSink sink);     // the map and the solid brushes
void world_brush(int index);                                // one of the others, after world_draw
// A box turned about its upright axis, after world_draw. Not drawn if no visible part of the map holds it.
void world_box(int number, const float origin[3], const float mins[3], const float maxs[3], float yaw);
// For models, after world_draw. The corner in view space and, if it is in view, on screen. Returns the sides it is
// outside of, 0 for none. world_cut: the part of a polygon in view; 0 corners if there is none.
int  world_corner(const float p[3], ViewVert *view, ScreenVert *screen);
int  world_cut(const ViewVert *v, int count, ScreenVert *out);
int  world_box_seen(const float low[3], const float high[3]);       // in a visible part of the map, whether or not it is ahead
int  world_box_ahead(const float low[3], const float high[3]);      // not outside the view, whether or not a wall hides it
// For those two before world_draw, which does the same.
void world_look(const float eye[3], const float angles[3], float fov);
// The lit surface below a point: its face, and where on it. Returns -1 if there is none.
int  world_below(const float p[3], float *s, float *t);
void world_axes(const float angles[3], float forward[3], float right[3], float up[3]);
#endif
