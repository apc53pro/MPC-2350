#!/usr/bin/env python3
"""Place the native demo's code and constants in SRAM instead of flash.

Runs as an Arduino-Pico link hook after the core writes memmap_default.ld.
That script keeps .text/.rodata in flash except for files named in
EXCLUDE_FILE(...); excluded sections fall through to the .data output
section's *(.text*) / *(.rodata*), which the boot code copies to SRAM.
Adding the demo, shim and GPU driver objects to that list moves them with no
source change, so the flash and SRAM images differ only in code placement.
"""
import sys

OBJECTS = ('*demo9_program.c.o', '*demo9_narm_shim.cpp.o',
           '*nano_gpu.cpp.o', '*gpu_display.cpp.o',
           # Library code on the hot path. The core's own *libc.a: pattern does
           # not match newlib's members in this Windows toolchain, so memset/
           # memcpy would stay in flash; *:member matches in any archive.
           '*:libc_a-memset.o', '*:libc_a-memcpy*.o', '*:rp2350-memcpy.S.o',
           # Pico SDK sinf/cosf (narm_sin/narm_cos).
           '*:float_sci_m33_vfp.S.o')
FIND = '*libm.a:)'


def main() -> int:
    path = sys.argv[1]
    with open(path, 'r', encoding='utf-8') as f:
        script = f.read()
    # One list for .text, one for .rodata.
    if script.count(FIND) != 2:
        sys.stderr.write(f'sram_link.py: expected 2 EXCLUDE_FILE lists in {path}\n')
        return 1
    script = script.replace(FIND, '*libm.a: ' + ' '.join(OBJECTS) + ')')
    with open(path, 'w', encoding='utf-8') as f:
        f.write(script)
    return 0


if __name__ == '__main__':
    sys.exit(main())
