#ifndef SRAM_HOT_H
#define SRAM_HOT_H

// Run a function from internal SRAM instead of flash.
//
// Flash code executes through the RP2350's 16 KB XIP cache. A running NARM
// program shares that cache with its own PSRAM code and data, so firmware
// services it calls from flash keep missing. The Arduino-Pico linker script
// copies .time_critical.* sections to SRAM at boot.
//
// Use only for code that runs per GPU service call, packet or bus byte. Every
// byte comes out of the heap. Callees in flash still run from flash; keep the
// hot call chain together.
//
// The 2026-11-10 board measurement (demo_3d_engine9 native sketch) moved the
// demo, GPU client and bus driver code to SRAM, which cut its CPU and BUS
// phases by about 35%.
#if defined(ARDUINO_ARCH_RP2040)
#define SRAM_HOT(name) __attribute__((section(".time_critical.hot." #name)))
#else
// Host tests compile these files on the PC, where placement has no meaning.
#define SRAM_HOT(name)
#endif

#endif
