// demo9_program.c - the unmodified NARM demo, compiled natively by GCC.
//
// This translation unit includes demo_3d_engine9_timing.tc exactly as NARMCC
// compiles it: the timing build of demo_3d_engine9_gpu.tc, its .tch helpers
// and the firmware SDK's narm_gpu_draw.tch (binning, records, uploads). No line
// of the demo or SDK is changed. Only the execution differs: this code runs as
// native Cortex-M33 code from flash/SRAM instead of NARMCC code from PSRAM.
// The NARM built-ins it calls are implemented in demo9_narm_shim.cpp on the
// same firmware GPU client (nano_gpu.cpp, gpu_display.cpp) the OS uses.

// NARMCC's built-in unsigned type.
typedef unsigned int uint;

// The timing build defines main(). Give it another symbol so it does not
// collide with the Arduino core's main(); the sketch calls it from setup().
int main(void) __asm__("demo9_timing_main");

// The demo's globals total about 561 KB; the RP2350 has 520 KB of SRAM. In the
// NARM build every global lives in PSRAM. Here only the SDK's 256 KB record
// staging array does (GD_MAX_RECORDS 800 x 80 words). It is written and then
// uploaded sequentially, the access pattern PSRAM handles best. Everything
// else stays in SRAM. GCC applies this section to the SDK's own definition;
// a size mismatch with that definition is a compile error.
extern uint gdRecords[800u * 80u] __attribute__((section(".psram")));

// demo_3d_engine9_timing.tc and everything it includes, inlined verbatim by
// programs/build_demo9_native.ps1 (Arduino does not copy .tc/.tch files).
#include "demo9_source.h"
