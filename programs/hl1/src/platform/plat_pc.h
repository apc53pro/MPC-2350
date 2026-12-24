#ifndef HL_PLAT_PC_H
#define HL_PLAT_PC_H
#include <stdint.h>
extern uint8_t pc_vram[0x800000];
extern uint32_t pc_uploaded;
extern void (*pc_on_upload)(uint32_t address, uint32_t bytes, int during_pass);     // called for each, if set
#endif
