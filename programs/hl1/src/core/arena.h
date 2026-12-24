// One fixed block of memory, handed out from the bottom up.
#ifndef HL_ARENA_H
#define HL_ARENA_H
#include <stdint.h>
enum { ARENA_BYTES = 5 << 20 };
void *arena_alloc(uint32_t bytes);      // 8-byte aligned, NULL when full
uint32_t arena_mark(void);
uint32_t arena_room(void);               // the largest block that arena_alloc can give now
void arena_release(uint32_t mark);      // gives back everything allocated since the mark
void arena_limit(uint32_t bytes);       // for tests: pretend the arena is smaller
#endif
