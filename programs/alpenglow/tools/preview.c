/* PC preview of the ALPENGLOW renderer: writes the frame as a PPM.
 *   gcc -O2 -funsigned-char -fno-strict-aliasing tools/preview.c -o preview -lm
 *   ./preview out.ppm [asset folder]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HOT static
#define HOTDATA static
#define INLINE static inline
#include "../alpenglow_render.tch"

static unsigned short img[AG_W * AG_H];
void ag_send_part(int x, const unsigned short *pixels, int part) {
    if (part == 0)
        for (int y = 0; y < AG_H; ++y) memcpy(img + y * AG_W + x, pixels + y * AG_STRIP, AG_STRIP * 2);
}
int ag_send_end(int x) { (void)x; return 0; }

static void load(const char *dir, const char *name, void *to, size_t n) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f || fread(to, 1, n, f) != n) { perror(p); exit(1); }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *dir = argc > 2 ? argv[2] : ".";
    load(dir, "terrain_near.bin", agNear, sizeof agNear);
    load(dir, "terrain_far.bin", agFar, sizeof agFar);
    load(dir, "noise.bin", agNoise, sizeof agNoise);
    load(dir, "blue.bin", agBlue, sizeof agBlue);
    agHurry = getenv("HURRY") != 0;     /* what the board draws when it runs late */
    ag_render();
    FILE *f = fopen(argv[1], "wb");
    fprintf(f, "P6 %d %d 255\n", AG_W, AG_H);
    for (int i = 0; i < AG_W * AG_H; ++i) {
        int v = img[i];
        fputc((v >> 11) * 255 / 31, f);
        fputc(((v >> 5) & 63) * 255 / 63, f);
        fputc((v & 31) * 255 / 31, f);
    }
    fclose(f);
    return 0;
}
