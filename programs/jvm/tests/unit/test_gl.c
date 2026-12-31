#include <stdlib.h>
#include "check.h"
#include <math.h>
#include "../../src/gl.h"

static uint32_t w(float v) { union { float f; uint32_t i; } u = {v}; return u.i; }
#define CALL(what, ...) do { uint32_t a_[] = {__VA_ARGS__}; gl_call(what, a_, sizeof a_ / 4); } while (0)
#define CALL0(what) gl_call(what, NULL, 0)
static uint16_t at(int x, int y) {
    uint16_t v;
    gpu_flush();
    CHECK(plat_gpu_read((uint32_t)plat_gpu(GPU_BACK, NULL, 0) * 0x96000 + (uint32_t)(y * 1280 + x * 2), &v, 2) >= 0);
    return v;
}
#define SEE(x, y, want) do { uint16_t p_ = at(x, y); if (p_ != (want)) { printf("line %d: at %d, %d: %04x\n", __LINE__, x, y, p_); exit(1); } } while (0)
static void begin(void) {
    plat_screen = "-";
    config = (VmConfig){.frames = 64, .fast_frames = 8, .nursery_pages = 2, .heap_max = 8u << 20, .swap_path = "test-gl.swap"};
    mem_start(&config);
    gl_start();
    CALL(G_CLEAR, 0x4100);
}
static void flat_view(void) {                       // pixels from the top left, as the game's menus
    CALL(G_MATRIX_MODE, 0x1701); CALL0(G_LOAD_IDENTITY);
    CALL(G_ORTHO, w(0), w(640), w(480), w(0), w(1000), w(3000));
    CALL(G_MATRIX_MODE, 0x1700); CALL0(G_LOAD_IDENTITY); CALL(G_TRANSLATE, w(0), w(0), w(-2000));
}
static void color(float r, float g, float b, float a) { CALL(G_COLOR, w(r), w(g), w(b), w(a)); }
static void box(float x, float y, float width, float height) {
    gl_begin(7);
    gl_coord(0, 0); gl_vertex(x, y, 0); gl_coord(0, 1); gl_vertex(x, y + height, 0); gl_coord(1, 1); gl_vertex(x + width, y + height, 0); gl_coord(1, 0); gl_vertex(x + width, y, 0);
    gl_end();
}
static void close_to(const float *got, const float *want, int n) {
    for (int i = 0; i < n; ++i) if (fabsf(got[i] - want[i]) > 1e-4f * (1 + fabsf(want[i]))) { printf("%d: %f, wanted %f\n", i, got[i], want[i]); exit(1); }
}

static void matrices(void) {
    begin();
    float m[16];
    CALL(G_TRANSLATE, w(1), w(2), w(3)); CALL(G_ROTATE, w(90), w(0), w(0), w(2)); CALL(G_SCALE, w(2), w(3), w(4));
    CHECK(gl_get_floats(0xba6, m) == 16);
    close_to(m, (float[]){0, 2, 0, 0, -3, 0, 0, 0, 0, 0, 4, 0, 1, 2, 3, 1}, 16);
    CALL0(G_LOAD_IDENTITY); CALL(G_ROTATE, w(30), w(1), w(2), w(-2));      // worked out in Python
    CHECK(gl_get_floats(0xba6, m) == 16);
    close_to(m, (float[]){0.88091147f, -0.30356120f, -0.36310547f, 0, 0.36310547f, 0.92556967f, 0.10712240f, 0, 0.30356120f, -0.22621093f, 0.92556967f, 0, 0, 0, 0, 1}, 16);
    CALL(G_MATRIX_MODE, 0x1701); CALL(G_PERSPECTIVE, w(70), w(4.0f / 3), w(0.05f), w(256));
    CHECK(gl_get_floats(0xba7, m) == 16);
    close_to(m, (float[]){1.07111101f, 0, 0, 0, 0, 1.42814801f, 0, 0, 0, 0, -1.00039070f, -1, 0, 0, -0.10001954f, 0}, 16);
    CALL0(G_LOAD_IDENTITY); CALL(G_ORTHO, w(0), w(320), w(240), w(0), w(1000), w(3000));
    CHECK(gl_get_floats(0xba7, m) == 16);
    close_to(m, (float[]){0.00625f, 0, 0, 0, 0, -0.00833333f, 0, 0, 0, 0, -0.001f, 0, -1, 1, -2, 1}, 16);
    CALL(G_ORTHO, w(1), w(1), w(0), w(1), w(0), w(1));
    CHECK(gl_get_error() == 0x501 && gl_get_error() == 0);
    int32_t v[16];
    CHECK(gl_get_integers(0xba2, v) == 4 && v[2] == 640 && v[3] == 480 && gl_get_integers(0x1234, v) == 0 && gl_get_error() == 0x500);
}
static void stack(void) {
    begin();
    for (int i = 0; i < 31; ++i) { CALL0(G_PUSH_MATRIX); CALL(G_TRANSLATE, w(1), w(0), w(0)); }
    CHECK(!gl_get_error());
    CALL0(G_PUSH_MATRIX); CALL0(G_PUSH_MATRIX);
    CHECK(gl_get_error() == 0x503 && !gl_get_error());
    float m[16];
    gl_get_floats(0xba6, m); CHECK(m[12] == 31);
    for (int i = 0; i < 31; ++i) CALL0(G_POP_MATRIX);
    gl_get_floats(0xba6, m); CHECK(m[12] == 0 && !gl_get_error());
    CALL0(G_POP_MATRIX);
    CHECK(gl_get_error() == 0x504);
    CALL(G_ENABLE, 0x9999); CHECK(gl_get_error() == 0x500);
    flat_view(); box(10, 10, 5, 5); SEE(12, 12, 0xffff);        // and drawing goes on
}
static Ref vertices;
static void vertex(int i, float x, float y, uint32_t c) {       // as the game's Tessellator: x y z, s t, color, normal, nothing
    uint32_t v[8] = {w(x), w(y), w(0), w(0), w(0), c, 0, 0};
    mem_write(vertices + 32 * (uint32_t)i, v, 32);
}
static void arrays_on(uint32_t bytes) {
    gl_arrays.vertex = (GlArray){vertices, bytes, 32, 0x1406, 3, true};
    gl_arrays.color = (GlArray){vertices + 20, bytes - 20, 32, 0x1401, 4, true};
    gl_arrays.coord = (GlArray){vertices + 12, bytes - 12, 32, 0x1406, 2, true};
}
static void arrays(void) {
    begin(); flat_view();
    vertices = native_alloc(1 << 12);
    for (int k = 0; k < 3; ++k) {
        float x = (float)(20 + 30 * k);
        uint32_t c = 0xffu << 8 * k | 0xff000000;
        vertex(4 * k, x, 20, c); vertex(4 * k + 1, x, 40, c); vertex(4 * k + 2, x + 20, 40, c); vertex(4 * k + 3, x + 20, 20, c);
    }
    arrays_on(12 * 32);
    gl_draw_arrays(7, 4, 8);
    SEE(30, 30, 0); SEE(50, 20, 0x07e0); SEE(69, 39, 0x07e0); SEE(70, 39, 0); SEE(49, 30, 0); SEE(85, 30, 0x001f);
    uint8_t order[] = {0, 1, 2, 0, 2, 3};
    Ref indices = native_alloc(8);
    mem_write(indices, order, 6);
    gl_draw_elements(4, 6, 0x1401, indices, 6);
    SEE(21, 38, 0xf800); SEE(38, 21, 0xf800);
    gl_arrays.color.on = false;
    color(1, 1, 0, 1);
    gl_draw_arrays(5, 0, 3); SEE(21, 38, 0xffe0);
    gl_draw_arrays(1, 4, 2); SEE(49, 30, 0xffe0); SEE(52, 30, 0x07e0);
    CHECK(!gl_get_error() && !gl_problem());
}
static void lists(void) {
    begin(); flat_view();
    uint32_t n = gl_gen_lists(100);
    CHECK(n == 1 && gl_gen_lists(3) == 101 && gl_is_list(103) && !gl_is_list(104));
    gl_new_list(n, 0x1300); box(0, 0, 10, 10); CALL(G_TRANSLATE, w(20), w(0), w(0)); gl_end_list();
    SEE(5, 5, 0);
    gl_new_list(n + 1, 0x1300); CALL(G_CALL_LIST, n); CALL(G_CALL_LIST, n); CALL(G_CALL_LIST, n + 1); gl_end_list();        // in itself too
    CALL0(G_PUSH_MATRIX); CALL(G_CALL_LIST, n + 1); CALL0(G_POP_MATRIX);
    SEE(5, 5, 0xffff); SEE(25, 5, 0xffff); SEE(15, 5, 0); SEE(625, 5, 0xffff);
    gl_new_list(n, 0x1301); color(0, 1, 0, 1); box(0, 20, 10, 10); gl_end_list();        // recorded again, and drawn at once
    SEE(5, 25, 0x07e0);
    gl_delete_lists(n, 1);
    CALL(G_CALL_LIST, n); CALL(G_CALL_LIST, n + 1); CALL(G_CALL_LIST, 5000000);          // names without a list: nothing happens
    CHECK(!gl_get_error());
    for (uint32_t i = 0; i < 3; ++i) { gl_new_list(10 + i, 0x1300); color(i == 0, i == 1, i == 2, 1); box((float)(100 + 20 * i), 100, 10, 10); gl_end_list(); }
    int32_t names[3] = {2, 0, 1};
    Ref buffer = native_alloc(12);
    mem_write(buffer, names, 12);
    CALL(G_LIST_BASE, 10); gl_call_lists(3, 0x1404, buffer);
    gl_new_list(15, 0x1300); box(160, 100, 10, 10); gl_end_list(); color(1, 1, 0, 1); CALL(G_CALL_LIST, 15); SEE(165, 105, 0xffe0);       // the color of the time when it is called
    SEE(105, 105, 0xf800); SEE(125, 105, 0x07e0); SEE(145, 105, 0x001f);
    gl_new_list(20, 0x1300); gl_new_list(21, 0x1300); CHECK(gl_get_error() == 0x502); gl_end_list(); gl_end_list(); CHECK(gl_get_error() == 0x502);
    // Vertices as they were when the list was made
    vertices = native_alloc(4096);
    vertex(0, 200, 0, 0xff0000ff); vertex(1, 200, 20, 0xff0000ff); vertex(2, 220, 20, 0xff0000ff); vertex(3, 220, 0, 0xff0000ff);
    arrays_on(128);
    gl_new_list(30, 0x1300); gl_draw_arrays(7, 0, 4); gl_end_list();
    mem_clear(vertices, 128);
    memset(&gl_arrays, 0, sizeof gl_arrays);
    CALL(G_CALL_LIST, 30); SEE(210, 10, 0xf800);
    for (int i = 0; i < 1000; ++i) { uint32_t k = gl_gen_lists(2000); CHECK(k); gl_new_list(k + 7, 0x1300); box(0, 0, 1, 1); gl_end_list(); gl_delete_lists(k, 2000); }     // names come back
}
static void near_plane(void) {                      // a floor that begins behind the eye
    begin();
    CALL(G_MATRIX_MODE, 0x1701); CALL(G_PERSPECTIVE, w(90), w(4.0f / 3), w(0.05f), w(256)); CALL(G_MATRIX_MODE, 0x1700);
    CALL(G_ENABLE, 0xb71);
    color(0, 1, 0, 1);
    gl_begin(7); gl_vertex(-100, -1, 100); gl_vertex(100, -1, 100); gl_vertex(100, -1, -100); gl_vertex(-100, -1, -100); gl_end();
    SEE(320, 479, 0x07e0); SEE(320, 250, 0x07e0); SEE(320, 235, 0); SEE(5, 470, 0x07e0);
    color(1, 0, 0, 1);
    gl_begin(4); gl_vertex(-1, -1, 5); gl_vertex(1, -1, 5); gl_vertex(0, 1, 5); gl_end();        // behind it
    gl_begin(7); gl_vertex(0, 0, 0); gl_vertex(0, 0, 0); gl_vertex(0, 0, 0); gl_vertex(0, 0, 0); gl_end();
    gl_begin(7); gl_vertex(-9000, 5000, -1); gl_vertex(9000, 5000, -1); gl_vertex(9000, 9000, -1); gl_vertex(-9000, 9000, -1); gl_end();
    gl_begin(4); gl_vertex(-1e30f, 0, -1); gl_vertex(1e30f, 0, -1); gl_vertex(0, NAN, -1); gl_end();
    SEE(320, 240 + 60, 0x07e0);
    // A large textured wall seen at a flat angle, 0.06 to 200 away: more than one record can hold
    uint32_t t = gl_gen_texture(), row[4] = {0xff0000ff, 0xffff0000, 0xff0000ff, 0xffff0000};
    CALL(G_BIND_TEXTURE, 0xde1, t); CHECK(gpu_texture_size((int)t, 4, 1)); gpu_texture_put((int)t, 0, 0, 4, row);
    CALL(G_ENABLE, 0xde1); color(1, 1, 1, 1);
    gl_begin(7); gl_coord(0, 0); gl_vertex(0.05f, -50, -0.06f); gl_coord(100, 0); gl_vertex(0.05f, -50, -200); gl_coord(100, 1); gl_vertex(0.05f, 50, -200); gl_coord(0, 1); gl_vertex(0.05f, 50, -0.06f); gl_end();
    gpu_flush();
    int changes = 0;
    uint16_t last = 0;
    for (int x = 321; x < 500; ++x) { uint16_t p = at(x, 240); if (p != last) ++changes; last = p; if (x > 330) CHECK(p == 0xf800 || p == 0x001f); }
    CHECK(changes > 4);
    CHECK(!gl_get_error() && !gpu_stats.dropped);
}
static void gradient(void) {                        // from half see-through to nothing, as below the title
    begin(); flat_view();
    CALL(G_CLEAR_COLOR, w(1), w(1), w(1), w(0)); CALL(G_CLEAR, 0x4000);
    CALL(G_ENABLE, 0xbe2); CALL(G_BLEND_FUNC, 0x302, 0x303);
    gl_begin(7); color(0, 0, 0, 0.5f); gl_vertex(110, 0, 0); gl_vertex(10, 0, 0); color(0, 0, 0, 0); gl_vertex(10, 160, 0); gl_vertex(110, 160, 0); gl_end();
    for (int y = 0; y < 170; ++y) { int v = at(50, y) & 31, want = y < 160 ? 31 - (int)(15.5f * (1 - ((float)y + 0.5f) / 160) + 0.5f) : 31; CHECK(abs(v - want) <= 1); CHECK((at(12, y) & 31) == v); }
    uint32_t before = gpu_stats.polygons;           // in color, seen from the front: red fades out, and the depth keeps its place
    CALL(G_ENABLE, 0xb71); CALL(G_DEPTH_FUNC, 0x201); CALL(G_CLEAR, 0x100);
    gl_begin(7); color(1, 0, 0, 1); gl_vertex(310, 0, 0); gl_vertex(210, 0, 0); color(1, 0, 0, 0); gl_vertex(210, 160, 0); gl_vertex(310, 160, 0); gl_end();
    for (int y = 0; y < 160; ++y) { int v = at(250, y), want = (int)(31 * ((float)y + 0.5f) / 160 + 0.5f); CHECK(v >> 11 >= 30 && abs((v & 31) - want) <= 1); }
    CHECK(gpu_stats.polygons - before == 2);
    color(0, 1, 0, 1); box(250, 40, 10, 10); SEE(255, 45, at(245, 45));     // at the same depth: hidden by it
    CALL(G_DISABLE, 0xb71);
    CALL(G_ENABLE, 0xbc0); CALL(G_ALPHA_FUNC, 0x204, w(0.1f));
    color(0, 0, 0, 0.09f); box(200, 0, 10, 10); SEE(205, 5, 0xffff);       // less than the alpha test lets pass
    color(0, 0, 0, 0.5f); box(200, 0, 10, 10); SEE(205, 5, 0x8410);
}
static void small_buffer(void) {
    begin(); flat_view();
    vertices = native_alloc(1 << 12);
    for (int i = 0; i < 8; ++i) vertex(i, (float)(i & 2 ? 20 : 0), (float)((i + 1) & 2 ? 20 : 0), ~0u);
    arrays_on(7 * 32);
    gl_draw_arrays(7, 0, 8);
    const char *why = gl_problem();
    CHECK(why && strstr(why, "7 vertices") && !gl_problem());
    SEE(10, 10, 0);
    gl_draw_arrays(7, 0, 4); SEE(10, 10, 0xffff); CHECK(!gl_problem());
    CALL(G_BIND_TEXTURE, 0xde1, gl_gen_texture());
    gl_tex_image(0xde1, 0, 16, 16, 0, 0x1908, 0x1401, vertices, 1023);
    why = gl_problem(); CHECK(why && strstr(why, "1023") && strstr(why, "1024") && !gpu_texture_width(1));
    gl_tex_image(0xde1, 0, 16, 16, 0, 0x1908, 0x1401, vertices, 1024); CHECK(!gl_problem() && gpu_texture_width(1) == 16);
    gl_tex_sub_image(0xde1, 0, 9, 0, 8, 8, 0x1908, 0x1401, vertices, 1024); CHECK(gl_get_error() == 0x501);
    gl_tex_image(0xde1, 0, 15, 16, 0, 0x1908, 0x1401, vertices, 1024); CHECK(gl_get_error() == 0x501);
    gl_read_pixels(0, 470, 3, 3, 0x1907, 0x1401, vertices, 32); CHECK(gl_problem());
    gl_read_pixels(0, 470, 3, 3, 0x1907, 0x1401, vertices, 33); CHECK(!gl_problem() && mem_r8(vertices) == 255);        // rows of 12 bytes
    gl_draw_arrays(7, 0, -1); CHECK(gl_get_error() == 0x501);
}
static void strange(void) {                         // numbers that are none, or too large: never a record that the GPU refuses
    begin(); flat_view();
    uint32_t t = gl_gen_texture(), row[2] = {0xff0000ff, 0xffff0000};
    CALL(G_BIND_TEXTURE, 0xde1, t); CHECK(gpu_texture_size((int)t, 2, 1)); gpu_texture_put((int)t, 0, 0, 2, row);
    static const float odd[] = {NAN, INFINITY, -INFINITY, 3e38f, -3e38f, 1e38f, 1e12f, -1e9f, 1e-40f};
    for (int with = 0; with < 2; ++with) {
        if (with) CALL(G_ENABLE, 0xde1);
        for (int k = 0; k < 9; ++k) for (int place = 0; place < 5; ++place) for (int corner = 0; corner < 4; ++corner) {
            gl_begin(corner & 1 ? 7 : 4);
            for (int i = 0; i < 4; ++i) {
                float v[5] = {i & 2 ? 200 : 100, (i + 1) & 2 ? 200 : 100, 0, (float)(i >> 1), (float)((i + 1) >> 1 & 1)};
                if (i == corner) v[place] = odd[k];
                gl_coord(v[3], v[4]); gl_vertex(v[0], v[1], v[2]);
            }
            gl_end();
        }
        gpu_flush();
    }
    CALL(G_DISABLE, 0xde1); color(0, 1, 0, 1); box(10, 10, 5, 5); SEE(12, 12, 0x07e0);
}
static void inner_lists(void) {                     // a list goes on behind the lists that it calls, 60 deep
    begin(); flat_view();
    for (uint32_t i = 1; i <= 60; ++i) { gl_new_list(i, 0x1300); if (i > 1) { CALL(G_CALL_LIST, i - 1); CALL(G_CALL_LIST, 900); } CALL(G_TRANSLATE, w(1), w(0), w(0)); gl_end_list(); }
    CALL(G_CALL_LIST, 60);
    float m[16];
    gl_get_floats(0xba6, m); CHECK(m[12] == 60);
}
const Test tests[] = {{"strange", strange, 0, NULL}, {"inner_lists", inner_lists, 0, NULL}, {"matrices", matrices, 0, NULL}, {"stack", stack, 0, NULL}, {"arrays", arrays, 0, NULL}, {"lists", lists, 0, NULL}, {"near_plane", near_plane, 0, NULL}, {"gradient", gradient, 0, NULL}, {"small_buffer", small_buffer, 0, NULL}};
const int test_count = sizeof tests / sizeof *tests;
