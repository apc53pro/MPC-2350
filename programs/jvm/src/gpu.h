// The board's GPU: polygons become records, and a pass draws them. Textures move in and out of graphics memory by themselves.
// Places are in pixels from the top left. What a buffer or picture holds starts with its lowest row, as in OpenGL.
#ifndef GPU_H
#define GPU_H
#include "mem.h"

enum { SCREEN_W = 640, SCREEN_H = 480, GPU_TEXTURES = 512, GPU_CORNERS = 12 };
enum { GPU_SPARE = 0x280c00, GPU_SPARE_BYTES = 1024 };        // graphics memory that gpu.c leaves to the board's arrow
typedef struct { float x, y, z, w_inverse, s, t; uint32_t rgb; } GpuCorner;     // z: 0 to 1; s, t: 1 is the texture's side; rgb: red in the low byte, in the top one the share of fog
typedef enum { BLEND_NONE, BLEND_OPACITY, BLEND_ADD, BLEND_DARKEN } GpuBlend;
typedef struct {
    int texture;                            // 0: none
    bool repeat_s, repeat_t;
    bool color_write, depth_test, depth_write;
    uint8_t depth_function;                 // 0 less, 1 less or equal, 2 always
    uint8_t blend, opacity;                 // opacity: 0 to 16
    bool negative;                          // the texture's colors are inverted
    uint32_t fog;                           // 0: none; else 1 << 24 | its color, as in rgb. Only with a texture: texture * rgb + fog * its share
    int16_t clip[4];                        // left, top, right, bottom
} GpuState;

// Flat, convex, 3 to GPU_CORNERS corners, all on the screen or its edge.
void gpu_polygon(const GpuState *, const GpuCorner *, uint32_t count);
void gpu_clear(bool color, bool depth, uint32_t rgb, float z, const int16_t clip[4]);
void gpu_open(void);                        // a new window: nothing is left of what was drawn before, and the screen starts black
void gpu_flush(void);                       // draws what was given so far
void gpu_present(void);                     // and shows it
void gpu_read(uint32_t x, uint32_t y, uint32_t width, uint32_t height, Ref rgb, uint32_t row_bytes);        // red, green, blue; y: the lowest row, from the top

// Textures are numbers from 1 to GPU_TEXTURES - 1.
bool gpu_texture_size(int texture, uint32_t width, uint32_t height);     // empty then; sides are powers of two up to 1024. False: no memory
void gpu_texture_put(int texture, uint32_t x, uint32_t y, uint32_t count, const uint32_t *rgba);           // part of a row
void gpu_texture_changed(int texture, uint32_t x, uint32_t y, uint32_t width, uint32_t height);            // after that
void gpu_texture_from_screen(int texture, uint32_t x, uint32_t y, uint32_t sx, uint32_t sy, uint32_t width, uint32_t height);    // sy: as in gpu_read
void gpu_texture_get(int texture, uint32_t x, uint32_t y, uint32_t count, uint32_t *rgba);
void gpu_texture_delete(int texture);
uint32_t gpu_texture_width(int texture);    // 0: it has no picture
uint32_t gpu_texture_height(int texture);
// Before drawing with it: texels with an alpha up to the limit are holes; -1: none are. Returns the mean alpha of the others.
uint32_t gpu_texture_use(int texture, int limit);
uint32_t gpu_texture_mean(int texture, float s0, float t0, float s1, float t1, bool repeat_s, bool repeat_t);       // the same around a part of it
extern uint32_t gpu_texture_edits;          // counts the changes of all textures
void gpu_lost(void);                        // graphics memory was lost: everything is sent again

typedef struct { uint32_t polygons, dropped, passes, references, uploads, evictions; } GpuStats;
extern GpuStats gpu_stats;
extern uint32_t gpu_losses;                 // how often another program had the screen
#endif
