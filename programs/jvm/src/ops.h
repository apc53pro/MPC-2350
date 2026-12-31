#ifndef OPS_H
#define OPS_H
#include "class.h"
#define OP(name, units, take, put) OP_##name,
enum {
#include "ops.inc"
OP_COUNT_ALL };
#undef OP
extern const uint8_t op_units[OP_COUNT_ALL];

void rewrite_method(Ref method);            // makes the internal form; does nothing the second time
// References in the frame just before the instruction at pc: a bit for each local variable, then each stack word.
enum { FRAME_WORDS = 1000, FRAME_BITS = FRAME_WORDS / 32 + 1 };
void refmap_at(Ref method, uint32_t pc, uint32_t *bits);
#endif
