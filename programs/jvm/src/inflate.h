// Unzipping and zipping (RFC 1950 and 1951), with all their data in the VM's memory, so that it can be swapped.
#ifndef INFLATE_H
#define INFLATE_H
#include "vm.h"

typedef enum { INF_MORE_IN, INF_MORE_OUT, INF_DONE, INF_DICTIONARY, INF_BAD } InflateResult;
enum { INFLATE_BYTES = 4096 + 32768, DEFLATE_BYTES = 4 * 4096 + 3 * 65536 - 32768 };       // to get with native_pages

Ref  native_pages(uint32_t bytes);                                          // like native_alloc, but starts at a page
void native_pages_free(Ref);

void inflate_start(Ref state, bool wrapped);                                // wrapped: with zlib's header and checksum
InflateResult inflate_run(Ref state, const uint8_t **in, uint32_t *in_left, Ref to, uint32_t *to_left);     // `in` is C memory
void inflate_dictionary(Ref state, Ref bytes, uint32_t count);
uint32_t inflate_checksum(Ref state);                                       // of the bytes so far, or the dictionary that is wanted
const char *inflate_problem(Ref state);
void inflate_reset(Ref state);
bool inflate_whole_start(void);                                             // for data that fits in one piece of memory, such as a class: no window
InflateResult inflate_whole(const uint8_t *in, uint32_t count, Ref to, uint32_t bytes);        // the next `count` bytes; `to` and `bytes` are the same each time

enum { DEF_NO_FLUSH = 0, DEF_SYNC = 2, DEF_FULL = 3, DEF_FINISH = 4 };
void deflate_start(Ref state, uint32_t level, bool wrapped);
void deflate_level(Ref state, uint32_t level);
bool deflate_run(Ref state, Ref *in, uint32_t *in_left, Ref to, uint32_t *to_left, uint32_t flush);         // true: all is written, after DEF_FINISH
void deflate_dictionary(Ref state, Ref bytes, uint32_t count);
uint32_t deflate_checksum(Ref state);
void deflate_reset(Ref state);

uint32_t crc32_of(uint32_t crc, Ref bytes, uint32_t count);
uint32_t adler32_of(uint32_t adler, Ref bytes, uint32_t count);
uint32_t crc32_byte(uint32_t crc, uint8_t);
uint32_t adler32_byte(uint32_t adler, uint8_t);

enum { LENGTH_CODES = 29, DISTANCE_CODES = 30 };
extern const uint16_t length_base[LENGTH_CODES], distance_base[DISTANCE_CODES];
extern const uint8_t length_bits[LENGTH_CODES], distance_bits[DISTANCE_CODES];
#endif
