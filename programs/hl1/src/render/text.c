#include "text.h"
#include "../platform/plat.h"
#include "font_data.h"

enum { TABLE = 0x7f3000, PASS = TABLE + 2400, GLYPH_BYTES = 16 * 16 * 2 };

int text_upload(void) {
    uint16_t glyph[256];
    for (int c = 0; c < 95; ++c) {
        for (int i = 0; i < 256; ++i) glyph[i] = font_rows[c][i >> 4] >> (15 - (i & 15)) & 1 ? 0xffff : 0;
        if (plat_upload(TEXT_FONT + c * GLYPH_BYTES, glyph, GLYPH_BYTES)) return -1;
    }
    return 0;
}

void text_draw(int target, int column, int row, const char *text) {
    for (; *text && column < TEXT_COLUMNS; ++text, ++column) {
        unsigned c = (unsigned char)*text;
        if (c < 32 || c > 126) c = '?';
        uint32_t a[14] = {1, 0, target, 0, 0, column * 16, row * 16, 16, 16,
                          TEXT_FONT + (c - 32) * GLYPH_BYTES, 16, 16, 32, 0};
        plat_gpu(GPU_COPY, a, 14);
    }
}

int text_screen(const char *const *lines, int count) {
    int target = plat_gpu(GPU_BACK, 0, 0);
    if (target < 0) return -1;
    static const uint32_t empty[600];
    uint32_t pass[8] = {0x3153504e, target, 3, 0, 0xffffff, TABLE, 300, 0}, at = PASS;
    if (plat_upload(TABLE, empty, sizeof empty) || plat_upload(PASS, pass, sizeof pass) ||
        plat_gpu(GPU_PASS, &at, 1) < 0) return -1;
    for (int i = 0; i < count; ++i) text_draw(target, 1, 1 + i, lines[i]);
    uint32_t swap[2] = {target, 0x68316c31};
    return plat_gpu(GPU_PRESENT, swap, 2) < 0 ? -1 : 0;
}

char *text_put(char *to, const char *text) {
    while (*text) *to++ = *text++;
    *to = 0;
    return to;
}

char *text_number(char *to, int value) {
    char digits[12];
    int n = 0;
    unsigned v = value < 0 ? 0u - (unsigned)value : (unsigned)value;
    if (value < 0) *to++ = '-';
    do digits[n++] = '0' + v % 10; while (v /= 10);
    while (n) *to++ = digits[--n];
    *to = 0;
    return to;
}
