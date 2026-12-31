// Squeezed pages in RAM, between the page frames and the swap file.
#ifndef STORE_H
#define STORE_H
#include "mem.h"

typedef uint32_t Stored;                    // 0: none
void     store_start(uint32_t kb);          // 0: there is no store
bool     store_there(void);
Stored   store_put(uint32_t page, const uint8_t *from);     // 0: it does not get small enough. Others may have to go: mem_unstore
void     store_get(Stored, uint8_t *to);
void     store_again(Stored);               // it was used: it stays longer
void     store_free(Stored);
uint32_t *store_slot(Stored);               // for its place in the swap file
void     mem_unstore(uint32_t page, Stored);                // in mem.c: this copy must go; it calls store_free
#endif
