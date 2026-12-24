# NARM compiler and image tools

This directory contains the SDK-independent toolchain work for native RP2350
applications. The first milestone is `tools/narm_image.py`, a deterministic
NARM format 2 image builder and inspector. It does not invoke GCC, a linker, Arduino,
or the Pico SDK.

The matching firmware implementation lives only in
`RP2350_GP_Computer/Firmware/resource_development`. The single-VM firmware is
not a NARM implementation target.

Build the stage-one hand-encoded Thumb-2 smoke program:

```powershell
python tools/narm_image.py build examples/stage1_return_data.json -o stage1_return_data.narm
python tools/narm_image.py inspect stage1_return_data.narm
```

Build the visual hardware test:

```powershell
python tools/narm_image.py build examples/stage1_video_test.json -o stage1_video_test.narm
python tools/narm_image.py inspect stage1_video_test.narm
```

The visual test resolves the versioned `NarmVideoApiV1` firmware function
table at runtime, draws four colored panels, crossed diagonals, and a large
white `N`, presents the framebuffer, waits ten seconds, and returns status 73.
The readable reference assembly is `examples/stage1_video_test.S`; the manifest
contains the same preassembled position-independent Thumb-2 bytes so building
the NARM image still requires no external assembler or SDK.

After copying the firmware `data` directory to the `RP2350FS` USB drive, run:

```text
SELECT_PROG_FS "stage1_video_test.narm"
RUN
```

A successful run shows the pattern for ten seconds and then prints
`NARM PROGRAM EXITED WITH STATUS 73`. A missing interface returns `-1`; an
invalid or unauthorized command returns a negative service error instead.
Pressing Alt+F4 during the ten-second hold requests cooperative termination and
prints `NARM PROGRAM HALTED.`. Compiler-generated programs must poll the context
control word at loop backedges and other required safepoints. Firmware API
calls also observe the request, including interruptible sleep.

## NARMCC programs

`narmcc.exe` is the SDK-independent Tiny-C-to-Thumb-2 compiler. It reuses the
VMCC front end where appropriate but has its own native backend and emits a
complete relocatable NARM image directly. Build it with `build_narmcc.ps1` and
see `NARMCC_README.md` for the supported language surface.

The keyboard/graphics integration test is already installed in the firmware
`data` directory. After copying it through USB storage mode, run:

```text
SELECT_PROG_FS "narmcc_keyboard_test.narm"
RUN
```

Every key press changes the background, held arrow keys move the square, and
modifier state appears as colored bars across the top. Escape exits with status
27 and Alt+F4 uses the firmware-wide cooperative stop path.

The six text bytes in the example implement:

```text
mov r0, r9
ldr r0, [r0]
bx  lr
```

The firmware sets `r9` to the allocated data-arena base. The application reads
the initialized value `42` from that independently placed arena and returns it.
Loading this file through `SELECT_PROG_SD` or `SELECT_PROG_FS`, followed by
`RUN`, therefore exercises NARM parsing, CRC validation, PSRAM allocation,
code/data placement, cache maintenance, the native stack trampoline, execution,
return-status capture, and deterministic cleanup.

The manifest tool remains the reference image packer for hand-authored fixtures;
NARMCC is the normal compiler path for source programs.

## Call argument regression (2026-10-14)

Function calls now resolve their outgoing argument block before loading
`r0`–`r3`. Previously, a stack offset above 124 made `loadFrame` use `r2`/`r3`
as scratch registers, corrupting an already-loaded third argument. Indirect
call targets are also loaded before the argument registers. This affected
Minecraft terrain vertices when added renderer locals enlarged its frame.

Run the existing suite with
`python narmcc_tests.py --compiler narmcc.exe --arm-execution`
to include 20 executable Thumb regression probes across
`-O0` through `-O3`. The execution checks require the Python `unicorn` package;
the compiler itself gains no runtime dependency.

## Data arena cap removal (2026-10-14)

The former 4 MiB per-program data-arena compiler cap has been removed. NARM's
32-bit address/layout overflow checks remain. The firmware loader default now
uses `max_data_arena_bytes = 0` (no policy cap); actual allocations remain
bounded by the shared 6 MiB native pool and its currently free space. Text,
stack and other live processes consume that pool too; this is not 6 MiB of
guaranteed globals per process. Programs above the old cap require firmware
built with the updated `native_image.cpp`; replacing the compiler alone does
not change an already-flashed loader.

## Native PSRAM pool growth (2026-11-16)

The shared native PSRAM pool grew from 6 MiB to 7 MiB - 64 KiB (7,274,496
bytes), reclaiming PSRAM that had been left to the unused pmalloc heap. The
firmware is now built with the 8 MB PSRAM option so the linker refuses a
layout that exceeds the chip. As before, this is a shared pool, not a
per-process guarantee, and it needs reflashed firmware.

Compiler tests compile a greater-than-4-MiB BSS fixture and pass it through the
updated host loader validator. Loader tests also reject layout overflow.
Existing call-argument ARM regressions continue to pass.

## Indirect calls inside expressions (2026-11-01)

NARMCC now preserves an enclosing binary expression's saved `r5` value when
preparing a function-pointer call. The previous call setup reused `r5` for
the target address. Expressions such as `x + target(2)` returned incorrect
values, and `*(buffer + target(1)) = value` could write outside the buffer.
The target now uses caller-saved `r12` until the arguments have been loaded.

Recompile affected `.narm` files with the updated compiler; changing the
firmware cannot repair instructions in an existing image. The argument
execution suite now runs 32 Thumb probes across `-O0` through `-O3`, including
indirect calls in arithmetic, pointer offsets, and callers with large frames
and six arguments.

## Optimizing backend (2026-11-15)

`-O1` to `-O3` now compile functions through a new optimizing backend (IR,
graph-coloring register allocation, loop and induction-variable
optimization, inlining, jump tables). Compared with `arm-none-eabi-gcc -O2`
on the kernels in `benchmarks/`, NARMCC `-O3` went from 6.1x to 1.31x the
executed instructions and from 3.4x to 1.5x the code size; with the new
`--preemptive` option (no safepoint polls, requires firmware API 1.20+) it
is 1.06x instructions and 0.89x code size. Recompile with `-O2` or `-O3` to
benefit; `-O0` still uses the original emitter. Details, testing and
debugging switches are in `NARMCC_README.md` under "Optimizing backend".
The previous compiler is kept as `narmcc.exe.bak-20261115` and its source as
`narmcc.cpp.bak-20261115`.
