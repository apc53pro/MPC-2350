// OpenGL 1.1 as far as programs for LWJGL 2 use it: state, matrices, vertex arrays and display lists.
#ifndef GL_H
#define GL_H
#include "gpu.h"

// Calls that a display list can hold. The words after the name are its arguments, floats as their bits.
enum {
    G_ENABLE, G_DISABLE, G_BIND_TEXTURE, G_BLEND_FUNC, G_ALPHA_FUNC, G_COLOR, G_COLOR_MASK, G_DEPTH_MASK, G_DEPTH_FUNC, G_CULL_FACE, G_FRONT_FACE, G_SHADE_MODEL,
    G_MATRIX_MODE, G_LOAD_IDENTITY, G_LOAD_MATRIX, G_MULT_MATRIX, G_PUSH_MATRIX, G_POP_MATRIX, G_TRANSLATE, G_ROTATE, G_SCALE, G_ORTHO, G_FRUSTUM, G_PERSPECTIVE,
    G_VIEWPORT, G_SCISSOR, G_CLEAR, G_CLEAR_COLOR, G_CLEAR_DEPTH, G_TEX_PARAMETER, G_LINE_WIDTH, G_POINT_SIZE, G_COPY_TO_TEXTURE, G_CALL_LIST, G_CALL_BASED, G_LIST_BASE, G_TEX_ENV, G_PUSH_ATTRIB, G_POP_ATTRIB,
    G_UNIT, G_LIGHT_AT, G_NORMAL, G_FOG, G_LAMP, G_OFFSET,
    G_DRAW,             // mode, count, GL_HAS_ bits; then for each vertex x y z and what it has of: s t, the color's four bytes, place in the light (short or float), normal (bytes or float)
};
enum { GL_HAS_COORD = 1, GL_HAS_COLOR = 2, GL_HAS_LIGHT = 4, GL_HAS_NORMAL = 8, GL_HAS_LIGHT_FLOAT = 16, GL_HAS_NORMAL_FLOAT = 32 };
void gl_call(uint32_t what, const uint32_t *args, uint32_t count);

// The rest is done at once, also while a list is being made.
typedef struct { Ref at; uint32_t bytes, stride; uint16_t type; uint8_t size; bool on; } GlArray;
typedef struct { GlArray vertex, coord, color, light, normal; } GlArrays;        // light: the coordinates of the second texture
extern GlArrays gl_arrays;
extern uint32_t gl_client;                  // the texture unit whose array is meant: 0 or 1
void gl_draw_arrays(uint32_t mode, int32_t first, int32_t count);           // held by a list, with the vertices as they are now
void gl_draw_elements(uint32_t mode, uint32_t count, uint32_t type, Ref indices, uint32_t bytes);
void gl_begin(uint32_t mode);
void gl_coord(float s, float t);
void gl_vertex(float x, float y, float z);
void gl_end(void);
uint32_t gl_gen_lists(int32_t count);       // the first of them; 0: an error
void gl_new_list(uint32_t name, uint32_t mode);
void gl_end_list(void);
void gl_delete_lists(uint32_t name, int32_t count);
bool gl_is_list(uint32_t name);
void gl_call_lists(uint32_t count, uint32_t type, Ref names);
uint32_t gl_gen_texture(void);              // 0: there are too many
void gl_delete_texture(uint32_t name);
typedef struct { uint32_t alignment, row, skip_rows, skip_pixels; } GlStore;
extern GlStore gl_unpack, gl_pack;
void gl_pixel_store(uint32_t name, uint32_t value);
void gl_tex_image(uint32_t target, int32_t level, int32_t width, int32_t height, int32_t border, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes);      // pixels 0: none
void gl_tex_sub_image(uint32_t target, int32_t level, int32_t x, int32_t y, int32_t width, int32_t height, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes);
void gl_read_pixels(int32_t x, int32_t y, int32_t width, int32_t height, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes);
uint32_t gl_get_floats(uint32_t name, float to[16]);        // how many
uint32_t gl_get_integers(uint32_t name, int32_t to[16]);
bool gl_is_enabled(uint32_t name);
void gl_get_tex_image(uint32_t target, int32_t level, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes);
bool gl_is_texture(uint32_t name);
uint32_t gl_get_error(void);
const char *gl_problem(void);               // why the last call must throw an exception, or NULL. Asking forgets it
void gl_start(void);                        // a new context

// Shared by gl.c and gl_draw.c
typedef struct {
    float model[32][16], projection[4][16], texture[2][4][16];      // column after column
    uint8_t model_top, projection_top, texture_top[2];
    bool blend, alpha_test, depth_test, cull, textured[2], scissor_test, fog, lighting, lamp_on[2], color_material, normalize, rescale, offset_on, color_write, depth_write, flat, front_clockwise, cull_front, cull_both, changed;
    uint32_t matrix_mode, blend_from, blend_to, alpha_function, depth_function, unit, bounds[2], environment[2], list_base, fog_mode;
    float alpha_limit, color[4], clear_color[4], clear_depth, line_width, point_size;
    float fog_color[4], fog_start, fog_end, fog_density, offset_factor, offset_units;
    float light_at[2], normal[3];           // of vertices that bring none
    uint32_t follows;                       // with color_material: 1: the ambient part of the material is the color, 2: the diffuse one
    float ambient[3], material_ambient[3], material_diffuse[4];
    struct { float ambient[3], diffuse[3], way[3]; } lamp[2];       // way: from the thing to the lamp, turned as the viewer sees it
    int32_t viewport[4], scissor[4];
} Gl;
extern Gl gl;
extern int32_t gl_window[2];                // its size. A window larger than the screen is drawn smaller
extern uint8_t gl_wraps[GPU_TEXTURES];      // bits 0 and 1: s and t do not repeat; bit 2: a second texture is not smoothed
void gl_draw(const GlArrays *, uint32_t mode, uint32_t first, uint32_t count, Ref indices, uint32_t index_bytes);
void gl_fetch(const GlArray *, uint32_t index, float to[4]);
void gl_fetch_normal(const GlArray *, uint32_t i, float to[4]);    // whole numbers count as -1 to 1
void gl_clip_box(int16_t box[4]);           // where drawing may happen
void gl_later(uint32_t number, const char *what);           // says once that this draws nothing, or not quite right
void gl_error(uint32_t number);
#endif
