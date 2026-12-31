#include "pointer.h"
#include "../gpu.h"
#include "../input.h"
#include "../plat.h"
#include "plat_board.h"

enum { WIDTH = 12, HEIGHT = 19, ROW = SCREEN_W * 2, PICTURE = ROW * SCREEN_H, IMAGE = WIDTH * 2 };
static const char arrow[HEIGHT][WIDTH + 1] = {
    "#           ", "##          ", "#.#         ", "#..#        ", "#...#       ", "#....#      ", "#.....#     ", "#......#    ", "#.......#   ", "#........#  ",
    "#.........# ", "#......#####", "#...#..#    ", "#..##..#    ", "#.#  #..#   ", "##   #..#   ", "#     #..#  ", "      #..#  ", "       ##   ",
};
typedef uint16_t Pixels[HEIGHT][WIDTH];
static struct { bool there; int32_t x, y; Pixels under; } on[2];       // the arrow on each of the two pictures

static int32_t part(int32_t at, int32_t size, int32_t end) { return end - at < size ? end - at : size; }       // of the arrow that is on the screen
static void put(uint32_t picture, Pixels pixels) {
    static uint32_t fences;
    int32_t x = on[picture].x, y = on[picture].y;
    uint32_t fence = ++fences, a[14] = {1, 0, picture, 0, 0, (uint32_t)x, (uint32_t)y, (uint32_t)part(x, WIDTH, SCREEN_W), (uint32_t)part(y, HEIGHT, SCREEN_H), GPU_SPARE, WIDTH, HEIGHT, IMAGE, 0};
    plat_gpu(GPU_FENCE, &fence, 1);                 // the last copy has read the image
    plat_gpu_write(GPU_SPARE, pixels, sizeof(Pixels));
    plat_gpu(GPU_COPY, a, 14);
}
static bool wanted(void) { return !input_held() && board_mouse_there(); }

void pointer_undo(uint32_t picture) {
    if (on[picture].there) put(picture, on[picture].under);
    on[picture].there = false;
}
void pointer_draw(uint32_t picture) {
    Pixels image;
    if (!wanted()) return;
    int32_t x = input_mouse(0), y = SCREEN_H - 1 - input_mouse(1), width = part(x, WIDTH, SCREEN_W), height = part(y, HEIGHT, SCREEN_H);
    on[picture].there = true;
    on[picture].x = x;
    on[picture].y = y;
    for (int32_t i = 0; i < height; ++i) plat_gpu_read(picture * PICTURE + (uint32_t)((y + i) * ROW + x * 2), on[picture].under[i], (uint32_t)width * 2);
    for (int i = 0; i < HEIGHT; ++i) for (int k = 0; k < WIDTH; ++k) image[i][k] = arrow[i][k] == ' ' ? on[picture].under[i][k] : arrow[i][k] == '#' ? 0 : 0xffff;
    put(picture, image);
}
bool pointer_moved(uint32_t shown) { return wanted() && !(on[shown].there && on[shown].x == input_mouse(0) && on[shown].y == SCREEN_H - 1 - input_mouse(1)); }
void pointer_move(uint32_t shown, uint32_t hidden) {
    uint32_t all[14] = {0, shown, hidden, 0, 0, 0, 0, SCREEN_W, SCREEN_H};
    plat_gpu(GPU_COPY, all, 14);
    on[hidden] = on[shown];
    pointer_undo(hidden);
    pointer_draw(hidden);
}
void pointer_lost(void) { on[0].there = on[1].there = false; }
