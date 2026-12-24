// A heap inside one block of memory, for objects that come and go.
#ifndef HL_POOL_H
#define HL_POOL_H
#include <stdint.h>
typedef struct { uint8_t *base; uint32_t total, used, from; } Heap;      // from: where the search starts
void  heap_init(Heap *h, void *block, uint32_t bytes);
void *heap_alloc(Heap *h, uint32_t bytes);
void  heap_free(Heap *h, void *p);
// The game's heap:
void  pool_init(void *block, uint32_t bytes);
void *pool_alloc(uint32_t bytes);       // zeroed, 8-byte aligned; NULL when no hole is large enough
void  pool_free(void *p);               // NULL is fine, and so is a pointer from elsewhere: both are ignored
uint32_t pool_used(void);               // bytes, headers included
uint32_t pool_largest(void);            // the largest request that would succeed now
#endif
