// Pictures packed with Cinepak, a method of 1991 that needs little more than table lookups.
#ifndef HL_CINEPAK_H
#define HL_CINEPAK_H
#include <stdint.h>
enum { CINEPAK_STRIPS = 3 };
// Four pixels for each code: left and right above, left and right below. [0]: blocks of 2x2 pixels, [1]: of 4x4.
typedef struct { uint16_t color[CINEPAK_STRIPS][2][256][4]; } Cinepak;

uint32_t cinepak_size(const uint8_t *frame);        // in bytes, from its first four
// Changes the picture to the next one, `pitch` pixels from row to row. The rows from *first up to *last, not included,
// have changed. -1: the data is damaged.
int cinepak_frame(Cinepak *c, const uint8_t *frame, uint32_t bytes, uint16_t *to, int width, int height, int pitch, int *first, int *last);
#endif
