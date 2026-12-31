#include "cinepak.h"
#include <string.h>

static uint32_t big(const uint8_t *p, int bytes) {
    uint32_t v = 0;
    while (bytes--) v = v << 8 | *p++;
    return v;
}

uint32_t cinepak_size(const uint8_t *frame) { return big(frame + 1, 3); }

static inline uint32_t field(int v, int shift) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) >> shift; }

// Codes for a table. With flags, a bit for each of the 256 says whether it is here.
static void table(uint16_t color[256][4], int kind, const uint8_t *p, const uint8_t *end) {
    uint32_t flags = 0, mask = 0;
    int size = kind & 4 ? 4 : 6;                        // without or with color
    for (int i = 0; i < 256; ++i) {
        if (kind & 1 && !(mask >>= 1)) {
            if (end - p < 4) return;
            flags = big(p, 4);
            p += 4;
            mask = 1u << 31;
        }
        if (kind & 1 && !(flags & mask)) continue;
        if (end - p < size) return;
        int u = size == 6 ? (int8_t)p[4] : 0, v = size == 6 ? (int8_t)p[5] : 0;
        for (int k = 0; k < 4; ++k)
            color[i][k] = (uint16_t)(field(p[k] + 2 * v, 3) << 11 | field(p[k] - u / 2 - v, 2) << 5 | field(p[k] + 2 * u, 3));
        p += size;
    }
}

// Blocks of 4x4 pixels, each of one code or of four. With flags, a bit says whether it changes at all.
static int blocks(uint16_t color[2][256][4], int kind, const uint8_t *p, const uint8_t *end, uint16_t *to, int width, int y, int bottom,
                  int pitch, int *first, int *last) {
    uint32_t flags = 0, mask = 0;
    for (; y < bottom; y += 4) for (int x = 0; x < width; x += 4) {
        int fine = 0;
        for (int question = kind & 1 ? 0 : 1; question < 2; ++question) {       // is it here, and of which kind
            if (question && kind & 2) break;            // all of one code
            if (!(mask >>= 1)) {
                if (end - p < 4) return -1;
                flags = big(p, 4);
                p += 4;
                mask = 1u << 31;
            }
            if (!question && !(flags & mask)) { fine = -1; break; }
            if (question) fine = (flags & mask) != 0;
        }
        if (fine < 0) continue;
        if (end - p < (fine ? 4 : 1)) return -1;
        uint16_t *a = to + y * pitch + x, *b = a + pitch, *c = b + pitch, *d = c + pitch;
        if (fine) {
            const uint16_t *q = color[0][p[0]], *r = color[0][p[1]], *s = color[0][p[2]], *t = color[0][p[3]];
            a[0] = q[0]; a[1] = q[1]; a[2] = r[0]; a[3] = r[1];
            b[0] = q[2]; b[1] = q[3]; b[2] = r[2]; b[3] = r[3];
            c[0] = s[0]; c[1] = s[1]; c[2] = t[0]; c[3] = t[1];
            d[0] = s[2]; d[1] = s[3]; d[2] = t[2]; d[3] = t[3];
            p += 4;
        } else {
            const uint16_t *q = color[1][*p++];
            a[0] = a[1] = b[0] = b[1] = q[0]; a[2] = a[3] = b[2] = b[3] = q[1];
            c[0] = c[1] = d[0] = d[1] = q[2]; c[2] = c[3] = d[2] = d[3] = q[3];
        }
        if (y < *first) *first = y;
        if (y + 4 > *last) *last = y + 4;
    }
    return 0;
}

int cinepak_frame(Cinepak *c, const uint8_t *frame, uint32_t bytes, uint16_t *to, int width, int height, int pitch, int *first, int *last) {
    *first = height;
    *last = 0;
    if (bytes < 10 || cinepak_size(frame) > bytes || (int)big(frame + 4, 2) != width || (int)big(frame + 6, 2) != height) return -1;
    const uint8_t *p = frame + 10, *end = frame + cinepak_size(frame);
    int strips = (int)big(frame + 8, 2), y = 0;
    if (strips > CINEPAK_STRIPS) return -1;
    for (int i = 0; i < strips; ++i) {
        if (end - p < 12) return -1;
        uint32_t size = big(p + 1, 3);
        int top = (int)big(p + 4, 2), bottom = (int)big(p + 8, 2);
        if (!top) { top = y; bottom += y; }             // then it says how high it is
        if (size < 12 || size > (uint32_t)(end - p) || top < y || bottom > height || (top | bottom) & 3) return -1;
        if (i && !(frame[0] & 1)) memcpy(c->color[i], c->color[i - 1], sizeof c->color[i]);
        const uint8_t *part = p + 12, *stop = p + size;
        while (stop - part >= 4) {
            uint32_t length = big(part + 1, 3);
            int kind = part[0];
            if (length < 4 || length > (uint32_t)(stop - part)) return -1;
            if ((kind & 0xf8) == 0x20) table(c->color[i][kind >> 1 & 1], kind, part + 4, part + length);
            else if (kind >= 0x30 && kind <= 0x32 && blocks(c->color[i], kind, part + 4, part + length, to, width, top, bottom, pitch, first, last)) return -1;
            part += length;
        }
        p = stop;
        y = bottom;
    }
    return 0;
}
