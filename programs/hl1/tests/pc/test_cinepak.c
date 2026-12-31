// Unpacks a film of introconv.py: its frames one after the other, 16 bits a pixel.
#include "check.h"
#include "../../src/core/cinepak.h"
#include <string.h>

int main(int argc, char **argv) {
    static uint8_t data[4 << 20];
    static uint16_t picture[256][512], before[256][512];
    static Cinepak codes;
    CHECK(argc == 3);
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    CHECK(in && out);
    size_t bytes = fread(data, 1, sizeof data, in), at = 16;
    int width = data[4] | data[5] << 8, height = data[6] | data[7] << 8, first, last;
    while (at < bytes) {
        uint32_t size = cinepak_size(data + at);
        memcpy(before, picture, sizeof picture);
        CHECK_EQ(cinepak_frame(&codes, data + at, size, &picture[0][0], width, height, 512, &first, &last), 0);
        for (int y = 0; y < height; ++y) {
            if (y < first || y >= last) CHECK(!memcmp(before[y], picture[y], sizeof picture[y]));
            fwrite(picture[y], 2, (size_t)width, out);
        }
        at += size;
    }
    CHECK_EQ(at, bytes);
    // Damaged data is refused, whatever is in it, without a write outside the picture.
    static struct { uint16_t before[512], picture[256][512], after[512]; } guarded;
    uint32_t chance = 1;
    for (int tries = 0; tries < 3000; ++tries) {
        static uint8_t bad[1 << 16];
        uint32_t size = cinepak_size(data + 16);
        CHECK(size <= sizeof bad);
        memcpy(bad, data + 16, size);
        for (int i = 0; i < 1 + tries % 40; ++i) { chance = chance * 1664525 + 1013904223; bad[4 + (chance >> 8) % (tries & 1 ? 60 : size - 4)] = (uint8_t)(chance >> 24); }
        cinepak_frame(&codes, bad, size, &guarded.picture[0][0], width, height, 512, &first, &last);
    }
    for (int i = 0; i < 512; ++i) CHECK(!guarded.before[i] && !guarded.after[i]);
    fclose(out);
    return 0;
}
