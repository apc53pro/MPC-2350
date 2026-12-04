# demo_3d_engine9 as native firmware

An Arduino sketch that runs `demo_3d_engine9_timing.tc` as native RP2350 code,
to measure how much frame time the NARM execution model costs.

It is a controlled comparison with `programs/demo_3d_engine9_timing.narm`.
Both builds use the same source for the demo, the timing loop and the
`narm_gpu_draw.tch` SDK. Both use the same `nano_gpu.cpp`/`gpu_display.cpp`
GPU client and PIO bus driver, the same 375 MHz clock and QMI timings, and the
same Arduino-Pico board options. Only execution differs:

| | NARM build | Native sketch |
| --- | --- | --- |
| Compiler | NARMCC -O3 | GCC (Arduino-Pico `opt=Small`) |
| Code | PSRAM through the 16 KB XIP cache | Flash through the 16 KB XIP cache |
| Data | PSRAM | SRAM, except the 256 KB `gdRecords` staging array (PSRAM) |
| Built-ins | Firmware service call | Direct call (`demo9_narm_shim.cpp`) |
| Keyboard | PS/2 | USB serial: `w a s d q e f r v`, space, arrows, Esc |

## Build

```powershell
programs/build_demo9_native.ps1             # refresh this folder and build
programs/build_demo9_native.ps1 -NoCompile  # refresh only, then use the IDE
```

The script copies the firmware's GPU driver files into this folder and
generates `demo9_source.h` (the demo, timing build and SDK sources inlined
verbatim; Arduino does not copy `.tc`/`.tch` files). These generated files are
gitignored; rerun the script after changing any of their sources. The script
build writes `build/demo9-native/out/demo9_native.ino.uf2`. In the Arduino
IDE, open `demo9_native.ino` and select the same board options as the OS
firmware build, so the shared GPU driver compiles identically.

## Flash vs SRAM code

```powershell
programs/build_demo9_native.ps1 -Opt Optimize3              # out-flash-Optimize3
programs/build_demo9_native.ps1 -Opt Optimize3 -CodeInSram  # out-sram-Optimize3
```

`-CodeInSram` adds a link hook (`../sram_link.py`) that moves the code and
constants of the demo, the shim and the GPU driver into SRAM. It also moves
`memset`, `memcpy` and `sinf`/`cosf`. No source changes; the two images differ
only in placement. What stays in flash runs only at startup, for diagnostics
or USB serial, or for a few timer reads per frame. The serial banner prints
`DEMO9 CODE: 0x2...(SRAM)` or `0x1...(flash)`. Arduino IDE builds always use
flash.

## Measure

1. Under the OS, run `demo_3d_engine9_timing.narm`. Leave the keyboard alone,
   wait about 5 s at the starting view, and record FPS and the
   UPD/CPU/BUS/GPU/VBL/REC/REF/PAS values (times in 0.1 ms, 32-frame averages).
2. Flash `demo9_native.ino.uf2` with BOOTSEL. The same statistics appear on
   screen at the same starting view, and on USB serial every 2 s.
3. Flash `MPC-2350_Firmware` again to restore the OS.

REC, REF and PAS must match between the two runs; that confirms both submitted
the same GPU work. GPU should then also be about the same. CPU (culling,
clipping, triangle setup, records) and BUS (binning plus bus uploads) show
the difference due to execution.
