// Compiled code has no private Java stack. On every exit lp[-6] and
// lp[-5] (FR_PC, FR_SP) describe the next instruction to interpret.
#ifndef JIT_H
#define JIT_H
#include "thread.h"
#include "../../../native_code_write.h"

#define JIT_SRAM_BYTES (96u * 1024u)
#define JIT_PSRAM_BYTES (1024u * 1024u)

#ifdef __arm__
extern bool jit_enabled;
extern const uint16_t *jit_sram_start, *jit_psram_start;
bool board_code_write(const uint16_t *destination, const void *source, uint32_t bytes);
void jit_start(void);
void jit_stats(void);
void jit_resolved(Ref method);
bool jit_number(uint32_t op, uint32_t *sp);
int32_t jit_run(Ref method, uint32_t *fp, int32_t turn, bool heat);
#else
static inline void jit_start(void) {}
static inline void jit_stats(void) {}
static inline void jit_resolved(Ref method) { (void)method; }
#endif
#endif
