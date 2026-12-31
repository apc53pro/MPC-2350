// Moving a box or a point through the map's collision trees.
#ifndef HL_TRACE_H
#define HL_TRACE_H
#include "hl_map.h"

enum { HULL_STAND, HULL_CROUCH, HULL_POINT, HULL_LARGE };
#ifndef CONTENTS_EMPTY       // the engine headers define the same values as macros
enum { CONTENTS_EMPTY = -1, CONTENTS_SOLID = -2, CONTENTS_WATER = -3, CONTENTS_SKY = -6 };
#endif

typedef struct Trace {
    int all_solid, start_solid, in_open, in_water;
    float fraction, end[3], normal[3], dist;
    int brush;              // index into brushes, -1 for the world, -2 for no hit
} Trace;

// The first four fields sit where Valve's movement code expects its own hull type.
typedef struct {
    const HlClipNode *clip;     // NULL: walk the drawing tree instead (point hull)
    const HlPlane *planes;
    int first, last;
    float mins[3], maxs[3];
} Hull;

void trace_init(const HlMap *map);
// The tree of a box, valid until the next call.
const Hull *trace_box(const float mins[3], const float maxs[3]);
void turn_matrix(const float angles[3], const float origin[3], float m[3][4]);
void turn_into(float m[3][4], const float in[3], float out[3]);         // world to model
void turn_out_of(float m[3][4], const float in[3], float out[3]);       // model to world
const Hull *trace_hull(int model, int size);
int  trace_contents(const Hull *hull, int node, const float p[3]);
void trace_hull_move(const Hull *hull, const float start[3], const float end[3], Trace *out);
// Against the world and every solid brush. ignore: a brush to skip, or -2 for none.
void trace_move(const float start[3], const float end[3], int size, int ignore, Trace *out);
int  trace_point(const float p[3]);                 // contents, water brushes included
int  trace_stuck(const float p[3], int size);       // brush, -1 world, -2 free
const char *trace_texture_name(int model, const float start[3], const float end[3]);     // of the first face on the way, in the model's space. NULL if none
int  trace_leaf(const float p[3]);                  // the leaf holding a point
#endif
