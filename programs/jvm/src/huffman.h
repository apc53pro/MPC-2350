// Codes that are shorter for what is more frequent, for zipping (deflate.c) and for squeezed pages (squeeze.c).
#pragma once
#include <stdint.h>

// The length of each of `all` codes, at most `longest` (15 or less) bits; 0 for what does not occur. The counts' sum must be below 65536.
// `order` and `work` are room for `all` values.
void code_lengths(const uint16_t *counts, uint32_t all, uint32_t longest, uint8_t *lengths, uint16_t *order, uint16_t *work);
void code_words(const uint8_t *lengths, uint32_t all, uint16_t *words);      // mirrored, for the lowest bit is sent first
