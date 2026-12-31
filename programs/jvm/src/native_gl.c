// The C part of overlay/org/lwjgl.
#include "native.h"
#include "gl.h"
#include "input.h"
#include "plat.h"
#include "start.h"
#include <stdio.h>

static bool created;
static uint32_t frame;

static NativeResult finish(NativeCall *c) {
    const char *why = gl_problem();
    return why ? vm_throw(c->thread, "java/lang/IllegalArgumentException", why) : NAT_DONE;
}
static NativeResult no_context(NativeCall *c) { return vm_throw(c->thread, "java/lang/RuntimeException", "No OpenGL context found in the current thread."); }
static float f(uint32_t word) { union { uint32_t i; float f; } u = {word}; return u.f; }

// A call whose arguments are the words of G_...
#define PLAIN(name, what, words) static NativeResult name(NativeCall *c) { if (!created) return no_context(c); gl_call(what, c->args, words); return NAT_DONE; }
#define DO(name, body) static NativeResult name(NativeCall *c) { if (!created) return no_context(c); const uint32_t *a = c->args; (void)a; body; return finish(c); }
// Calls that take long. A thousand of them may follow each other before the interpreter looks at the firmware's events.
#define HEAVY(name, body) DO(name, plat_poll(); body)
#define ASK(name, value) static NativeResult name(NativeCall *c) { if (!created) return no_context(c); const uint32_t *a = c->args; (void)a; return return_int(c, value); }
PLAIN(enable, G_ENABLE, 1) PLAIN(disable, G_DISABLE, 1) PLAIN(blend_func, G_BLEND_FUNC, 2) PLAIN(alpha_func, G_ALPHA_FUNC, 2) PLAIN(depth_func, G_DEPTH_FUNC, 1) PLAIN(depth_mask, G_DEPTH_MASK, 1)
PLAIN(color_mask, G_COLOR_MASK, 4) PLAIN(cull_face, G_CULL_FACE, 1) PLAIN(front_face, G_FRONT_FACE, 1) PLAIN(shade_model, G_SHADE_MODEL, 1) PLAIN(line_width, G_LINE_WIDTH, 1) PLAIN(point_size, G_POINT_SIZE, 1)
PLAIN(viewport, G_VIEWPORT, 4) PLAIN(scissor, G_SCISSOR, 4) PLAIN(clear, G_CLEAR, 1) PLAIN(clear_color, G_CLEAR_COLOR, 4) PLAIN(clear_depth, G_CLEAR_DEPTH, 1) PLAIN(color, G_COLOR, 4)
PLAIN(matrix_mode, G_MATRIX_MODE, 1) PLAIN(load_identity, G_LOAD_IDENTITY, 0) PLAIN(push_matrix, G_PUSH_MATRIX, 0) PLAIN(pop_matrix, G_POP_MATRIX, 0) PLAIN(translate, G_TRANSLATE, 3) PLAIN(rotate, G_ROTATE, 4)
PLAIN(scale, G_SCALE, 3) PLAIN(ortho, G_ORTHO, 6) PLAIN(frustum, G_FRUSTUM, 6) PLAIN(perspective, G_PERSPECTIVE, 4) PLAIN(bind_texture, G_BIND_TEXTURE, 2) PLAIN(tex_parameter, G_TEX_PARAMETER, 3)
PLAIN(call_list, G_CALL_LIST, 1) PLAIN(list_base, G_LIST_BASE, 1) PLAIN(tex_env, G_TEX_ENV, 2) PLAIN(push_attrib, G_PUSH_ATTRIB, 1) PLAIN(pop_attrib, G_POP_ATTRIB, 0)
DO(matrix, uint32_t m[16]; mem_read(a[0], m, 64); gl_call(a[1] ? G_LOAD_MATRIX : G_MULT_MATRIX, m, 16))
DO(draw_arrays, gl_draw_arrays(a[0], (int32_t)a[1], (int32_t)a[2]))
DO(elements, gl_draw_elements(a[0], a[1], a[2], a[3], a[4]))
DO(begin, gl_begin(a[0]))
DO(end, gl_end())
DO(vertex, gl_vertex(f(a[0]), f(a[1]), f(a[2])))
DO(coord, gl_coord(f(a[0]), f(a[1])))
PLAIN(unit, G_UNIT, 1) PLAIN(light_at, G_LIGHT_AT, 2) PLAIN(normal, G_NORMAL, 3) PLAIN(fog, G_FOG, 6) PLAIN(lamp, G_LAMP, 6) PLAIN(offset, G_OFFSET, 2)
DO(client_unit, if (a[0] == 0x84c0 || a[0] == 0x84c1) gl_client = a[0] & 1; else gl_error(0x500))
DO(new_list, gl_new_list(a[0], a[1]))
DO(end_list, gl_end_list())
DO(delete_lists, gl_delete_lists(a[0], (int32_t)a[1]))
DO(lists, gl_call_lists(a[0], a[1], a[2]))
DO(delete_texture, gl_delete_texture(a[0]))
DO(pixel_store, gl_pixel_store(a[0], a[1]))
HEAVY(copy_to_texture, gl_call(G_COPY_TO_TEXTURE, a, 8))
HEAVY(image, gl_tex_image(a[0], (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4], a[5], a[6], a[7], a[8]))
HEAVY(part, gl_tex_sub_image(a[0], (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4], (int32_t)a[5], a[6], a[7], a[8], a[9]))
HEAVY(read, gl_read_pixels((int32_t)a[0], (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], a[4], a[5], a[6], a[7]))
ASK(is_enabled, gl_is_enabled(a[0])) ASK(get_error, gl_get_error()) ASK(gen_lists, gl_gen_lists((int32_t)a[0])) ASK(is_list, gl_is_list(a[0])) ASK(gen_texture, gl_gen_texture()) ASK(is_texture, gl_is_texture(a[0]))
HEAVY(texture_picture, gl_get_tex_image(a[0], (int32_t)a[1], a[2], a[3], a[4], a[5]))

static GlArray *array_of(uint32_t which) {
    switch (which) { case 0x8074: return &gl_arrays.vertex; case 0x8076: return &gl_arrays.color; case 0x8078: return gl_client ? &gl_arrays.light : &gl_arrays.coord; case 0x8075: return &gl_arrays.normal; default: return NULL; }
}
static NativeResult array(NativeCall *c) {          // (which, size, type, stride, place, bytes)
    const uint32_t *a = c->args;
    if (!created) return no_context(c);
    GlArray *to = array_of(a[0]);
    bool known = a[2] == 0x1406 || a[2] == 0x1402 || a[2] == 0x1404 || a[2] == 0x140a || ((a[0] == 0x8076 || a[0] == 0x8075) && (a[2] == 0x1400 || a[2] == 0x1401));
    uint32_t least = a[0] == 0x8074 ? 2 : a[0] == 0x8076 ? 3 : 1;
    if (!known) gl_error(0x500);
    else if (a[1] < least || a[1] > 4 || (int32_t)a[3] < 0) gl_error(0x501);
    else { to->size = (uint8_t)a[1]; to->type = (uint16_t)a[2]; to->stride = a[3]; to->at = a[4]; to->bytes = a[5]; }
    return NAT_DONE;
}
static NativeResult client_state(NativeCall *c, bool on) {
    if (!created) return no_context(c);
    GlArray *to = array_of(c->args[0]);
    if (to) to->on = on;
    else if (c->args[0] < 0x8074 || c->args[0] > 0x8079) gl_error(0x500);
    return NAT_DONE;
}
static NativeResult client_on(NativeCall *c) { return client_state(c, true); }
static NativeResult client_off(NativeCall *c) { return client_state(c, false); }
static NativeResult get(NativeCall *c) {            // (name, place, floats)
    union { float f[16]; int32_t i[16]; } v;
    if (!created) return no_context(c);
    uint32_t n = c->args[2] ? gl_get_floats(c->args[0], v.f) : gl_get_integers(c->args[0], v.i);
    if (n) mem_write(c->args[1], &v, n * 4);
    return NAT_DONE;
}
static NativeResult get_float(NativeCall *c) { union { float f[16]; uint32_t i[16]; } v = {{0}}; if (!created) return no_context(c); gl_get_floats(c->args[0], v.f); return return_int(c, v.i[0]); }
static NativeResult get_integer(NativeCall *c) { int32_t v[16] = {0}; if (!created) return no_context(c); gl_get_integers(c->args[0], v); return return_int(c, (uint32_t)v[0]); }

// ---- the window ----

static NativeResult later(NativeCall *c) {          // (number, name)
    char name[40], text[80];
    if (!created) return no_context(c);
    string_utf8(c->args[1], name, sizeof name);
    snprintf(text, sizeof text, "%s does nothing yet", name);
    gl_later(c->args[0], text);
    return NAT_DONE;
}
static NativeResult texture_level(NativeCall *c) {  // (target, level, name)
    int32_t bound[16] = {0};
    if (!created) return no_context(c);
    gl_get_integers(0x8069, bound);
    uint32_t name = c->args[2];
    if (name != 0x1000 && name != 0x1001) { if (name != 0x1003 && name != 0x1005) gl_error(0x500); return return_int(c, name == 0x1003 ? 0x1908 : 0); }
    return return_int(c, c->args[1] ? 0 : name == 0x1000 ? gpu_texture_width(bound[0]) : gpu_texture_height(bound[0]));
}
static NativeResult window(NativeCall *c) { gl_window[0] = c->args[0] ? (int32_t)c->args[0] : 1; gl_window[1] = c->args[1] ? (int32_t)c->args[1] : 1; return NAT_DONE; }
static NativeResult open(NativeCall *c) {           // (width, height)
    if (plat_gpu(GPU_BACK, NULL, 0) < 0) return return_int(c, false);
    window(c);
    input_clear();
    plat_window(true);
    gpu_open();
    gl_start();
    created = true;
    return return_int(c, true);
}
static NativeResult close(NativeCall *c) { (void)c; if (created) plat_window(created = false); return NAT_DONE; }
static NativeResult show(NativeCall *c) {
    (void)c;
    gpu_present();
    vm_picture();
    ++frame;
    plat_poll();                                    // a program that mostly waits for the screen runs too few bytecodes for the interpreter to do it in time
    return NAT_DONE;
}
static NativeResult poll(NativeCall *c) { (void)c; input_poll(frame); return NAT_DONE; }
static NativeResult dirty(NativeCall *c) { return return_int(c, plat_window_dirty()); }
static NativeResult closing(NativeCall *c) { return return_int(c, input_closing()); }

// ---- keys and mouse ----

static NativeResult key_event(NativeCall *c) { InputEvent e; return return_int(c, input_next_key(&e) ? e.code | (uint32_t)e.down << 8 | (uint32_t)e.repeat << 9 | (uint32_t)e.character << 16 : ~0u); }
static NativeResult key_repeats(NativeCall *c) { input_repeats(c->args[0]); return NAT_DONE; }
static NativeResult key_down(NativeCall *c) { return return_int(c, input_down((int)c->args[0])); }
static NativeResult key_name(NativeCall *c) {
    const char *name = c->args[0] < INPUT_KEYS ? input_names[c->args[0]] : NULL;
    if (!name) return return_int(c, 0);
    Ref s = string_new(name);
    return s ? return_int(c, s) : throw_memory(c->thread);
}
static NativeResult key_index(NativeCall *c) {
    char name[32];
    if (!c->args[0]) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
    string_utf8(c->args[0], name, sizeof name);
    int key = input_key(name);
    return return_int(c, key < 0 ? 0 : (uint32_t)key);
}
static int32_t in_window(int32_t v, int side) { int32_t screen = side ? SCREEN_H : SCREEN_W; return gl_window[side] > screen ? (int32_t)((int64_t)v * gl_window[side] / screen) : v; }
static InputEvent mouse_event = {.code = 0xffff};
static NativeResult mouse_next(NativeCall *c) { return return_int(c, input_next_mouse(&mouse_event)); }
static NativeResult mouse_down(NativeCall *c) { return return_int(c, input_button((int)c->args[0])); }
static NativeResult mouse_value(NativeCall *c) {
    const InputEvent *e = &mouse_event;
    if (c->args[0] < 5) { int32_t at = input_mouse((int)c->args[0]); return return_int(c, (uint32_t)(c->args[0] < 4 ? in_window(at, c->args[0] & 1) : at)); }
    int32_t v[7] = {e->x, e->y, (int16_t)e->code, e->down, e->wheel, e->way_x, e->way_y};
    int which = (int)(c->args[0] - 8) % 7;
    return return_int(c, (uint32_t)(which < 2 ? in_window(v[which], which) : which > 4 ? in_window(v[which], which - 5) : v[which]));
}
static NativeResult mouse_place(NativeCall *c) {
    int32_t v[2] = {(int32_t)c->args[0], (int32_t)c->args[1]};
    for (int i = 0; i < 2; ++i) { int32_t screen = i ? SCREEN_H : SCREEN_W; if (gl_window[i] > screen) v[i] = (int32_t)(((int64_t)v[i] * screen + gl_window[i] - 1) / gl_window[i]); }
    input_place(v[0], v[1]);
    return NAT_DONE;
}
static NativeResult mouse_hold(NativeCall *c) { input_hold(c->args[0]); return NAT_DONE; }

#define G "org/lwjgl/opengl/GL11"
#define D "org/lwjgl/opengl/Display"
#define K "org/lwjgl/input/Keyboard"
#define M "org/lwjgl/input/Mouse"
static const NativeEntry table[] = {
    {G, "glEnable", NULL, enable}, {G, "glDisable", NULL, disable}, {G, "glIsEnabled", NULL, is_enabled}, {G, "glBlendFunc", NULL, blend_func}, {G, "glAlphaFunc", NULL, alpha_func}, {G, "glDepthFunc", NULL, depth_func},
    {G, "glDepthMask", NULL, depth_mask}, {G, "glColorMask", NULL, color_mask}, {G, "glCullFace", NULL, cull_face}, {G, "glFrontFace", NULL, front_face}, {G, "glShadeModel", NULL, shade_model}, {G, "glLineWidth", NULL, line_width},
    {G, "glPointSize", NULL, point_size}, {G, "glViewport", NULL, viewport}, {G, "glScissor", NULL, scissor}, {G, "glClear", NULL, clear}, {G, "glClearColor", NULL, clear_color}, {G, "clearDepth", NULL, clear_depth},
    {G, "glGetError", NULL, get_error}, {G, "glColor4f", NULL, color}, {G, "glMatrixMode", NULL, matrix_mode}, {G, "glLoadIdentity", NULL, load_identity}, {G, "glPushMatrix", NULL, push_matrix}, {G, "glPopMatrix", NULL, pop_matrix},
    {G, "glTranslatef", NULL, translate}, {G, "glRotatef", NULL, rotate}, {G, "glScalef", NULL, scale}, {G, "ortho", NULL, ortho}, {G, "frustum", NULL, frustum}, {G, "matrix", NULL, matrix}, {G, "array", "(IIIIII)V", array},
    {G, "glEnableClientState", NULL, client_on}, {G, "glDisableClientState", NULL, client_off}, {G, "glDrawArrays", NULL, draw_arrays}, {G, "elements", NULL, elements}, {G, "glBegin", NULL, begin}, {G, "glEnd", NULL, end},
    {G, "glVertex3f", NULL, vertex}, {G, "glTexCoord2f", NULL, coord}, {G, "glGenLists", NULL, gen_lists}, {G, "glNewList", NULL, new_list}, {G, "glEndList", NULL, end_list}, {G, "glDeleteLists", NULL, delete_lists},
    {G, "glIsList", NULL, is_list}, {G, "glCallList", NULL, call_list}, {G, "glListBase", NULL, list_base}, {G, "lists", NULL, lists}, {G, "glGenTextures", "()I", gen_texture}, {G, "glDeleteTextures", "(I)V", delete_texture},
    {G, "glBindTexture", NULL, bind_texture}, {G, "glTexParameteri", NULL, tex_parameter}, {G, "glPixelStorei", NULL, pixel_store}, {G, "image", "(IIIIIIIII)V", image}, {G, "part", NULL, part}, {G, "glCopyTexSubImage2D", NULL, copy_to_texture},
    {G, "read", NULL, read}, {G, "get", NULL, get}, {G, "environment", NULL, tex_env}, {G, "glPushAttrib", NULL, push_attrib}, {G, "glPopAttrib", NULL, pop_attrib}, {G, "glIsTexture", NULL, is_texture}, {G, "picture", NULL, texture_picture},
    {G, "unit", NULL, unit}, {G, "clientUnit", NULL, client_unit}, {G, "light", NULL, light_at}, {G, "glNormal3f", NULL, normal}, {G, "fog", NULL, fog}, {G, "lamp", NULL, lamp}, {G, "glPolygonOffset", NULL, offset},
    {G, "later", NULL, later}, {G, "glGetTexLevelParameteri", NULL, texture_level}, {G, "glGetFloat", "(I)F", get_float}, {G, "glGetInteger", "(I)I", get_integer}, {"org/lwjgl/util/glu/GLU", "perspective", NULL, perspective},
    {D, "open", NULL, open}, {D, "close", NULL, close}, {D, "window", NULL, window}, {D, "show", NULL, show}, {D, "poll", NULL, poll}, {D, "closing", NULL, closing}, {D, "dirty", NULL, dirty},
    {K, "event", NULL, key_event}, {K, "repeats", NULL, key_repeats}, {K, "isKeyDown", NULL, key_down}, {K, "getKeyName", NULL, key_name}, {K, "getKeyIndex", NULL, key_index},
    {M, "next", NULL, mouse_next}, {M, "isButtonDown", NULL, mouse_down}, {M, "value", NULL, mouse_value}, {M, "place", NULL, mouse_place}, {M, "hold", NULL, mouse_hold},
};
void native_gl_start(void) { native_table(table, sizeof table / sizeof *table); }
