// Makes pages small, for the store in memory (store.h).
#ifndef SQUEEZE_H
#define SQUEEZE_H
#include "mem.h"

uint32_t squeeze(const uint8_t *page, uint8_t *to, uint32_t most);      // the bytes written; 0 if they would be more than `most`
uint32_t squeeze_lengths_used(void);        // for the test: the most bytes that code lengths have taken
void     unsqueeze(const uint8_t *from, uint8_t *page);
#endif
