#include "check.h"
#include "../../src/gpu.h"

extern const char *plat_screen;
static uint16_t at(uint32_t x, uint32_t y) {        // on the screen being drawn
    uint16_t v;
    CHECK(plat_gpu_read((uint32_t)plat_gpu(GPU_BACK, NULL, 0) * 0x96000 + y * 1280 + x * 2, &v, 2) >= 0);
    return v;
}
static void helper(void) {
    plat_screen = "-";
    uint8_t out[1000], back[1000];
    for (int i = 0; i < 1000; ++i) out[i] = (uint8_t)(i * 7);
    CHECK(!plat_gpu_write(0x280004, out, 956) && !plat_gpu_write(0x280004 + 956, out + 956, 44));
    CHECK(!plat_gpu_read(0x280004, back, 500) && !plat_gpu_read(0x280004 + 500, back + 500, 500));
    CHECK(!memcmp(out, back, 1000));
    uint32_t zero[200] = {0}, where = 0x281000, pass[8] = {0x3153504e, (uint32_t)plat_gpu(GPU_BACK, NULL, 0), 3, 0x07e0, 0xffffff, 0x282000, 300, 0};
    for (int i = 0; i < 3; ++i) plat_gpu_write(0x282000 + 800 * (uint32_t)i, zero, 800);
    plat_gpu_write(where, pass, sizeof pass);
    CHECK(!plat_gpu(GPU_PASS, &where, 1));
    CHECK(at(0, 0) == 0x07e0 && at(639, 0) == 0x07e0 && at(0, 479) == 0x07e0 && at(320, 240) == 0x07e0);
}

static const int16_t ALL[4] = {0, 0, SCREEN_W, SCREEN_H};
static const GpuState PLAIN = {.color_write = true, .clip = {0, 0, SCREEN_W, SCREEN_H}, .opacity = 16, .repeat_s = true, .repeat_t = true};
static void begin(void) {
    plat_screen = "-";
    config = (VmConfig){.frames = 64, .fast_frames = 8, .nursery_pages = 2, .heap_max = 8u << 20, .swap_path = "test-gpu.swap"};
    mem_start(&config);
    gpu_clear(true, true, 0, 1, ALL);
}
static void square(const GpuState *s, float x, float y, float side, float z, uint32_t rgb) {
    GpuCorner c[4] = {{x, y, z, 1, 0, 0, rgb}, {x, y + side, z, 1, 0, 1, rgb}, {x + side, y + side, z, 1, 1, 1, rgb}, {x + side, y, z, 1, 1, 0, rgb}};
    gpu_polygon(s, c, 4);
}
static bool near(uint16_t p, int r, int g, int b, int by) {      // of 31, 63, 31
    return abs((p >> 11) - r) <= by && abs((p >> 5 & 63) - g) <= 2 * by && abs((p & 31) - b) <= by;
}
#define SEE(x, y, r, g, b, by) do { uint16_t p_ = at(x, y); if (!near(p_, r, g, b, by)) { printf("line %d: at %d, %d: %04x\n", __LINE__, x, y, p_); exit(1); } } while (0)

static void triangle(void) {
    begin();
    GpuCorner c[3] = {{100, 100, 0, 1, 0, 0, 0x0000ff}, {100, 300, 0, 1, 0, 0, 0x00ff00}, {300, 100, 0, 1, 0, 0, 0xff0000}};
    gpu_polygon(&PLAIN, c, 3);
    gpu_flush();
    SEE(101, 101, 31, 0, 0, 1); SEE(101, 297, 0, 62, 0, 1); SEE(297, 101, 0, 0, 30, 1); SEE(99, 101, 0, 0, 0, 0); SEE(210, 210, 0, 0, 0, 0);
    SEE(166, 166, 10, 21, 10, 1);
}
static uint32_t texel(int x, int y) { return 0xff000000 | (uint32_t)(x * 80) | (uint32_t)(y * 80) << 8 | 0x400000; }
static void picture(int n, int side, uint32_t (*f)(int, int)) {
    uint32_t row[64];
    CHECK(gpu_texture_size(n, (uint32_t)side, (uint32_t)side));
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; x += 64) {
        int k = side - x < 64 ? side - x : 64;
        for (int i = 0; i < k; ++i) row[i] = f(x + i, y);
        gpu_texture_put(n, (uint32_t)x, (uint32_t)y, (uint32_t)k, row);
    }
    gpu_texture_changed(n, 0, 0, (uint32_t)side, (uint32_t)side);
}
static void textured(void) {
    begin();
    picture(1, 4, texel);
    CHECK(gpu_texture_use(1, 25) == 255);
    GpuState s = PLAIN;
    s.texture = 1;
    square(&s, 10, 20, 64, 0, 0xffffff);
    square(&s, 100, 20, 4, 0, 0x808080);
    gpu_flush();
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
        SEE(10 + x * 16, 20 + y * 16, x * 80 * 31 / 255, y * 80 * 63 / 255, 8, 1);
        SEE(10 + x * 16 + 15, 20 + y * 16 + 15, x * 80 * 31 / 255, y * 80 * 63 / 255, 8, 1);
        SEE(100 + x, 20 + y, x * 40 * 31 / 255, y * 40 * 63 / 255, 4, 1);
    }
    uint32_t red = 0xff0000ff;                      // one texel changes: what was given before keeps the old one
    square(&s, 200, 20, 4, 0, 0xffffff);
    gpu_texture_put(1, 1, 0, 1, &red);
    gpu_texture_changed(1, 1, 0, 1, 1);
    square(&s, 210, 20, 4, 0, 0xffffff);
    gpu_flush();
    SEE(201, 20, 9, 0, 8, 1); SEE(211, 20, 31, 0, 0, 0); SEE(210, 20, 0, 0, 8, 1); SEE(212, 20, 19, 0, 8, 1);
    picture(2, 1, texel);                           // one texel
    CHECK(gpu_texture_use(2, 25) == 255);
    s.texture = 2;
    square(&s, 300, 20, 8, 0, 0xffffff);
    GpuCorner far[4] = {{0, 200, 0, 1, 0, 0, 0xffffff}, {0, 400, 0, 1, 0, 200000, 0xffffff}, {600, 400, 0, 0.001f, 1, 1, 0xffffff}, {600, 200, 0, 0.001f, 1, 0, 0xffffff}};
    s.texture = 1;
    gpu_polygon(&s, far, 4);                        // too much for one record
    gpu_flush();
    SEE(304, 24, 0, 0, 8, 1);
    CHECK(gpu_stats.polygons == 6);
}
static uint32_t holes(int x, int y) { return (x + y) & 1 ? 0xff00ff00 : 0x100000ff; }
static void keyed(void) {
    begin();
    gpu_clear(true, false, 0xff0000, 1, ALL);
    picture(1, 4, holes);
    GpuState s = PLAIN;
    s.texture = 1;
    CHECK(gpu_texture_use(1, 25) == 255);
    square(&s, 0, 0, 4, 0, 0xffffff);
    CHECK(gpu_texture_use(1, -1) == 136);           // no holes now: the colors below them show
    square(&s, 8, 0, 4, 0, 0xffffff);
    CHECK(gpu_texture_use(1, 15) == 136);
    square(&s, 16, 0, 4, 0, 0xffffff);
    gpu_flush();
    for (int k = 0; k < 3; ++k) { SEE(k * 8 + 1, 0, 0, 63, 0, 0); if (k) SEE(k * 8, 0, 31, 0, 0, 0); else SEE(0, 0, 0, 0, 31, 0); }
}
static void blended(void) {
    begin();
    GpuState s = PLAIN;
    s.blend = BLEND_OPACITY; s.opacity = 8;
    square(&s, 0, 0, 40, 0, 0xffffff);
    s.opacity = 0; square(&s, 50, 0, 40, 0, 0xffffff);
    gpu_flush();                                    // over an earlier pass too
    s.blend = BLEND_ADD; s.opacity = 16; square(&s, 0, 0, 20, 0, 0x808080);
    s.blend = BLEND_DARKEN; square(&s, 20, 20, 20, 0, 0x808080);
    gpu_flush();
    SEE(30, 10, 16, 32, 16, 1); SEE(60, 10, 0, 0, 0, 0); SEE(10, 10, 31, 63, 31, 1); SEE(30, 30, 8, 16, 8, 1);
}
static void depth(void) {
    begin();
    GpuState s = PLAIN;
    s.depth_test = s.depth_write = true; s.depth_function = 1;
    square(&s, 0, 0, 40, 0.5f, 0x0000ff);
    square(&s, 20, 0, 40, 0.75f, 0x00ff00);
    gpu_flush();
    square(&s, 0, 20, 40, 0.25f, 0xff0000);
    square(&s, 0, 0, 40, 0.5f, 0x00ffff);           // equally far: drawn
    int16_t part[4] = {0, 0, 10, 10};
    gpu_clear(false, true, 0, 1, part);
    square(&s, 0, 0, 40, 0.9f, 0xffffff);
    gpu_flush();
    SEE(5, 5, 31, 63, 31, 0); SEE(15, 5, 31, 63, 0, 0); SEE(45, 5, 0, 63, 0, 0); SEE(5, 30, 0, 0, 31, 0); SEE(50, 30, 0, 63, 0, 0);
}
static void many(void) {
    begin();
    picture(1, 4, texel);
    CHECK(gpu_texture_use(1, 25));
    GpuState s = PLAIN;
    for (int i = 0; i < 9000; ++i) {
        s.texture = i & 1;
        square(&s, (float)(i % 100 * 6), (float)(i / 100 * 5), 4, 0, 0xff | (uint32_t)(i % 100) << 8 | (uint32_t)(i / 100) << 17);
    }
    s.texture = 0; s.blend = BLEND_OPACITY; s.opacity = 8;
    for (int i = 0; i < 300; ++i) square(&s, 0, 0, 480, 0, 0);
    s.clip[0] = 600; s.blend = 0;
    square(&s, 500, 0, 200, 0, 0xffffff);
    gpu_flush();
    SEE(10, 10, 0, 0, 0, 0); SEE(599, 100, 0, 0, 0, 0); SEE(600, 100, 31, 63, 31, 0);
    CHECK(gpu_stats.passes > 1 && !gpu_stats.dropped);
    gpu_clear(true, true, 0, 1, ALL);
    s = PLAIN;
    for (int i = 0; i < 9000; ++i) square(&s, (float)(i % 100 * 6), (float)(i / 100 * 5), 4, 0, 0xff | (uint32_t)(i % 100) << 9 | (uint32_t)(i / 100) << 18);
    gpu_flush();
    for (int i = 0; i < 9000; i += 37) SEE(i % 100 * 6 + 3, i / 100 * 5 + 3, 31, i % 100 * 2 * 63 / 255, i / 100 % 64 * 4 * 31 / 255, 1);
}
static uint32_t plain(int x, int y) { (void)x; (void)y; return 0xff3264c8; }
static void fog(void) {                             // (texture * corner + fog * amount) / 255
    begin();
    picture(1, 4, plain);
    GpuState s = PLAIN;
    s.texture = 1;
    s.fog = 1u << 24 | 0xff80c0;                    // red c0, green 80, blue ff
    CHECK(gpu_texture_use(1, 25) == 255);
    square(&s, 0, 0, 20, 0, 0xffffff);
    square(&s, 40, 0, 20, 0, 0x807f7f7f);
    square(&s, 80, 0, 20, 0, 0xff000000);
    s.blend = BLEND_OPACITY; s.opacity = 8;
    square(&s, 120, 0, 20, 0, 0x807f7f7f);
    s.blend = 0; s.clip[0] = 170;
    square(&s, 160, 0, 20, 0, 0xff000000);
    s.clip[0] = 0;
    GpuCorner c[4] = {{200, 0, 0, 1, 0, 0, 0xffffff}, {200, 20, 0, 1, 0, 1, 0xffffff}, {300, 20, 0, 1, 1, 1, 0xff000000}, {300, 0, 0, 1, 1, 0, 0xff000000}};
    gpu_polygon(&s, c, 4);
    c[0].x = c[1].x = 320; c[2].x = c[3].x = 420; c[2].w_inverse = c[3].w_inverse = 0.001f;         // cut in halves until each fits a record
    c[0].rgb = c[1].rgb = 0xff000000;
    gpu_polygon(&s, c, 4);
    gpu_flush();
    SEE(10, 10, 24, 25, 6, 1); SEE(50, 10, 24, 28, 19, 1); SEE(90, 10, 23, 32, 31, 1); SEE(130, 10, 12, 14, 9, 1); SEE(165, 10, 0, 0, 0, 0); SEE(175, 10, 23, 32, 31, 1);
    SEE(202, 10, 24, 25, 6, 1); SEE(250, 10, 24, 28, 19, 1); SEE(297, 10, 23, 32, 30, 1); SEE(322, 10, 23, 32, 31, 1); SEE(370, 10, 23, 32, 31, 1); SEE(415, 10, 23, 32, 31, 1);
}
static void negative(void) {                        // plain, inverted and plain again in one picture
    begin();
    picture(1, 4, plain);
    GpuState s = PLAIN;
    s.texture = 1;
    for (int i = 0; i < 3; ++i) { s.negative = i == 1; CHECK(gpu_texture_use(1, 25) == 255); square(&s, (float)(i * 40), 0, 20, 0, 0xffffff); }
    gpu_flush();
    SEE(10, 10, 24, 25, 6, 1); SEE(50, 10, 7, 38, 25, 1); SEE(90, 10, 24, 25, 6, 1);
}
static int now;
static uint32_t numbered(int x, int y) { return 0xff000000 | (uint32_t)(now * 4) | (uint32_t)(x / 2) << 8 | (uint32_t)(y / 2) << 16; }
static void evict(void) {
    begin();
    for (now = 1; now <= 60; ++now) picture(now, 256, numbered);
    GpuState s = PLAIN;
    for (int turn = 0; turn < 2; ++turn) {
        gpu_clear(true, true, 0, 1, ALL);
        for (now = 1; now <= 60; ++now) { s.texture = now; CHECK(gpu_texture_use(now, 25) == 255); square(&s, (float)(now % 10 * 40), (float)(now / 10 * 40), 32, 0, 0xffffff); }
        gpu_flush();
        for (now = 1; now <= 60; ++now) SEE(now % 10 * 40 + 24, now / 10 * 40 + 8, now * 4 * 31 / 255, 98 * 63 / 255, 34 * 31 / 255, 1);
    }
    CHECK(gpu_stats.evictions > 60);
    gpu_lost();
    s.texture = 7; CHECK(gpu_texture_use(7, 25) == 255); square(&s, 0, 400, 32, 0, 0xffffff);
    gpu_flush();
    SEE(24, 408, 3, 24, 4, 1);
    for (now = 1; now <= 60; ++now) gpu_texture_delete(now);
    CHECK(!gpu_texture_width(7));
}
static void copied(void) {                          // the screen's lowest row becomes the texture's first
    begin();
    GpuState s = PLAIN;
    square(&s, 0, 224, 256, 0, 0x0000ff);
    square(&s, 0, 224, 64, 0, 0x00ff00);
    CHECK(gpu_texture_size(1, 256, 256) && gpu_texture_size(3, 8, 8));
    gpu_texture_from_screen(1, 0, 0, 0, 479, 256, 256);
    gpu_texture_from_screen(3, 1, 1, 62, 288, 5, 3);
    gpu_clear(true, true, 0, 1, ALL);
    s.texture = 1; gpu_texture_use(1, 25);
    square(&s, 300, 100, 128, 0, 0xffffff);
    s.texture = 3; gpu_texture_use(3, -1);
    square(&s, 0, 0, 8, 0, 0xffffff);
    gpu_flush();
    SEE(310, 110, 31, 0, 0, 0); SEE(310, 220, 0, 63, 0, 0); SEE(420, 220, 31, 0, 0, 0);
    SEE(0, 0, 0, 0, 0, 0); SEE(1, 1, 31, 0, 0, 0); SEE(1, 2, 0, 63, 0, 0); SEE(3, 2, 31, 0, 0, 0); SEE(6, 2, 0, 0, 0, 0); SEE(1, 4, 0, 0, 0, 0);
    uint32_t back[2];
    gpu_texture_get(1, 63, 255, 2, back);           // and stays right when it leaves graphics memory
    CHECK(back[0] == 0xff00ff00 && back[1] == 0xff0000ff);
    Ref to = native_alloc(64);
    gpu_read(63 + 300, 227, 2, 2, to, 8);
    uint8_t rgb[14];
    mem_read(to, rgb, 14);
    CHECK(rgb[0] == 255 && rgb[1] == 0 && rgb[2] == 0 && rgb[8] == 255);
}
static int step, lose_at;                           // another program takes the screen at this step of a frame
static void next(void) { if (step++ == lose_at) plat_gpu(GPU_LOSE, NULL, 0); }
static void scene(uint32_t *sum) {
    GpuState s = PLAIN;
    step = 0;
    next();
    gpu_clear(true, true, 0x402000, 1, ALL);
    next();
    s.texture = 1; gpu_texture_use(1, 25);
    next();
    square(&s, 0, 224, 256, 0.5f, 0xffffff);
    next();
    gpu_texture_from_screen(3, 0, 0, 0, 479, 256, 256);
    next();
    gpu_texture_from_screen(4, 1, 1, 62, 288, 5, 3);
    next();
    s.texture = 2; gpu_texture_use(2, 25);
    square(&s, 300, 0, 100, 0.5f, 0xffffff);
    next();
    s.texture = 3; gpu_texture_use(3, -1);
    square(&s, 300, 100, 128, 0, 0xffffff);
    next();
    s.texture = 4; gpu_texture_use(4, -1);
    square(&s, 500, 100, 8, 0, 0xffffff);
    next();
    gpu_flush();
    next();
    s.texture = 0; s.blend = BLEND_OPACITY; s.opacity = 8;
    square(&s, 200, 50, 200, 0, 0x0080ff);
    next();
    if (sum) {
        gpu_flush();
        *sum = 0;
        for (uint32_t y = 0; y < 480; y += 3) for (uint32_t x = 0; x < 640; x += 256) {
            uint16_t row[256];
            CHECK(plat_gpu_read((uint32_t)plat_gpu(GPU_BACK, NULL, 0) * 0x96000 + (y * 640 + x) * 2, row, x < 512 ? 512 : 256) >= 0);
            for (uint32_t i = 0; i < (x < 512 ? 256 : 128); ++i) *sum = *sum * 31 + row[i];
        }
    }
    gpu_present();
}
static void lost(void) {
    begin();
    gpu_open();
    picture(1, 64, texel); picture(2, 16, holes);
    CHECK(gpu_texture_size(3, 256, 256) && gpu_texture_size(4, 8, 8));
    uint32_t want, sum;
    lose_at = -1;
    scene(NULL);
    scene(&want);
    int steps = step;
    CHECK(steps == 11);
    for (int i = 0; i < steps; ++i) {
        lose_at = i;
        scene(NULL);
        lose_at = -1;
        scene(NULL);
        scene(&sum);
        if (sum != want) { printf("lost at step %d: another picture\n", i); exit(1); }
    }
    plat_gpu(GPU_LOSE, NULL, 0);                    // between two pictures: the next one is right, and shown
    CHECK(plat_window_dirty() && !plat_window_dirty());
    scene(&sum);
    CHECK(sum == want);
    plat_gpu(GPU_LOSE, NULL, 0);                    // and if it is empty, black
    gpu_present();
    uint16_t v = 1;
    CHECK(plat_gpu_read((uint32_t)(plat_gpu(GPU_BACK, NULL, 0) ^ 1) * 0x96000 + 5 * 1280 + 10, &v, 2) >= 0 && !v);
    gpu_clear(true, true, 0xffffff, 1, ALL);
    gpu_flush();
    plat_gpu(GPU_LOSE, NULL, 0);                    // the program asks for the screen, but its picture is gone
    Ref to = native_alloc(64);
    gpu_read(0, 0, 4, 1, to, 16);
    CHECK(!mem_r32(to));
    gpu_present();
    uint32_t back[2];                               // a copy of the screen that was only in graphics memory is as before
    gpu_texture_get(4, 1, 1, 1, back);
    CHECK(gpu_texture_width(4) == 8);
}
const Test tests[] = {{"lost", lost, 0, NULL}, {"helper", helper, 0, NULL}, {"triangle", triangle, 0, NULL}, {"textured", textured, 0, NULL}, {"keyed", keyed, 0, NULL}, {"blended", blended, 0, NULL}, {"depth", depth, 0, NULL},
                      {"many", many, 0, NULL}, {"fog", fog, 0, NULL}, {"negative", negative, 0, NULL}, {"evict", evict, 0, NULL}, {"copied", copied, 0, NULL}};
const int test_count = sizeof tests / sizeof *tests;
