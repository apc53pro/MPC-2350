#include "gl.h"
#include "fdlibm.h"
#include "inflate.h"
#include "plat.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

enum { BAD_ENUM = 0x500, BAD_VALUE, BAD_OPERATION, OVERFLOWS, UNDERFLOWS, NO_MEMORY };
Gl gl;
int32_t gl_window[2] = {SCREEN_W, SCREEN_H};
GlArrays gl_arrays;
uint32_t gl_client;
GlStore gl_unpack, gl_pack;
uint8_t gl_wraps[GPU_TEXTURES];
static uint32_t error;
static char problem[160];
static uint8_t taken[GPU_TEXTURES];                 // names in use

void gl_error(uint32_t number) { if (!error) error = number; }
uint32_t gl_get_error(void) { uint32_t e = error; error = 0; return e; }
static void __attribute__((format(printf, 1, 2))) refuse(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(problem, sizeof problem, format, args);
    va_end(args);
}
const char *gl_problem(void) {
    static char out[sizeof problem];
    if (!problem[0]) return NULL;
    memcpy(out, problem, sizeof out);
    problem[0] = 0;
    return out;
}
void gl_later(uint32_t number, const char *what) {
    static uint32_t said[64];
    for (int i = 0; i < 64; ++i) {
        if (said[i] == number + 1) return;
        if (said[i]) continue;
        said[i] = number + 1;
        char line[200];
        plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "OpenGL: %s (0x%x)\n", what, (unsigned)number));
        return;
    }
}

// ---- matrices ----

static float *top(void) {
    gl.changed = true;
    return gl.matrix_mode == 0x1700 ? gl.model[gl.model_top] : gl.matrix_mode == 0x1701 ? gl.projection[gl.projection_top] : gl.texture[gl.unit][gl.texture_top[gl.unit]];
}
static void identity(float *m) { for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0; }
static void multiply(const float *by) {             // top = top * by
    float *m = top(), r[16];
    for (int c = 0; c < 4; ++c) for (int i = 0; i < 4; ++i) r[4 * c + i] = m[i] * by[4 * c] + m[4 + i] * by[4 * c + 1] + m[8 + i] * by[4 * c + 2] + m[12 + i] * by[4 * c + 3];
    memcpy(m, r, sizeof r);
}
static void frustum(double l, double r, double b, double t, double n, double f) {
    if (n <= 0 || f <= 0 || l == r || b == t || n == f) { gl_error(BAD_VALUE); return; }
    float m[16] = {(float)(2 * n / (r - l)), 0, 0, 0, 0, (float)(2 * n / (t - b)), 0, 0, (float)((r + l) / (r - l)), (float)((t + b) / (t - b)), (float)(-(f + n) / (f - n)), -1, 0, 0, (float)(-2 * f * n / (f - n)), 0};
    multiply(m);
}
static void rotate(float angle, float x, float y, float z) {
    float length = __builtin_sqrtf(x * x + y * y + z * z);
    if (length == 0) return;
    x /= length; y /= length; z /= length;
    double turn = (double)angle * (3.14159265358979323846 / 180);
    float s = (float)fd_sin(turn), c = (float)fd_cos(turn), d = 1 - c;
    float m[16] = {x * x * d + c, y * x * d + z * s, z * x * d - y * s, 0, x * y * d - z * s, y * y * d + c, z * y * d + x * s, 0, x * z * d + y * s, y * z * d - x * s, z * z * d + c, 0, 0, 0, 0, 1};
    multiply(m);
}
static void push(void) {
    bool model = gl.matrix_mode == 0x1700, projection = gl.matrix_mode == 0x1701;
    uint8_t *at = model ? &gl.model_top : projection ? &gl.projection_top : &gl.texture_top[gl.unit];
    if (*at + 1 == (model ? 32 : 4)) { gl_error(OVERFLOWS); return; }
    float *from = top();
    memcpy(from + 16, from, 64);
    ++*at;
}
static void pop(void) {
    uint8_t *at = gl.matrix_mode == 0x1700 ? &gl.model_top : gl.matrix_mode == 0x1701 ? &gl.projection_top : &gl.texture_top[gl.unit];
    if (!*at) { gl_error(UNDERFLOWS); return; }
    --*at;
    gl.changed = true;
}

// ---- state ----

static bool *switch_of(uint32_t name) {
    switch (name) {
        case 0x0be2: return &gl.blend;
        case 0x0bc0: return &gl.alpha_test;
        case 0x0b71: return &gl.depth_test;
        case 0x0b44: return &gl.cull;
        case 0x0de1: return &gl.textured[gl.unit];
        case 0x0c11: return &gl.scissor_test;
        case 0x0b60: return &gl.fog;
        case 0x0b50: return &gl.lighting;
        case 0x4000: case 0x4001: return &gl.lamp_on[name & 1];
        case 0x0b57: return &gl.color_material;
        case 0x0ba1: return &gl.normalize;
        case 0x803a: return &gl.rescale;
        case 0x8037: return &gl.offset_on;
        default: return NULL;
    }
}
static uint8_t others[32];                          // switches that are only kept: their number is a bit
static int other_of(uint32_t name) {
    static const uint16_t known[] = {0x0c60, 0x0c61, 0x0c62, 0x0c63, 0x0b20, 0x0b10, 0x0b90, 0x4002, 0x4003, 0x4004, 0x4005, 0x4006, 0x4007, 0x3000, 0x3001, 0x3002, 0x3003, 0x3004, 0x3005,
                                     0x2a01, 0x2a02, 0x0b41, 0x0b24, 0x0bd0, 0x0bf2, 0x809d, 0x0d80, 0x0de0, 0x806f};        // the first 19 would change the picture
    for (int i = 0; i < (int)(sizeof known / sizeof *known); ++i) if (known[i] == name) return i;
    return -1;
}
static void keep_material(void) {                   // when it stops following the color, it keeps the last one
    if (gl.color_material && gl.follows & 1) memcpy(gl.material_ambient, gl.color, 12);
    if (gl.color_material && gl.follows & 2) memcpy(gl.material_diffuse, gl.color, 16);
}
static void set(uint32_t name, bool on) {
    bool *s = switch_of(name);
    if (s == &gl.color_material) keep_material();
    if (s) { *s = on; return; }
    int n = other_of(name);
    if (n < 0) { gl_error(BAD_ENUM); return; }
    others[n / 8] = (uint8_t)((others[n / 8] & ~(1 << n % 8)) | on << n % 8);
    if (on && n < 19) gl_later(name, "is switched on, but draws nothing yet");
}
bool gl_is_enabled(uint32_t name) {
    bool *s = switch_of(name);
    if (s) return *s;
    if (name == 0x8074) return gl_arrays.vertex.on;
    if (name == 0x8076) return gl_arrays.color.on;
    if (name == 0x8078) return gl_client ? gl_arrays.light.on : gl_arrays.coord.on;
    if (name == 0x8075) return gl_arrays.normal.on;
    int n = other_of(name);
    if (n < 0) { gl_error(BAD_ENUM); return false; }
    return others[n / 8] >> n % 8 & 1;
}
static float unit(float v) { return v >= 1 ? 1 : v > 0 ? v : 0; }
static uint32_t rgb_of(const float *c) { return (uint32_t)(unit(c[0]) * 255 + 0.5f) | (uint32_t)(unit(c[1]) * 255 + 0.5f) << 8 | (uint32_t)(unit(c[2]) * 255 + 0.5f) << 16; }

void gl_clip_box(int16_t box[4]) {
    int32_t b[4] = {0, 0, SCREEN_W, SCREEN_H};
    if (gl.scissor_test) {
        int64_t v[4] = {gl.scissor[0], gl.scissor[1], (int64_t)gl.scissor[0] + gl.scissor[2], (int64_t)gl.scissor[1] + gl.scissor[3]};
        for (int i = 0; i < 4; ++i) {
            int64_t screen = i & 1 ? SCREEN_H : SCREEN_W;
            if (gl_window[i & 1] > screen) v[i] = v[i] * screen / gl_window[i & 1];
            v[i] = v[i] < 0 ? 0 : v[i] > screen ? screen : v[i];
        }
        b[0] = (int32_t)v[0]; b[1] = SCREEN_H - (int32_t)v[3]; b[2] = (int32_t)v[2]; b[3] = SCREEN_H - (int32_t)v[1];
    }
    for (int i = 0; i < 4; ++i) box[i] = (int16_t)(b[i] < 0 ? 0 : b[i] > (i & 1 ? SCREEN_H : SCREEN_W) ? (i & 1 ? SCREEN_H : SCREEN_W) : b[i]);
}
static void copy_to_texture(int32_t x, int32_t y, int32_t sx, int32_t sy, int32_t width, int32_t height) {
    int n = (int)gl.bounds[gl.unit];
    int32_t w = (int32_t)gpu_texture_width(n), h = (int32_t)gpu_texture_height(n);
    if (!w) { gl_error(BAD_OPERATION); return; }
    if (x < 0 || y < 0 || width < 0 || height < 0 || x > w - width || y > h - height) { gl_error(BAD_VALUE); return; }
    if (sx < 0) { width += sx; x -= sx; sx = 0; }       // what lies outside the screen has no color
    if (sy < 0) { height += sy; y -= sy; sy = 0; }
    if (width > SCREEN_W - sx) width = SCREEN_W - sx;
    if (height > SCREEN_H - sy) height = SCREEN_H - sy;
    if (width > 0 && height > 0) gpu_texture_from_screen(n, (uint32_t)x, (uint32_t)y, (uint32_t)sx, (uint32_t)(SCREEN_H - 1 - sy), (uint32_t)width, (uint32_t)height);
}

// ---- display lists: a block with its number of words, then for each call its name | words << 8, and the words ----

enum { NAMES = 1 << 20, NEW = 1, DEEPEST = 64 };
static Ref names;                                   // a word for each: 0 free, NEW without calls, or its block
static uint32_t name_next, recording, record_at, record_room, record_used, depth;       // recording: the name, or 0
static bool also_run, color_known;                  // in a list that is only recorded: whether it has set the color so far
static float recorded_color[4];
static bool light_known, normal_known;              // the same for these
static float recorded_light[2], recorded_normal[3];

static bool names_ready(void) {
    if (names) return true;
    if (!(names = native_pages(NAMES * 4))) { gl_error(NO_MEMORY); return false; }
    mem_drop(names, NAMES * 4 / PAGE);              // zeros
    name_next = 1;
    return true;
}
static uint32_t entry(uint32_t name) { return names && name && name < NAMES ? mem_r32(names + name * 4) : 0; }
static void append(const uint32_t *words, uint32_t count) {
    if (!record_at) return;
    if (record_used + count > record_room) {
        uint32_t room = record_room * 2;
        while (room < record_used + count) room *= 2;
        Ref larger = native_alloc(room * 4 - 8);
        if (larger) mem_copy(larger, record_at, record_used * 4);
        else gl_error(NO_MEMORY);
        native_free(record_at);
        if (!(record_at = larger)) return;
        record_room = room - 2;
    }
    mem_write(record_at + record_used * 4, words, count * 4);
    record_used += count;
}
uint32_t gl_gen_lists(int32_t count) {
    if (count < 0) { gl_error(BAD_VALUE); return 0; }
    if (!count || !names_ready()) return 0;
    uint32_t first = name_next, n = (uint32_t)count;
    if (n >= NAMES) { gl_error(NO_MEMORY); return 0; }
    for (int turn = 0; turn < 2; ++turn, first = 1) {       // from where the last ones ended, then from the start
        for (uint32_t i = first; i < NAMES; ++i) {
            if (mem_r32(names + i * 4)) first = i + 1;
            else if (i - first + 1 == n) {
                for (uint32_t k = first; k <= i; ++k) mem_w32(names + k * 4, NEW);
                name_next = i + 1;
                return first;
            }
        }
    }
    gl_error(NO_MEMORY);
    return 0;
}
void gl_new_list(uint32_t name, uint32_t mode) {
    if (recording) { gl_error(BAD_OPERATION); return; }
    if (!name || name >= NAMES) { gl_error(BAD_VALUE); return; }
    if (mode != 0x1300 && mode != 0x1301) { gl_error(BAD_ENUM); return; }
    if (!names_ready()) return;
    if (!(record_at = native_alloc(248))) { gl_error(NO_MEMORY); return; }
    record_room = 62;
    record_used = 1;
    recording = name;
    also_run = mode == 0x1301;
    color_known = light_known = normal_known = false;
}
void gl_end_list(void) {
    if (!recording) { gl_error(BAD_OPERATION); return; }
    uint32_t old = entry(recording);
    if (old > NEW) native_free(old);
    if (record_at) {
        mem_w32(record_at, record_used);
        Ref fits = record_used <= record_room / 2 ? native_alloc(record_used * 4) : 0;
        if (fits) { mem_copy(fits, record_at, record_used * 4); native_free(record_at); record_at = fits; }
    }
    mem_w32(names + recording * 4, record_at ? record_at : NEW);
    recording = record_at = 0;
}
void gl_delete_lists(uint32_t name, int32_t count) {
    if (count < 0) { gl_error(BAD_VALUE); return; }
    for (uint32_t i = name; count-- && i < NAMES; ++i) {
        uint32_t e = entry(i);
        if (e > NEW) native_free(e);
        if (e) mem_w32(names + i * 4, 0);
    }
}
bool gl_is_list(uint32_t name) { return entry(name) != 0; }

static void run(uint32_t what, const uint32_t *a);
// The lists being run, the inner ones above. Not by recursion: the board's C stack is small.
static struct { Ref at, end; } running[DEEPEST];
static void enter(uint32_t name) {
    Ref at = entry(name);
    if (at <= NEW || depth == DEEPEST) return;
    running[depth].at = at + 4;
    running[depth++].end = at + mem_r32(at) * 4;
}
static void play(void) {
    while (depth) {
        Ref p = running[depth - 1].at;
        if (p >= running[depth - 1].end) { --depth; continue; }
        uint32_t head = mem_r32(p), words[16], count = head >> 8;
        p += 4;
        running[depth - 1].at = p + count * 4;
        if ((head & 255) == G_DRAW) {
            mem_read(p, words, 12);
            uint32_t has = words[2], color = 12 + (has & GL_HAS_COORD ? 8 : 0), light = color + (has & GL_HAS_COLOR ? 4 : 0);
            uint32_t normal = light + (has & GL_HAS_LIGHT_FLOAT ? 8 : has & GL_HAS_LIGHT ? 4 : 0), stride = normal + (has & GL_HAS_NORMAL_FLOAT ? 12 : has & GL_HAS_NORMAL ? 4 : 0), bytes = words[1] * stride;
            Ref v = p + 12;
            GlArrays arrays = {{v, bytes, stride, 0x1406, 3, true}, {v + 12, bytes, stride, 0x1406, 2, has & GL_HAS_COORD}, {v + color, bytes, stride, 0x1401, 4, has & GL_HAS_COLOR},
                               {v + light, bytes, stride, has & GL_HAS_LIGHT ? 0x1402 : 0x1406, 2, has & (GL_HAS_LIGHT | GL_HAS_LIGHT_FLOAT)}, {v + normal, bytes, stride, has & GL_HAS_NORMAL ? 0x1400 : 0x1406, 3, has & (GL_HAS_NORMAL | GL_HAS_NORMAL_FLOAT)}};
            gl_draw(&arrays, words[0], 0, words[1], 0, 0);
        } else {
            mem_read(p, words, count * 4);
            run(head & 255, words);
        }
    }
}
void gl_call(uint32_t what, const uint32_t *args, uint32_t count) {
    if (recording) {
        uint32_t head = what | count << 8;
        append(&head, 1);
        append(args, count);
        if (what == G_COLOR) { memcpy(recorded_color, args, 16); color_known = true; }
        if (what == G_LIGHT_AT) { memcpy(recorded_light, args, 8); light_known = true; }
        if (what == G_NORMAL) { memcpy(recorded_normal, args, 12); normal_known = true; }
        if (what == G_CALL_LIST || what == G_CALL_BASED) color_known = light_known = normal_known = false;
        if (!also_run) return;
    }
    run(what, args);
    play();
}
void gl_call_lists(uint32_t count, uint32_t type, Ref at) {
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t name = type == 0x1401 ? mem_r8(at + i) : type == 0x1403 ? mem_r16(at + 2 * i) : 0;
        if (!name && type != 0x1401 && type != 0x1403) mem_read(at + 4 * i, &name, 4);
        gl_call(G_CALL_BASED, &name, 1);
    }
}

static float f(uint32_t word) { union { uint32_t i; float f; } u = {word}; return u.f; }

// glPushAttrib keeps all but the matrices; glPopAttrib takes back what was asked for.
enum { KEPT = 16, AFTER_MATRICES = offsetof(Gl, blend) };
static struct { uint32_t groups; uint8_t others[sizeof others]; char state[sizeof(Gl) - AFTER_MATRICES]; } kept[KEPT];
static uint32_t kept_count;
static void pop_attributes(void) {
    const char *state = kept[--kept_count].state;
    uint32_t groups = kept[kept_count].groups, bounds[2];
#define BACK(what) memcpy(&gl.what, state + offsetof(Gl, what) - AFTER_MATRICES, sizeof gl.what)
    if (groups & 0x1) { BACK(color); BACK(light_at); BACK(normal); }
    if (groups & 0x2) BACK(point_size);
    if (groups & 0x4) BACK(line_width);
    if (groups & 0x8) { BACK(cull); BACK(cull_front); BACK(cull_both); BACK(front_clockwise); BACK(offset_on); BACK(offset_factor); BACK(offset_units); }
    if (groups & 0x40) { BACK(flat); BACK(lighting); BACK(lamp_on); BACK(color_material); BACK(follows); BACK(ambient); BACK(material_ambient); BACK(material_diffuse); BACK(lamp); }
    if (groups & 0x80) { BACK(fog); BACK(fog_mode); BACK(fog_color); BACK(fog_start); BACK(fog_end); BACK(fog_density); }
    if (groups & 0x100) { BACK(depth_test); BACK(depth_write); BACK(depth_function); BACK(clear_depth); }
    if (groups & 0x800) BACK(viewport);
    if (groups & 0x1000) { BACK(matrix_mode); BACK(normalize); BACK(rescale); }
    if (groups & 0x2000) { BACK(blend); BACK(alpha_test); BACK(depth_test); BACK(cull); BACK(textured); BACK(scissor_test); BACK(fog); BACK(lighting); BACK(lamp_on); BACK(color_material); BACK(normalize); BACK(rescale); BACK(offset_on);
                           memcpy(others, kept[kept_count].others, sizeof others); }
    if (groups & 0x4000) { BACK(blend); BACK(blend_from); BACK(blend_to); BACK(alpha_test); BACK(alpha_function); BACK(alpha_limit); BACK(color_write); BACK(clear_color); }
    if (groups & 0x20000) BACK(list_base);
    if (groups & 0x40000) { BACK(textured); BACK(environment); BACK(unit); memcpy(bounds, state + offsetof(Gl, bounds) - AFTER_MATRICES, 8); for (int i = 0; i < 2; ++i) if (!bounds[i] || taken[bounds[i]]) gl.bounds[i] = bounds[i]; }
    if (groups & 0x80000) { BACK(scissor_test); BACK(scissor); }
#undef BACK
}
static bool one_of(uint32_t v, uint32_t from, uint32_t to) { if (v >= from && v <= to) return true; gl_error(BAD_ENUM); return false; }

static void lamp(uint32_t which, uint32_t name, const uint32_t *a) {     // which: a lamp, 0x0b53 for all of them, 0x1602 for the material, 0x0b57 for what of it follows the color
    float v[4];
    memcpy(v, a, 16);
    if (which == 0x0b53) { if (name == 0x0b53) memcpy(gl.ambient, v, 12); else if (name != 0x0b52 || v[0] != 0) gl_later(name, "this light for all is not known"); return; }
    if (which == 0x0b57) {                          // glColorMaterial
        if (name != 0x1602 && name != 0x1600 && !one_of(name, 0x1200, 0x1202)) return;
        keep_material();
        gl.follows = name == 0x1602 ? 3 : name == 0x1200 ? 1 : name == 0x1201 ? 2 : 0;
        return;
    }
    if (which == 0x1602) {
        if (name == 0x1200 || name == 0x1602) memcpy(gl.material_ambient, v, 12);
        if (name == 0x1201 || name == 0x1602) memcpy(gl.material_diffuse, v, 16);
        if ((name == 0x1202 || name == 0x1600) && (v[0] > 0 || v[1] > 0 || v[2] > 0)) gl_later(name, "materials neither shine nor glow yet");
        return;
    }
    if (!one_of(which, 0x4000, 0x4007) || which > 0x4001) return;       // glEnable says that there are two
    const float *m = gl.model[gl.model_top];
    float *way = gl.lamp[which & 1].way, length = 0;
    switch (name) {
        case 0x1200: memcpy(gl.lamp[which & 1].ambient, v, 12); break;
        case 0x1201: memcpy(gl.lamp[which & 1].diffuse, v, 12); break;
        case 0x1202: if (v[0] > 0 || v[1] > 0 || v[2] > 0) gl_later(name, "lamps make nothing shine yet"); break;
        case 0x1203:
            if (v[3] != 0) gl_later(name, "a lamp nearby shines as if it was far away");
            for (int i = 0; i < 3; ++i) { way[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i] * v[3]; length += way[i] * way[i]; }
            length = length > 0 ? 1 / __builtin_sqrtf(length) : 0;
            for (int i = 0; i < 3; ++i) way[i] *= length;
            break;
        case 0x1206: if (v[0] != 180) gl_later(name, "a lamp shines to all sides"); break;
        default: if (!one_of(name, 0x1204, 0x1209)) return;
    }
}
static void run(uint32_t what, const uint32_t *a) {
    float m[16];
    switch (what) {
        case G_ENABLE: set(a[0], true); break;
        case G_DISABLE: set(a[0], false); break;
        case G_BIND_TEXTURE:
            if (a[0] != 0x0de1) { gl_error(BAD_ENUM); break; }
            if (a[1] >= GPU_TEXTURES) { gl_error(BAD_VALUE); break; }
            gl.bounds[gl.unit] = a[1];
            taken[a[1]] = 1;
            break;
        case G_BLEND_FUNC: gl.blend_from = a[0]; gl.blend_to = a[1]; break;
        case G_ALPHA_FUNC: if (one_of(a[0], 0x200, 0x207)) { gl.alpha_function = a[0]; gl.alpha_limit = unit(f(a[1])); } break;
        case G_COLOR: for (int i = 0; i < 4; ++i) gl.color[i] = f(a[i]); break;
        case G_COLOR_MASK:
            gl.color_write = a[0] || a[1] || a[2];
            if (gl.color_write && !(a[0] && a[1] && a[2])) gl_later(0x0c23, "glColorMask with some colors only: all are drawn");
            break;
        case G_DEPTH_MASK: gl.depth_write = a[0] != 0; break;
        case G_DEPTH_FUNC: if (one_of(a[0], 0x200, 0x207)) gl.depth_function = a[0]; break;
        case G_CULL_FACE: if (a[0] != 0x0404 && a[0] != 0x0405 && a[0] != 0x0408) gl_error(BAD_ENUM); else { gl.cull_front = a[0] == 0x0404; gl.cull_both = a[0] == 0x0408; } break;
        case G_FRONT_FACE: if (one_of(a[0], 0x0900, 0x0901)) gl.front_clockwise = a[0] == 0x0900; break;
        case G_SHADE_MODEL: if (one_of(a[0], 0x1d00, 0x1d01)) gl.flat = a[0] == 0x1d00; break;
        case G_MATRIX_MODE: if (one_of(a[0], 0x1700, 0x1702)) gl.matrix_mode = a[0]; break;
        case G_LOAD_IDENTITY: identity(top()); break;
        case G_LOAD_MATRIX: memcpy(top(), a, 64); break;
        case G_MULT_MATRIX: memcpy(m, a, 64); multiply(m); break;
        case G_PUSH_MATRIX: push(); break;
        case G_POP_MATRIX: pop(); break;
        case G_TRANSLATE: { float *t = top(), x = f(a[0]), y = f(a[1]), z = f(a[2]); for (int i = 0; i < 4; ++i) t[12 + i] += t[i] * x + t[4 + i] * y + t[8 + i] * z; break; }
        case G_SCALE: { float *t = top(); for (int c = 0; c < 3; ++c) for (int i = 0; i < 4; ++i) t[4 * c + i] *= f(a[c]); break; }
        case G_ROTATE: rotate(f(a[0]), f(a[1]), f(a[2]), f(a[3])); break;
        case G_ORTHO: {
            float l = f(a[0]), r = f(a[1]), b = f(a[2]), t = f(a[3]), n = f(a[4]), z = f(a[5]);
            if (l == r || b == t || n == z) { gl_error(BAD_VALUE); break; }
            float o[16] = {2 / (r - l), 0, 0, 0, 0, 2 / (t - b), 0, 0, 0, 0, -2 / (z - n), 0, -(r + l) / (r - l), -(t + b) / (t - b), -(z + n) / (z - n), 1};
            multiply(o);
            break;
        }
        case G_FRUSTUM: frustum(f(a[0]), f(a[1]), f(a[2]), f(a[3]), f(a[4]), f(a[5])); break;
        case G_PERSPECTIVE: {                       // the angle from top to bottom, width : height, near, far
            double half = (double)f(a[0]) * (3.14159265358979323846 / 360), sine = fd_sin(half), n = f(a[2]), z = f(a[3]), across = f(a[1]);
            if (n == z || sine == 0 || across == 0) break;          // as GLU does
            double up = fd_cos(half) / sine;
            float p[16] = {(float)(up / across), 0, 0, 0, 0, (float)up, 0, 0, 0, 0, (float)(-(z + n) / (z - n)), -1, 0, 0, (float)(-2 * n * z / (z - n)), 0};
            multiply(p);
            break;
        }
        case G_VIEWPORT: case G_SCISSOR: if ((int32_t)a[2] < 0 || (int32_t)a[3] < 0) gl_error(BAD_VALUE); else memcpy(what == G_VIEWPORT ? gl.viewport : gl.scissor, a, 16); break;
        case G_CLEAR: {
            int16_t box[4];
            gl_clip_box(box);
            if (a[0] & ~0x4700u) gl_error(BAD_VALUE);
            else gpu_clear(a[0] & 0x4000 && gl.color_write, a[0] & 0x100 && gl.depth_write, rgb_of(gl.clear_color), gl.clear_depth, box);
            break;
        }
        case G_CLEAR_COLOR: for (int i = 0; i < 4; ++i) gl.clear_color[i] = unit(f(a[i])); break;
        case G_CLEAR_DEPTH: gl.clear_depth = unit(f(a[0])); break;
        case G_TEX_PARAMETER:
            if (a[0] != 0x0de1) gl_error(BAD_ENUM);
            else if (a[1] == 0x2802 || a[1] == 0x2803) { uint8_t bit = a[1] == 0x2802 ? 1 : 2; gl_wraps[gl.bounds[gl.unit]] = (uint8_t)((gl_wraps[gl.bounds[gl.unit]] & ~bit) | (a[2] == 0x2901 ? 0 : bit)); }
            else if (a[1] == 0x2800) gl_wraps[gl.bounds[gl.unit]] = (uint8_t)((gl_wraps[gl.bounds[gl.unit]] & ~4) | (a[2] == 0x2600 ? 4 : 0));
            break;                                  // the GPU itself takes the nearest texel
        case G_LINE_WIDTH: if (f(a[0]) > 0) gl.line_width = f(a[0]); else gl_error(BAD_VALUE); break;
        case G_POINT_SIZE: if (f(a[0]) > 0) gl.point_size = f(a[0]); else gl_error(BAD_VALUE); break;
        case G_COPY_TO_TEXTURE: if (a[0] != 0x0de1) gl_error(BAD_ENUM); else if (!a[1]) copy_to_texture((int32_t)a[2], (int32_t)a[3], (int32_t)a[4], (int32_t)a[5], (int32_t)a[6], (int32_t)a[7]); break;
        case G_CALL_LIST: enter(a[0]); break;
        case G_CALL_BASED: enter(gl.list_base + a[0]); break;
        case G_LIST_BASE: gl.list_base = a[0]; break;
        case G_TEX_ENV:                             // (its name, the value)
            if (a[0] != 0x2200) break;
            if (a[1] != 0x2100 && a[1] != 0x1e01) gl_later(a[1], "this way to put a texture on is not known: it is multiplied");
            else if (gl.unit && a[1] != 0x2100) gl_later(0x2200, "the second texture is always multiplied");
            gl.environment[gl.unit] = a[1];
            break;
        case G_UNIT: if (one_of(a[0], 0x84c0, 0x84c1)) gl.unit = a[0] & 1; break;
        case G_LIGHT_AT: memcpy(gl.light_at, a, 8); break;
        case G_NORMAL: memcpy(gl.normal, a, 12); break;
        case G_OFFSET: gl.offset_factor = f(a[0]); gl.offset_units = f(a[1]); break;
        case G_FOG:                                 // (name, four numbers, the first one as an integer)
            switch (a[0]) {
                case 0x0b62: if (f(a[1]) < 0) gl_error(BAD_VALUE); else gl.fog_density = f(a[1]); break;
                case 0x0b63: gl.fog_start = f(a[1]); break;
                case 0x0b64: gl.fog_end = f(a[1]); break;
                case 0x0b65: if (a[5] == 0x2601 || one_of(a[5], 0x800, 0x801)) gl.fog_mode = a[5]; break;
                case 0x0b66: for (int i = 0; i < 4; ++i) gl.fog_color[i] = unit(f(a[1 + i])); break;
                case 0x0b61: break;                 // for colors that are numbers
                default: gl_error(BAD_ENUM);
            }
            break;
        case G_LAMP: lamp(a[0], a[1], a + 2); break;
        case G_PUSH_ATTRIB:
            if (kept_count == KEPT) { gl_error(OVERFLOWS); break; }
            kept[kept_count].groups = a[0];
            memcpy(kept[kept_count].others, others, sizeof others);
            memcpy(kept[kept_count++].state, (char *)&gl + AFTER_MATRICES, sizeof gl - AFTER_MATRICES);
            break;
        case G_POP_ATTRIB: if (kept_count) pop_attributes(); else gl_error(UNDERFLOWS); break;
        default: vm_fatal("a display list is damaged");
    }
}

// ---- vertices ----

static uint32_t type_bytes(uint32_t type) { return type == 0x1400 || type == 0x1401 ? 1 : type == 0x1402 || type == 0x1403 ? 2 : type == 0x140a ? 8 : 4; }
static bool fits(const GlArray *a, uint32_t last, const char *what) {
    uint32_t size = a->size * type_bytes(a->type), stride = a->stride ? a->stride : size, room = a->bytes < size ? 0 : (a->bytes - size) / stride + 1;
    if (last < room) return true;
    refuse("the %s array has room for %u vertices, and number %u is needed", what, (unsigned)room, (unsigned)last);
    return false;
}
static void hold(const GlArrays *a, uint32_t mode, uint32_t first, uint32_t count, Ref indices, uint32_t index_bytes) {        // in the list
    bool short_light = a->light.type == 0x1402, short_normal = a->normal.type == 0x1400;
    uint32_t has = (a->coord.on ? GL_HAS_COORD : 0) | (a->color.on ? GL_HAS_COLOR : 0) | (!a->light.on ? 0 : short_light ? GL_HAS_LIGHT : GL_HAS_LIGHT_FLOAT) | (!a->normal.on ? 0 : short_normal ? GL_HAS_NORMAL : GL_HAS_NORMAL_FLOAT);
    uint32_t words = 3 + (a->coord.on ? 2 : 0) + a->color.on + (!a->light.on ? 0 : short_light ? 1 : 2) + (!a->normal.on ? 0 : short_normal ? 1 : 3);
    uint32_t head[4] = {G_DRAW | (3 + words * count) << 8, mode, count, has};
    append(head, 4);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t v[11], n = 3, at = first + i;
        if (indices) at = index_bytes == 1 ? mem_r8(indices + i) : index_bytes == 2 ? mem_r16(indices + 2 * i) : mem_r32(indices + 4 * i);
        float p[4];
        gl_fetch(&a->vertex, at, p);
        memcpy(v, p, 12);
        if (a->coord.on) { gl_fetch(&a->coord, at, p); memcpy(v + n, p, 8); n += 2; }
        if (a->color.on) { gl_fetch(&a->color, at, p); v[n++] = rgb_of(p) | (uint32_t)(unit(p[3]) * 255 + 0.5f) << 24; }
        if (a->light.on) {
            gl_fetch(&a->light, at, p);
            if (short_light) v[n++] = (uint16_t)(int)p[0] | (uint32_t)(int)p[1] << 16; else { memcpy(v + n, p, 8); n += 2; }
        }
        if (a->normal.on && short_normal) { v[n] = 0; mem_read(a->normal.at + at * (a->normal.stride ? a->normal.stride : 3), &v[n++], 3); }
        else if (a->normal.on) { gl_fetch_normal(&a->normal, at, p); memcpy(v + n, p, 12); n += 3; }
        append(v, n);
    }
}
static void draw(const GlArrays *a, uint32_t mode, uint32_t first, uint32_t count, Ref indices, uint32_t index_bytes) {
    if (recording) { hold(a, mode, first, count, indices, index_bytes); if (!also_run) return; }
    gl_draw(a, mode, first, count, indices, index_bytes);
}
static bool all_fit(uint32_t last) {
    const GlArrays *a = &gl_arrays;
    return fits(&a->vertex, last, "vertex") && (!a->coord.on || fits(&a->coord, last, "texture coordinate")) && (!a->color.on || fits(&a->color, last, "color")) &&
           (!a->light.on || fits(&a->light, last, "second texture coordinate")) && (!a->normal.on || fits(&a->normal, last, "normal"));
}
void gl_draw_arrays(uint32_t mode, int32_t first, int32_t count) {
    if (!one_of(mode, 0, 9)) return;
    if (first < 0 || count < 0) { gl_error(BAD_VALUE); return; }
    if (!count || !gl_arrays.vertex.on) return;
    uint32_t last = (uint32_t)first + (uint32_t)count - 1;
    if (!all_fit(last)) return;
    draw(&gl_arrays, mode, (uint32_t)first, (uint32_t)count, 0, 0);
}
void gl_draw_elements(uint32_t mode, uint32_t count, uint32_t type, Ref indices, uint32_t bytes) {
    if (!one_of(mode, 0, 9) || !gl_arrays.vertex.on) return;
    uint32_t size = type_bytes(type), last = 0;
    if ((type != 0x1401 && type != 0x1403 && type != 0x1405) || count > bytes / size) { gl_error(BAD_ENUM); return; }
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t v = size == 1 ? mem_r8(indices + i) : size == 2 ? mem_r16(indices + 2 * i) : mem_r32(indices + 4 * i);
        if (v > last) last = v;
    }
    if (!count || !all_fit(last)) return;
    draw(&gl_arrays, mode, 0, count, indices, size);
}

// glBegin to glEnd: the vertices are gathered as a list holds them.
static struct { bool on; uint32_t mode, count, room; Ref at; float s, t; } now;
void gl_begin(uint32_t mode) {
    if (now.on) { gl_error(BAD_OPERATION); return; }
    if (!one_of(mode, 0, 9)) return;
    now.on = true; now.mode = mode; now.count = 0;
}
void gl_coord(float s, float t) { now.s = s; now.t = t; }
enum { EACH = 44 };                                 // bytes of a gathered vertex: place, s t, color, place in the light, normal
void gl_vertex(float x, float y, float z) {
    if (!now.on) return;
    if (now.count == now.room) {
        uint32_t room = now.room ? now.room * 2 : 170;
        Ref larger = native_alloc(room * EACH);
        if (!larger) { gl_error(NO_MEMORY); return; }
        if (now.at) { mem_copy(larger, now.at, now.count * EACH); native_free(now.at); }
        now.at = larger; now.room = room;
    }
    float v[5] = {x, y, z, now.s, now.t};
    const float *color = recording && !also_run && color_known ? recorded_color : gl.color;
    const float *light = recording && !also_run && light_known ? recorded_light : gl.light_at, *normal = recording && !also_run && normal_known ? recorded_normal : gl.normal;
    uint32_t at = now.at + EACH * now.count++, c = rgb_of(color) | (uint32_t)(unit(color[3]) * 255 + 0.5f) << 24;
    mem_write(at, v, 20);
    mem_w32(at + 20, c);
    mem_write(at + 24, light, 8);
    mem_write(at + 32, normal, 12);
}
void gl_end(void) {
    if (!now.on) { gl_error(BAD_OPERATION); return; }
    now.on = false;
    uint32_t bytes = now.count * EACH;
    bool all = !recording || also_run;
    GlArrays a = {{now.at, bytes, EACH, 0x1406, 3, true}, {now.at + 12, bytes, EACH, 0x1406, 2, true}, {now.at + 20, bytes, EACH, 0x1401, 4, all || color_known}, {now.at + 24, bytes, EACH, 0x1406, 2, all || light_known},
                  {now.at + 32, bytes, EACH, 0x1406, 3, all || normal_known}};
    if (now.count) draw(&a, now.mode, 0, now.count, 0, 0);
}

// ---- pictures ----

uint32_t gl_gen_texture(void) {
    for (uint32_t i = 1; i < GPU_TEXTURES; ++i) if (!taken[i]) { taken[i] = 1; return i; }
    gl_error(NO_MEMORY);
    return 0;
}
void gl_delete_texture(uint32_t name) {
    if (!name || name >= GPU_TEXTURES || !taken[name]) return;
    gpu_texture_delete((int)name);
    taken[name] = gl_wraps[name] = 0;
    for (int i = 0; i < 2; ++i) if (gl.bounds[i] == name) gl.bounds[i] = 0;
}
void gl_pixel_store(uint32_t name, uint32_t v) {
    GlStore *s = name >= 0x0d00 ? &gl_pack : &gl_unpack;
    switch (name) {
        case 0x0cf5: case 0x0d05: if (v == 1 || v == 2 || v == 4 || v == 8) s->alignment = v; else gl_error(BAD_VALUE); break;
        case 0x0cf2: case 0x0d02: s->row = v; break;
        case 0x0cf3: case 0x0d03: s->skip_rows = v; break;
        case 0x0cf4: case 0x0d04: s->skip_pixels = v; break;
        case 0x0cf0: case 0x0cf1: case 0x0d00: case 0x0d01: if (v) gl_later(name, "glPixelStorei: other byte orders are not known"); break;
        default: gl_error(BAD_ENUM);
    }
}
// Bytes a pixel, 0 with an error.
static uint32_t pixel_bytes(uint32_t format, uint32_t type) {
    if (type != 0x1401 && !(type == 0x8367 && format == 0x80e1)) { gl_later(type, "pixels of this type are not known"); gl_error(BAD_ENUM); return 0; }
    switch (format) {
        case 0x1908: case 0x80e1: return 4;         // RGBA, BGRA
        case 0x1907: case 0x80e0: return 3;         // RGB, BGR
        case 0x190a: return 2;                      // gray and alpha
        case 0x1909: case 0x1906: return 1;         // gray, alpha
        default: gl_error(BAD_ENUM); return 0;
    }
}
static bool layout(const GlStore *s, uint32_t width, uint32_t height, uint32_t size, uint32_t bytes, uint32_t *row, uint32_t *start) {
    uint64_t line = ((uint64_t)(s->row ? s->row : width) * size + s->alignment - 1) / s->alignment * s->alignment;
    uint64_t from = s->skip_rows * line + s->skip_pixels * size, need = width && height ? from + (height - 1) * line + (uint64_t)width * size : 0;
    if (need > bytes) { refuse("Number of remaining buffer elements is %u, must be at least %u", (unsigned)bytes, (unsigned)need); return false; }     // LWJGL's words
    *row = (uint32_t)line; *start = (uint32_t)from;
    return true;
}
static void fill(int n, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint32_t format, uint32_t size, Ref from, uint32_t row) {
    for (uint32_t j = 0; j < height; ++j) for (uint32_t i = 0; i < width; i += 64) {
        uint8_t in[256];
        uint32_t out[64], count = width - i < 64 ? width - i : 64;
        mem_read(from + j * row + i * size, in, count * size);
        for (uint32_t k = 0; k < count; ++k) {
            const uint8_t *p = in + k * size;
            switch (format) {
                case 0x1908: out[k] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; break;
                case 0x80e1: out[k] = p[2] | (uint32_t)p[1] << 8 | (uint32_t)p[0] << 16 | (uint32_t)p[3] << 24; break;
                case 0x1907: out[k] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | 0xff000000; break;
                case 0x80e0: out[k] = p[2] | (uint32_t)p[1] << 8 | (uint32_t)p[0] << 16 | 0xff000000; break;
                case 0x190a: out[k] = p[0] * 0x10101u | (uint32_t)p[1] << 24; break;
                case 0x1909: out[k] = p[0] * 0x10101u | 0xff000000; break;
                default: out[k] = 0xffffff | (uint32_t)p[0] << 24;
            }
        }
        gpu_texture_put(n, x + i, y + j, count, out);
    }
    gpu_texture_changed(n, x, y, width, height);
}
static bool power(int32_t v) { return v > 0 && v <= 1024 && !(v & (v - 1)); }
void gl_tex_image(uint32_t target, int32_t level, int32_t width, int32_t height, int32_t border, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes) {
    uint32_t size = pixel_bytes(format, type), row = 0, start = 0;
    if (target == 0x8064 || !size) return;          // a question whether it would fit
    if (target != 0x0de1) { gl_error(BAD_ENUM); return; }
    if (level < 0 || border || width < 0 || height < 0) { gl_error(BAD_VALUE); return; }
    if (level || !width || !height) return;         // the GPU has no smaller versions
    if (!power(width) || !power(height)) { gl_error(BAD_VALUE); return; }
    if (pixels && !layout(&gl_unpack, (uint32_t)width, (uint32_t)height, size, bytes, &row, &start)) return;
    if (!gl.bounds[gl.unit]) { gl_later(0x0de1, "texture 0 cannot have a picture"); gl_error(BAD_OPERATION); return; }
    if (!gpu_texture_size((int)gl.bounds[gl.unit], (uint32_t)width, (uint32_t)height)) { gl_error(NO_MEMORY); return; }
    if (pixels) fill((int)gl.bounds[gl.unit], 0, 0, (uint32_t)width, (uint32_t)height, format, size, pixels + start, row);
}
void gl_tex_sub_image(uint32_t target, int32_t level, int32_t x, int32_t y, int32_t width, int32_t height, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes) {
    uint32_t size = pixel_bytes(format, type), row, start;
    int32_t w = (int32_t)gpu_texture_width((int)gl.bounds[gl.unit]), h = (int32_t)gpu_texture_height((int)gl.bounds[gl.unit]);
    if (!size || level) return;
    if (target != 0x0de1) { gl_error(BAD_ENUM); return; }
    if (!w) { gl_error(BAD_OPERATION); return; }
    if (x < 0 || y < 0 || width < 0 || height < 0 || x > w - width || y > h - height) { gl_error(BAD_VALUE); return; }
    if (!width || !height || !layout(&gl_unpack, (uint32_t)width, (uint32_t)height, size, bytes, &row, &start)) return;
    fill((int)gl.bounds[gl.unit], (uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height, format, size, pixels + start, row);
}
bool gl_is_texture(uint32_t name) { return name && name < GPU_TEXTURES && gpu_texture_width((int)name); }
static void swap_out(const uint32_t *rgba, uint8_t *to, uint32_t count, uint32_t format, uint32_t size) {      // as the program wants them
    for (uint32_t i = 0; i < count; ++i, to += size) {
        uint32_t c = rgba[i], r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, a = c >> 24;
        bool blue_first = format == 0x80e1 || format == 0x80e0;
        to[0] = (uint8_t)(format == 0x1906 ? a : blue_first ? b : r);
        if (size > 1) to[1] = (uint8_t)(size == 2 ? a : g);
        if (size > 2) to[2] = (uint8_t)(blue_first ? r : b);
        if (size > 3) to[3] = (uint8_t)a;
    }
}
void gl_get_tex_image(uint32_t target, int32_t level, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes) {
    uint32_t row, start, size = pixel_bytes(format, type), width = gpu_texture_width((int)gl.bounds[gl.unit]), height = gpu_texture_height((int)gl.bounds[gl.unit]);
    if (target != 0x0de1) { gl_error(BAD_ENUM); return; }
    if (!size || level || !width || !layout(&gl_pack, width, height, size, bytes, &row, &start)) return;
    for (uint32_t y = 0; y < height; ++y) for (uint32_t x = 0; x < width; x += 64) {
        uint32_t in[64], count = width - x < 64 ? width - x : 64;
        uint8_t out[256];
        gpu_texture_get((int)gl.bounds[gl.unit], x, y, count, in);
        swap_out(in, out, count, format, size);
        mem_write(pixels + start + y * row + x * size, out, count * size);
    }
}
void gl_read_pixels(int32_t x, int32_t y, int32_t width, int32_t height, uint32_t format, uint32_t type, Ref pixels, uint32_t bytes) {
    uint32_t row, start, size = format == 0x1902 ? 0 : pixel_bytes(format, type);
    if (width < 0 || height < 0) { gl_error(BAD_VALUE); return; }
    if (format == 0x1902) gl_later(format, "glReadPixels: the depth cannot be read");
    if (gl_window[0] > SCREEN_W || gl_window[1] > SCREEN_H) gl_later(1, "the window is larger than the screen: glReadPixels sees the smaller picture");
    if (!size || !layout(&gl_pack, (uint32_t)width, (uint32_t)height, size, bytes, &row, &start)) return;
    Ref line = native_alloc(SCREEN_W * 3);
    if (!line) { gl_error(NO_MEMORY); return; }
    for (int32_t j = 0; j < height; ++j) {
        int32_t from = x < 0 ? 0 : x, to = x + width > SCREEN_W ? SCREEN_W : x + width;
        if (y + j < 0 || y + j >= SCREEN_H || from >= to) continue;
        Ref out = pixels + start + (uint32_t)j * row + (uint32_t)(from - x) * size;
        bool plain = format == 0x1907;
        gpu_read((uint32_t)from, (uint32_t)(SCREEN_H - 1 - y - j), (uint32_t)(to - from), 1, plain ? out : line, SCREEN_W * 3);
        for (int32_t i = from; !plain && i < to; ++i, out += size) {
            uint8_t c[3], p[4];
            mem_read(line + (uint32_t)(i - from) * 3, c, 3);
            bool blue_first = format == 0x80e1 || format == 0x80e0;
            p[0] = c[blue_first ? 2 : 0]; p[1] = c[1]; p[2] = c[blue_first ? 0 : 2]; p[3] = 255;
            if (size == 2) p[1] = 255;
            if (format == 0x1906) p[0] = 255;
            mem_write(out, p, size);
        }
    }
    native_free(line);
}

// ---- questions ----

uint32_t gl_get_floats(uint32_t name, float to[16]) {
    int32_t whole[16];
    switch (name) {
        case 0x0ba6: memcpy(to, gl.model[gl.model_top], 64); return 16;
        case 0x0ba7: memcpy(to, gl.projection[gl.projection_top], 64); return 16;
        case 0x0ba8: memcpy(to, gl.texture[gl.unit][gl.texture_top[gl.unit]], 64); return 16;
        case 0x0b00: memcpy(to, gl.color, 16); return 4;
        case 0x0c22: memcpy(to, gl.clear_color, 16); return 4;
        case 0x0b21: to[0] = gl.line_width; return 1;
        case 0x0b11: to[0] = gl.point_size; return 1;
        case 0x0b73: to[0] = gl.clear_depth; return 1;
        case 0x0bc2: to[0] = gl.alpha_limit; return 1;
        case 0x0b02: memcpy(to, gl.normal, 12); return 3;
        case 0x0b53: memcpy(to, gl.ambient, 12); to[3] = 1; return 4;
        case 0x0b62: to[0] = gl.fog_density; return 1;
        case 0x0b63: to[0] = gl.fog_start; return 1;
        case 0x0b64: to[0] = gl.fog_end; return 1;
        case 0x0b66: memcpy(to, gl.fog_color, 16); return 4;
        case 0x8038: to[0] = gl.offset_factor; return 1;
        case 0x2a00: to[0] = gl.offset_units; return 1;
        default: {
            uint32_t n = gl_get_integers(name, whole);
            for (uint32_t i = 0; i < n; ++i) to[i] = (float)whole[i];
            return n;
        }
    }
}
uint32_t gl_get_integers(uint32_t name, int32_t to[16]) {
    switch (name) {
        case 0x0ba2: memcpy(to, gl.viewport, 16); return 4;
        case 0x0c10: memcpy(to, gl.scissor, 16); return 4;
        case 0x0d33: to[0] = 1024; return 1;        // the largest side of a texture
        case 0x0ba0: to[0] = (int32_t)gl.matrix_mode; return 1;
        case 0x0ba3: to[0] = gl.model_top + 1; return 1;
        case 0x0ba4: to[0] = gl.projection_top + 1; return 1;
        case 0x0ba5: to[0] = gl.texture_top[gl.unit] + 1; return 1;
        case 0x0d36: to[0] = 32; return 1;
        case 0x0d38: case 0x0d39: to[0] = 4; return 1;
        case 0x8069: to[0] = (int32_t)gl.bounds[gl.unit]; return 1;
        case 0x0b32: to[0] = (int32_t)gl.list_base; return 1;
        case 0x0b65: to[0] = (int32_t)gl.fog_mode; return 1;
        case 0x84e0: to[0] = 0x84c0 + (int32_t)gl.unit; return 1;
        case 0x84e1: to[0] = 0x84c0 + (int32_t)gl_client; return 1;
        case 0x84e2: to[0] = 2; return 1;           // units
        case 0x0b33: to[0] = (int32_t)recording; return 1;
        case 0x0be1: to[0] = (int32_t)gl.blend_from; return 1;
        case 0x0be0: to[0] = (int32_t)gl.blend_to; return 1;
        case 0x0b74: to[0] = (int32_t)gl.depth_function; return 1;
        case 0x0bc1: to[0] = (int32_t)gl.alpha_function; return 1;
        case 0x0b72: to[0] = gl.depth_write; return 1;
        case 0x0b54: to[0] = gl.flat ? 0x1d00 : 0x1d01; return 1;
        case 0x0b45: to[0] = gl.cull_both ? 0x408 : gl.cull_front ? 0x404 : 0x405; return 1;
        case 0x0b46: to[0] = gl.front_clockwise ? 0x900 : 0x901; return 1;
        case 0x0d52: case 0x0d54: to[0] = 5; return 1;              // bits of red, blue
        case 0x0d53: to[0] = 6; return 1;
        case 0x0d55: case 0x0d57: to[0] = 0; return 1;              // of alpha, stencil
        case 0x0d56: to[0] = 24; return 1;          // of depth
        case 0x0d31: to[0] = 8; return 1;           // lights
        case 0x0cf5: to[0] = (int32_t)gl_unpack.alignment; return 1;
        case 0x0d05: to[0] = (int32_t)gl_pack.alignment; return 1;
        case 0x0bb0: to[0] = (int32_t)kept_count; return 1;
        default: gl_error(BAD_ENUM); return 0;
    }
}

void gl_start(void) {
    for (int i = 0; i < GPU_TEXTURES; ++i) { if (gpu_texture_width(i)) gpu_texture_delete(i); taken[i] = gl_wraps[i] = 0; }
    if (names) for (uint32_t i = 1; i < name_next; ++i) if (entry(i)) gl_delete_lists(i, 1);
    if (record_at) native_free(record_at);
    recording = record_at = depth = error = kept_count = 0;
    problem[0] = 0;
    now.on = false;
    memset(&gl, 0, sizeof gl);
    memset(&gl_arrays, 0, sizeof gl_arrays);
    memset(others, 0, sizeof others);
    identity(gl.model[0]); identity(gl.projection[0]); identity(gl.texture[0][0]); identity(gl.texture[1][0]);
    gl.color_write = gl.depth_write = true;
    gl.matrix_mode = 0x1700; gl.blend_from = 1; gl.alpha_function = 0x207; gl.depth_function = 0x201; gl.environment[0] = gl.environment[1] = 0x2100;
    gl_client = 0;
    gl.normal[2] = gl.fog_end = gl.fog_density = gl.lamp[0].way[2] = gl.lamp[1].way[2] = gl.material_diffuse[3] = 1;
    gl.fog_mode = 0x800;
    gl.follows = 3;
    for (int i = 0; i < 3; ++i) { gl.ambient[i] = gl.material_ambient[i] = 0.2f; gl.material_diffuse[i] = 0.8f; gl.lamp[0].diffuse[i] = 1; }
    gl.color[0] = gl.color[1] = gl.color[2] = gl.color[3] = gl.clear_depth = gl.line_width = gl.point_size = 1;
    gl.viewport[2] = gl.scissor[2] = gl_window[0]; gl.viewport[3] = gl.scissor[3] = gl_window[1];
    gl.changed = true;
    gl_unpack = gl_pack = (GlStore){.alignment = 4};
}
