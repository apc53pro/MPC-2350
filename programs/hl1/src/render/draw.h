// One frame of the map: picks the texture for each surface and queues it.
#ifndef HL_DRAW_H
#define HL_DRAW_H
#include "../core/hl_map.h"
enum { MAX_BOXES = 256 };
// What has no model yet is drawn as a box. color: 0xBBGGRR.
typedef struct { float origin[3], mins[3], maxs[3], yaw; uint32_t color; } DrawBox;
extern DrawBox draw_boxes[MAX_BOXES];
extern int draw_box_count;
extern int draw_vertex_light;       // 1: light at the corners only, for comparison
extern int draw_hidden;             // 1: also what nearer walls cover
void draw_map(const HlMap *map, const float eye[3], const float angles[3], float fov);
#endif
