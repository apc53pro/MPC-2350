// These sections are NOLOAD in the ELF and zero-filled private RAM code
// in NARM. Ordinary data relocations supply the runtime addresses, or null
// if a reservation was omitted. Only CODE_WRITE may write these arrays.
#include "jit.h"

static uint16_t sram_code[JIT_SRAM_BYTES / 2]
    __attribute__((section(".bss.rx.sram"), aligned(32)));
static uint16_t psram_code[JIT_PSRAM_BYTES / 2]
    __attribute__((section(".bss.rx.psram"), aligned(32)));

const uint16_t *jit_sram_start = sram_code;
const uint16_t *jit_psram_start = psram_code;
