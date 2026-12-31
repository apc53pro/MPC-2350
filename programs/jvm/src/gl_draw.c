// From vertices to polygons on the screen: transform, cut at the edges of what is seen, project, and one opacity for each piece.
#include "gl.h"
#include "fdlibm.h"

typedef struct { float x, y, z, w, s, t, c[4], fog; } Vertex;  // before the division by w; c: red, green, blue, alpha, 0 to 1; fog: how far in front of the viewer, and after mist() its share, 0 to 1
enum { ATTRIBUTES = 11 };

static float combined[16], edges[4];                // projection * model; the seen part of x and y, in units of w: left, bottom, right, top
static bool replaces;                               // the texture's color takes the place of the vertices'
static bool coord_matrix;                           // it is not the identity
static GpuState state;
static GpuBlend blend;
static bool by_alpha, inverted, hidden;             // the opacity depends on alpha; the color is inverted; nothing can show
static float test_limit;                            // of the alpha test, -1: no test
static float normal_matrix[9];                      // turns normals as the model matrix turns what they stand on

enum { LIGHT_TEXELS = 256 };                        // a second texture up to this size is kept here
static uint32_t light_texels[LIGHT_TEXELS], light_edits, light_kept;        // light_kept: its number, 0: none
static int light;                                   // the second texture, 0: none
static float light_scale[4], light_shift[2];        // from its coordinates to its texels

void gl_fetch(const GlArray *a, uint32_t i, float to[4]) {
    uint32_t bytes = a->type == 0x1400 || a->type == 0x1401 ? 1 : a->type == 0x1402 || a->type == 0x1403 ? 2 : a->type == 0x140a ? 8 : 4;
    Ref at = a->at + i * (a->stride ? a->stride : a->size * bytes);
    union { uint8_t b[32]; int8_t sb[32]; uint16_t h[16]; int16_t sh[16]; int32_t i[8]; float f[8]; double d[4]; } v;
    mem_read(at, &v, a->size * bytes);
    to[0] = to[1] = to[2] = 0; to[3] = 1;
    for (int k = 0; k < a->size; ++k) switch (a->type) {
        case 0x1400: to[k] = (float)v.sb[k] / 127; break;
        case 0x1401: to[k] = (float)v.b[k] / 255; break;
        case 0x1402: to[k] = v.sh[k]; break;
        case 0x1403: to[k] = v.h[k]; break;
        case 0x1404: to[k] = (float)v.i[k]; break;
        case 0x140a: to[k] = (float)v.d[k]; break;
        default: to[k] = v.f[k];
    }
}

void gl_fetch_normal(const GlArray *a, uint32_t i, float to[4]) {
    gl_fetch(a, i, to);
    float by = a->type == 0x1402 ? 1.0f / 32767 : a->type == 0x1404 ? 1.0f / 2147483647 : 1;
    for (int k = 0; k < 3; ++k) to[k] *= by;
}

// ---- what a corner's color is made of ----

static uint32_t light_texel(int x, int y) {
    int width = (int)gpu_texture_width(light), height = (int)gpu_texture_height(light);
    x = gl_wraps[light] & 1 ? x < 0 ? 0 : x >= width ? width - 1 : x : x & (width - 1);
    y = gl_wraps[light] & 2 ? y < 0 ? 0 : y >= height ? height - 1 : y : y & (height - 1);
    if (light_kept) return light_texels[y * width + x];
    uint32_t c;
    gpu_texture_get(light, (uint32_t)x, (uint32_t)y, 1, &c);
    return c;
}
static void light_up(const float at[4], float c[4]) {
    float x = at[0] * light_scale[0] + at[1] * light_scale[1] + light_shift[0], y = at[0] * light_scale[2] + at[1] * light_scale[3] + light_shift[1];
    if (!(x > -1e8f && x < 1e8f && y > -1e8f && y < 1e8f)) return;
    if (gl_wraps[light] & 4) {
        uint32_t p = light_texel((int)__builtin_floorf(x), (int)__builtin_floorf(y));
        for (int k = 0; k < 4; ++k) c[k] *= (float)(p >> 8 * k & 255) / 255;
        return;
    }
    x -= 0.5f; y -= 0.5f;                           // between the four nearest texels
    int left = (int)__builtin_floorf(x), low = (int)__builtin_floorf(y);
    float fx = x - (float)left, fy = y - (float)low;
    uint32_t p[4] = {light_texel(left, low), light_texel(left + 1, low), light_texel(left, low + 1), light_texel(left + 1, low + 1)};
    for (int k = 0; k < 4; ++k) {
        float v[4];
        for (int j = 0; j < 4; ++j) v[j] = (float)(p[j] >> 8 * k & 255);
        float first = v[0] + (v[1] - v[0]) * fx, second = v[2] + (v[3] - v[2]) * fx;
        c[k] *= (first + (second - first) * fy) / 255;
    }
}
static void shine(const float n[4], float c[4]) {   // the lamps on a normal
    float to[3], length = 0, material[3];           // its ambient part; c becomes the diffuse one
    for (int k = 0; k < 3; ++k) { to[k] = normal_matrix[k] * n[0] + normal_matrix[3 + k] * n[1] + normal_matrix[6 + k] * n[2]; length += to[k] * to[k]; }
    if (gl.normalize && length > 0) { length = 1 / __builtin_sqrtf(length); for (int k = 0; k < 3; ++k) to[k] *= length; }
    memcpy(material, gl.color_material && gl.follows & 1 ? c : gl.material_ambient, 12);
    if (!gl.color_material || !(gl.follows & 2)) memcpy(c, gl.material_diffuse, 16);
    float sum[3];
    for (int k = 0; k < 3; ++k) sum[k] = gl.ambient[k] * material[k];
    for (int i = 0; i < 2; ++i) if (gl.lamp_on[i]) {
        float part = to[0] * gl.lamp[i].way[0] + to[1] * gl.lamp[i].way[1] + to[2] * gl.lamp[i].way[2];
        if (!(part > 0)) part = 0;
        for (int k = 0; k < 3; ++k) sum[k] += gl.lamp[i].ambient[k] * material[k] + part * gl.lamp[i].diffuse[k] * c[k];
    }
    memcpy(c, sum, 12);
}
static float fog_at(float z) {                      // the share of fog that far from the viewer
    z = __builtin_fabsf(z);
    float clear, x = gl.fog_density * z;
    if (gl.fog_mode == 0x2601) clear = gl.fog_end == gl.fog_start ? (float)(z < gl.fog_end) : (gl.fog_end - z) / (gl.fog_end - gl.fog_start);
    else clear = (float)fd_exp(-(double)(gl.fog_mode == 0x801 ? x * x : x));
    return clear >= 1 ? 0 : clear > 0 ? 1 - clear : 1;
}
static float fog_edge(float z) {                    // the next distance after z where a large polygon is cut: the share between two of them is nearly even on the screen
    bool even = gl.fog_mode == 0x2601;
    float range = even ? gl.fog_end : gl.fog_density > 0 ? 1 / gl.fog_density : 0, at = range / 8, past = z * 1.001f;
    if (!(range > 0)) return 0;
    if (even && past < gl.fog_start) return gl.fog_start;
    for (int i = 0; i < 60 && at <= past; ++i) at *= 1.41421f;
    return even && past < gl.fog_end && at > gl.fog_end ? gl.fog_end : at;
}
static void clamp(float c[4]) { for (int k = 0; k < 4; ++k) c[k] = c[k] > 1 ? 1 : c[k] > 0 ? c[k] : 0; }
static void fetch(const GlArrays *a, uint32_t i, Vertex *v) {
    float p[4], q[4];
    gl_fetch(&a->vertex, i, p);
    const float *m = combined;
    for (int k = 0; k < 4; ++k) (&v->x)[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k] * p[3];
    v->s = v->t = 0;
    if (a->coord.on) {
        gl_fetch(&a->coord, i, q);
        v->s = q[0]; v->t = q[1];
        if (coord_matrix) { const float *t = gl.texture[0][gl.texture_top[0]]; v->s = t[0] * q[0] + t[4] * q[1] + t[8] * q[2] + t[12] * q[3]; v->t = t[1] * q[0] + t[5] * q[1] + t[9] * q[2] + t[13] * q[3]; }
    }
    if (a->color.on) gl_fetch(&a->color, i, v->c); else memcpy(v->c, gl.color, 16);
    if (gl.lighting) {
        if (a->normal.on) {
            gl_fetch_normal(&a->normal, i, q);
        } else memcpy(q, gl.normal, 12);
        shine(q, v->c);
    }
    clamp(v->c);
    if (replaces) v->c[0] = v->c[1] = v->c[2] = v->c[3] = 1;
    if (light) { if (a->light.on) gl_fetch(&a->light, i, q); else memcpy(q, gl.light_at, 8); light_up(q, v->c); }
    const float *e = gl.model[gl.model_top];
    v->fog = gl.fog ? -(e[2] * p[0] + e[6] * p[1] + e[10] * p[2] + e[14]) : 0;
}
static void mist(Vertex *v) {                       // with a texture the GPU adds the fog, else it is part of the color
    if (!gl.fog) return;
    v->fog = fog_at(v->fog);
    for (int k = 0; k < 3; ++k) v->c[k] = v->c[k] * (1 - v->fog) + (state.texture ? 0 : v->fog * gl.fog_color[k]);
    if (!state.texture) v->fog = 0;
}

// ---- cutting ----

static uint32_t cut(Vertex *v, uint32_t n, const float *side) {        // keeps where side is not negative
    Vertex out[GPU_CORNERS];
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t next = i + 1 == n ? 0 : i + 1;
        if (side[i] >= 0 && k < GPU_CORNERS) out[k++] = v[i];
        if ((side[i] >= 0) != (side[next] >= 0) && k < GPU_CORNERS) {
            float at = side[i] / (side[i] - side[next]);
            for (int j = 0; j < ATTRIBUTES; ++j) (&out[k].x)[j] = (&v[i].x)[j] + ((&v[next].x)[j] - (&v[i].x)[j]) * at;
            ++k;
        }
    }
    memcpy(v, out, k * sizeof *v);
    return k;
}
static float beyond(const Vertex *v, int plane) {   // negative: outside
    switch (plane) {
        case 0: return v->z + v->w;
        case 1: return v->w - v->z;
        case 2: return v->x - edges[0] * v->w;
        case 3: return v->y - edges[1] * v->w;
        case 4: return edges[2] * v->w - v->x;
        default: return edges[3] * v->w - v->y;
    }
}
static uint32_t cut_to_view(Vertex *v, uint32_t n) {
    for (int plane = 0; plane < 6 && n; ++plane) {
        float side[GPU_CORNERS];
        bool all = true;
        for (uint32_t i = 0; i < n; ++i) { side[i] = beyond(&v[i], plane); if (side[i] < 0) all = false; }
        if (!all) n = cut(v, n, side);
    }
    return n;
}

// ---- to the screen ----

static GpuCorner on_screen(const Vertex *v) {
    float i = 1 / v->w;
    GpuCorner c = {(float)gl.viewport[0] + (v->x * i + 1) * 0.5f * (float)gl.viewport[2], SCREEN_H - ((float)gl.viewport[1] + (v->y * i + 1) * 0.5f * (float)gl.viewport[3]), (v->z * i + 1) * 0.5f, i, v->s, v->t, 0};
    if (gl_window[0] > SCREEN_W) c.x *= (float)SCREEN_W / (float)gl_window[0];
    if (gl_window[1] > SCREEN_H) c.y = SCREEN_H - (SCREEN_H - c.y) * SCREEN_H / (float)gl_window[1];
    c.x = c.x < 0 ? 0 : c.x > SCREEN_W ? SCREEN_W : c.x;
    c.y = c.y < 0 ? 0 : c.y > SCREEN_H ? SCREEN_H : c.y;
    return c;
}
static uint32_t byte_of(float v) { return v >= 1 ? 255 : v > 0 ? (uint32_t)(v * 255 + 0.5f) : 0; }
static uint32_t rgb_of(const float c[3]) { return byte_of(c[0]) | byte_of(c[1]) << 8 | byte_of(c[2]) << 16; }
static void paint(const Vertex *v, uint32_t n, GpuCorner *c) {
    float light_part[GPU_CORNERS][3], most[3] = {0, 0, 0};
    for (uint32_t i = 0; i < n; ++i) {
        if (inverted) { float other[3] = {1 - v[i].c[0], 1 - v[i].c[1], 1 - v[i].c[2]}; c[i].rgb = rgb_of(other); }
        else c[i].rgb = rgb_of(v[i].c) | byte_of(v[i].fog) << 24;
        if (state.negative) for (int k = 0; k < 3; ++k) {           // 1 - (texture * color + fog) = (1 - texture) * color + what is added here
            light_part[i][k] = 1 - v[i].c[k] - v[i].fog * gl.fog_color[k];
            if (light_part[i][k] > most[k]) most[k] = light_part[i][k];
        }
    }
    if (!state.negative) return;
    state.fog = 1u << 24 | rgb_of(most);            // one color, and how much of it at each corner: exact for grays, or if all corners are alike
    for (uint32_t i = 0; i < n; ++i) {
        float part = 0;
        for (int k = 0; k < 3; ++k) if (most[k] > 0 && light_part[i][k] / most[k] > part) part = light_part[i][k] / most[k];
        c[i].rgb = (c[i].rgb & 0xffffff) | byte_of(part) << 24;
    }
}
static void move_away(GpuCorner *c, uint32_t n) {   // glPolygonOffset
    float slope = 0;
    for (uint32_t i = 1; i + 1 < n; ++i) {
        float ax = c[i].x - c[0].x, ay = c[i].y - c[0].y, az = c[i].z - c[0].z, bx = c[i + 1].x - c[0].x, by = c[i + 1].y - c[0].y, bz = c[i + 1].z - c[0].z, area = ax * by - ay * bx;
        if (__builtin_fabsf(area) < 1) continue;    // too thin to tell
        float dx = __builtin_fabsf((az * by - ay * bz) / area), dy = __builtin_fabsf((ax * bz - az * bx) / area);
        slope = dx > dy ? dx : dy;
        break;
    }
    float by = gl.offset_factor * slope + gl.offset_units * (1.0f / 65536);
    for (uint32_t i = 0; i < n; ++i) c[i].z += by;
}
static void give(const Vertex *v, uint32_t n, uint32_t opacity) {
    GpuCorner c[GPU_CORNERS];
    if (blend == BLEND_OPACITY && opacity == 16) state.blend = BLEND_NONE; else state.blend = blend;
    state.opacity = (uint8_t)opacity;
    for (uint32_t i = 0; i < n; ++i) { if (!(v[i].w > 1e-9f)) return; c[i] = on_screen(&v[i]); }
    paint(v, n, c);
    if (gl.offset_on) move_away(c, n);
    gpu_polygon(&state, c, n);
}
static uint32_t sixteenths(float v) { return v >= 1 ? 16 : (uint32_t)(v * 16 + 0.5f); }

// The alpha that a drawn thing has at most decides which texels are holes. Returns the mean alpha of the others, -1: nothing shows.
static float holes(const Vertex *v, uint32_t n, float alpha) {
    int limit = -1;
    if (test_limit >= 0) {
        if (alpha <= test_limit) return -1;
        limit = (int)(test_limit * 255 / alpha + 0.001f);
        if (limit > 254) return -1;
    }
    if (!state.texture) return 1;
    if (by_alpha && limit < 0) limit = 0;           // see-through texels show nothing
    gpu_texture_use(state.texture, limit);
    if (!by_alpha) return 1;
    float s0 = v->s, s1 = s0, t0 = v->t, t1 = t0;
    for (uint32_t i = 1; i < n; ++i) { if (v[i].s < s0) s0 = v[i].s; if (v[i].s > s1) s1 = v[i].s; if (v[i].t < t0) t0 = v[i].t; if (v[i].t > t1) t1 = v[i].t; }
    return (float)gpu_texture_mean(state.texture, s0, t0, s1, t1, state.repeat_s, state.repeat_t) / 255;
}
static bool turned_away(const Vertex *v, uint32_t n) {
    float area = 0;
    for (uint32_t i = 1; i + 1 < n; ++i) {
        float x0 = v[0].x / v[0].w, y0 = v[0].y / v[0].w;
        area += (v[i].x / v[i].w - x0) * (v[i + 1].y / v[i + 1].w - y0) - (v[i].y / v[i].w - y0) * (v[i + 1].x / v[i + 1].w - x0);
    }
    bool front = gl.front_clockwise ? area < 0 : area > 0;
    return gl.cull_both || front == gl.cull_front;
}
// Opacity knows 16 steps. Colors have more: old * (1 - alpha), and then color * alpha is added.
static void smooth(Vertex *v, uint32_t n) {
    Vertex under[GPU_CORNERS];
    bool black = true, depth = state.depth_write;
    memcpy(under, v, n * sizeof *v);
    for (uint32_t i = 0; i < n; ++i) for (int k = 0; k < 3; ++k) {
        under[i].c[k] = 1 - v[i].c[3];
        if ((v[i].c[k] *= v[i].c[3]) > 0) black = false;
    }
    state.depth_write = depth && black;             // the last one writes it, or it would hide the other
    blend = BLEND_DARKEN;
    give(under, n, 16);
    state.depth_write = depth;
    blend = BLEND_ADD;
    if (!black) give(v, n, 16);
    blend = BLEND_OPACITY;
}
static void by_opacity(Vertex *v, uint32_t n) {
    float low = v[0].c[3], high = low;
    for (uint32_t i = 1; i < n; ++i) { if (v[i].c[3] < low) low = v[i].c[3]; if (v[i].c[3] > high) high = v[i].c[3]; }
    float mean = holes(v, n, high);
    if (mean < 0) return;
    if (!by_alpha) { give(v, n, 16); return; }
    uint32_t from = sixteenths(low * mean), to = sixteenths(high * mean);
    if (from == to) { if (to) give(v, n, to); return; }
    if (!state.texture && blend == BLEND_OPACITY) { smooth(v, n); return; }
    if (n + 2 > GPU_CORNERS) { give(v, n, (from + to) / 2); return; }
    for (uint32_t step = from ? from : 1; step <= to; ++step) {     // a piece for each step of the opacity
        Vertex part[GPU_CORNERS];
        float side[GPU_CORNERS];
        uint32_t k = n;
        memcpy(part, v, n * sizeof *v);
        for (uint32_t i = 0; i < k; ++i) side[i] = part[i].c[3] * mean * 16 - ((float)step - 0.5f);
        k = cut(part, k, side);
        for (uint32_t i = 0; i < k; ++i) side[i] = (float)step + 0.5f - part[i].c[3] * mean * 16;
        k = cut(part, k, side);
        if (k >= 3) give(part, k, step);
    }
}
static void flat_polygon(Vertex *v, uint32_t n) {   // of 3 or 4 corners in one plane, and so are its colors
    if (!(n = cut_to_view(v, n)) || (gl.cull && turned_away(v, n))) return;
    while (gl.fog && n >= 3 && n + 2 <= GPU_CORNERS) {              // the GPU blends corners evenly on the screen, and fog over a long way is not even there
        Vertex part[GPU_CORNERS];
        float side[GPU_CORNERS], low = v[0].fog, high = low;
        for (uint32_t i = 1; i < n; ++i) { if (v[i].fog < low) low = v[i].fog; if (v[i].fog > high) high = v[i].fog; }
        if (!(low >= 0) || __builtin_fabsf(fog_at(high) - fog_at(low)) <= 1.0f / 16) break;
        float edge = fog_edge(low);
        if (!(edge > low && edge < high)) break;
        memcpy(part, v, n * sizeof *v);
        for (uint32_t i = 0; i < n; ++i) side[i] = edge - v[i].fog;
        uint32_t k = cut(part, n, side);
        for (uint32_t i = 0; i < k; ++i) mist(&part[i]);
        if (k >= 3) by_opacity(part, k);
        for (uint32_t i = 0; i < n; ++i) side[i] = v[i].fog - edge;
        n = cut(v, n, side);
    }
    if (n < 3) return;
    for (uint32_t i = 0; i < n; ++i) mist(&v[i]);
    by_opacity(v, n);
}
static void polygon(const Vertex *v, uint32_t n) {
    Vertex part[GPU_CORNERS];
    if (n == 4) {                                   // a parallelogram can be drawn at once, any other shape as two triangles
        bool even = true;
        for (int j = 0; even && j < ATTRIBUTES; ++j) {
            float a = (&v[0].x)[j], b = (&v[1].x)[j], c = (&v[2].x)[j], d = (&v[3].x)[j];
            float size = __builtin_fabsf(a) + __builtin_fabsf(b) + __builtin_fabsf(c) + __builtin_fabsf(d);
            even = __builtin_fabsf(a - b + c - d) <= size * 1e-5f + 1e-6f;
        }
        if (!even) {
            Vertex half[3] = {v[0], v[2], v[3]};
            polygon(v, 3);
            polygon(half, 3);
            return;
        }
    }
    memcpy(part, v, n * sizeof *v);
    flat_polygon(part, n);
}
static void line(const Vertex *a, const Vertex *b, float width) {       // a polygon along it; a point: from a to a
    Vertex v[2] = {*a, *b};
    for (int plane = 0; plane < 6; ++plane) {
        float x = beyond(&v[0], plane), y = beyond(&v[1], plane);
        if (x < 0 && y < 0) return;
        if (x >= 0 && y >= 0) continue;
        Vertex *out = x < 0 ? &v[0] : &v[1];
        const Vertex first = v[0], second = v[1];
        for (int j = 0; j < ATTRIBUTES; ++j) (&out->x)[j] = (&first.x)[j] + ((&second.x)[j] - (&first.x)[j]) * (x / (x - y));
    }
    mist(&v[0]);
    mist(&v[1]);
    float alpha = (v[0].c[3] + v[1].c[3]) * 0.5f, mean = holes(v, 2, alpha);
    if (mean < 0 || !(v[0].w > 1e-9f) || !(v[1].w > 1e-9f)) return;
    uint32_t opacity = by_alpha ? sixteenths(alpha * mean) : 16;
    GpuCorner p = on_screen(&v[0]), q = on_screen(&v[1]), c[4] = {p, q};
    paint(v, 2, c);
    p.rgb = c[0].rgb; q.rgb = c[1].rgb;
    float dx = __builtin_fabsf(q.x - p.x), dy = __builtin_fabsf(q.y - p.y), half = width * 0.5f;
    bool level = dx >= dy, point = a == b;
    if (point) { p.x -= half; q.x += half; }
    c[0] = c[1] = p;
    c[2] = c[3] = q;
    for (int i = 0; i < 4; ++i) {
        float by = i == 0 || i == 3 ? -half : half;
        if (level) c[i].y += by; else c[i].x += by;
        c[i].x = c[i].x < 0 ? 0 : c[i].x > SCREEN_W ? SCREEN_W : c[i].x;
        c[i].y = c[i].y < 0 ? 0 : c[i].y > SCREEN_H ? SCREEN_H : c[i].y;
    }
    state.blend = blend == BLEND_OPACITY && opacity == 16 ? BLEND_NONE : blend;
    state.opacity = (uint8_t)opacity;
    gpu_polygon(&state, c, 4);
}

// ---- state ----

static void blending(void) {
    uint32_t from = gl.blend_from, to = gl.blend_to;
    blend = BLEND_NONE;
    by_alpha = inverted = hidden = false;
    if (!gl.blend || (from == 1 && to == 0)) return;
    if (from == 0 && to == 1) { hidden = true; return; }
    if (from == 0x302 && to == 0x303) { blend = BLEND_OPACITY; by_alpha = true; }
    else if (from == 0x302 && to == 1) { blend = BLEND_ADD; by_alpha = true; }
    else if (from == 1 && to == 1) blend = BLEND_ADD;
    else if ((from == 0 && to == 0x300) || (from == 0x306 && to == 0)) blend = BLEND_DARKEN;
    else if (from == 0 && to == 0x301) { blend = BLEND_DARKEN; if (state.texture) state.negative = true; else inverted = true; }
    else if (from == 1 && to == 0x303) { blend = BLEND_OPACITY; by_alpha = true; gl_later(from << 16 | to, "blending of colors already multiplied by alpha comes out darker"); }
    else if (from == 0x306 && to == 0x300) { blend = BLEND_DARKEN; gl_later(from << 16 | to, "blending of twice the product comes out darker"); }
    else { blend = BLEND_OPACITY; by_alpha = true; gl_later(from << 16 | to, "this blending is not known, and is drawn by opacity"); }
}
static void prepare_light(void) {
    light = gl.textured[1] ? (int)gl.bounds[1] : 0;
    uint32_t width = gpu_texture_width(light), height = gpu_texture_height(light);
    if (!width) light = 0;
    if (!light) return;
    if (light_kept != (uint32_t)light || light_edits != gpu_texture_edits) {
        light_kept = width * height <= LIGHT_TEXELS ? (uint32_t)light : 0;
        for (uint32_t y = 0; light_kept && y < height; ++y) gpu_texture_get(light, 0, y, width, light_texels + y * width);
        light_edits = gpu_texture_edits;
    }
    const float *t = gl.texture[1][gl.texture_top[1]];
    for (int k = 0; k < 2; ++k) {
        float side = (float)(k ? height : width);
        light_scale[2 * k] = t[k] * side; light_scale[2 * k + 1] = t[4 + k] * side; light_shift[k] = t[12 + k] * side;
    }
}
static void prepare_normals(void) {                 // the inverse of the model matrix, turned on its side
    const float *m = gl.model[gl.model_top];
    float size = 0, longer = 0;
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) {
        int c1 = (c + 1) % 3, c2 = (c + 2) % 3, r1 = (r + 1) % 3, r2 = (r + 2) % 3;
        normal_matrix[3 * c + r] = m[4 * c1 + r1] * m[4 * c2 + r2] - m[4 * c1 + r2] * m[4 * c2 + r1];
    }
    for (int r = 0; r < 3; ++r) { size += m[r] * normal_matrix[r]; longer += normal_matrix[6 + r] * normal_matrix[6 + r]; }
    if (gl.rescale) size = size < 0 ? -__builtin_sqrtf(longer) : __builtin_sqrtf(longer);
    for (int i = 0; size != 0 && i < 9; ++i) normal_matrix[i] /= size;
}
static void prepare(void) {
    if (gl.changed) {
        const float *p = gl.projection[gl.projection_top], *m = gl.model[gl.model_top], *t = gl.texture[0][gl.texture_top[0]];
        for (int c = 0; c < 4; ++c) for (int i = 0; i < 4; ++i) combined[4 * c + i] = p[i] * m[4 * c] + p[4 + i] * m[4 * c + 1] + p[8 + i] * m[4 * c + 2] + p[12 + i] * m[4 * c + 3];
        coord_matrix = false;
        for (int i = 0; i < 16; ++i) if (t[i] != (i % 5 == 0)) coord_matrix = true;
        gl.changed = false;
    }
    memset(&state, 0, sizeof state);
    if (gl.textured[0] && gpu_texture_width((int)gl.bounds[0])) state.texture = (int)gl.bounds[0];
    replaces = state.texture && gl.environment[0] == 0x1e01;
    state.repeat_s = !(gl_wraps[gl.bounds[0]] & 1);
    state.repeat_t = !(gl_wraps[gl.bounds[0]] & 2);
    if (state.texture && gl.fog) state.fog = 1u << 24 | rgb_of(gl.fog_color);
    prepare_light();
    if (gl.lighting) prepare_normals();
    state.color_write = gl.color_write;
    state.depth_test = gl.depth_test;
    state.depth_write = gl.depth_write;
    state.depth_function = gl.depth_function == 0x201 ? 0 : gl.depth_function == 0x207 ? 2 : 1;
    gl_clip_box(state.clip);
    blending();
    if (gl.depth_test && gl.depth_function == 0x200) hidden = true;
    if (gl.depth_test && gl.depth_function != 0x200 && gl.depth_function != 0x201 && gl.depth_function != 0x203 && gl.depth_function != 0x207) gl_later(gl.depth_function, "this depth test is not known, and lets what is as near pass");
    test_limit = -1;
    if (gl.alpha_test) {
        if (gl.alpha_function == 0x204) test_limit = gl.alpha_limit;
        else if (gl.alpha_function == 0x206) test_limit = gl.alpha_limit > 0 ? gl.alpha_limit - 1.0f / 512 : -1;
        else if (gl.alpha_function == 0x200) hidden = true;
        else if (gl.alpha_function != 0x207) gl_later(gl.alpha_function << 8, "this alpha test is not known, and lets all pass");
    }
    float width = (float)gl.viewport[2], height = (float)gl.viewport[3], x = (float)gl.viewport[0], y = (float)gl.viewport[1];
    if (width <= 0 || height <= 0) { hidden = true; return; }
    edges[0] = -x / width * 2 - 1; edges[1] = -y / height * 2 - 1; edges[2] = ((float)gl_window[0] - x) / width * 2 - 1; edges[3] = ((float)gl_window[1] - y) / height * 2 - 1;
    for (int i = 0; i < 4; ++i) { if (edges[i] < -1) edges[i] = -1; if (edges[i] > 1) edges[i] = 1; }
}

void gl_draw(const GlArrays *a, uint32_t mode, uint32_t first, uint32_t count, Ref indices, uint32_t index_bytes) {
    prepare();
    if (hidden) return;
    Vertex v[4], start;
    // How many vertices make a thing, and how many the next one has of its own.
    static const uint8_t takes[10] = {1, 2, 2, 2, 3, 3, 3, 4, 4, 3}, moves[10] = {1, 2, 1, 1, 3, 1, 1, 4, 2, 1};
    uint32_t have = 0, thing = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t n = !indices ? first + i : index_bytes == 1 ? mem_r8(indices + i) : index_bytes == 2 ? mem_r16(indices + 2 * i) : mem_r32(indices + 4 * i);
        fetch(a, n, &v[have++]);
        if (!i) start = v[0];
        if (have < takes[mode]) continue;
        Vertex p[4];
        memcpy(p, v, sizeof p);
        if (mode == 5 && thing & 1) { p[0] = v[1]; p[1] = v[0]; }
        if (mode == 8) { p[2] = v[3]; p[3] = v[2]; }
        if (gl.flat && mode) {                      // the last vertex of a thing colors it, the first one a polygon
            const Vertex *one = mode == 9 ? &start : &v[have - 1];
            for (uint32_t k = 0; k < have; ++k) memcpy(p[k].c, one->c, 16);
        }
        if (mode == 0) line(&p[0], &p[0], gl.point_size);
        else if (mode <= 3) line(&p[0], &p[1], gl.line_width);
        else polygon(p, have);
        ++thing;
        have -= moves[mode];                        // what the next one shares
        if (mode == 6 || mode == 9) { v[1] = v[2]; have = 2; }
        else if (have) memmove(v, v + moves[mode], have * sizeof *v);
    }
    if (mode == 2 && count > 1) {                   // the loop closes
        if (gl.flat) memcpy(v[0].c, start.c, 16);
        mist(&v[0]); mist(&start);
        line(&v[0], &start, gl.line_width);
    }
}
