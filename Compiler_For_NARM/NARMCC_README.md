# NARMCC developer manual

NARMCC compiles Tiny-C source directly to native Armv8-M Mainline Thumb-2 for
the RP2350's Cortex-M33 core. Its output is a relocatable `.narm` application,
not VM bytecode. NARM is the firmware's primary application runtime: programs use
firmware services through a stable native ABI and does not depend on VM state,
VM addresses, the Pico SDK, Arduino headers, a linker script, or fixed firmware
addresses.

This document describes the NARM architecture, the supported language, the
complete source-level runtime API in `narm.tch`, and practical patterns for
writing console-style, graphical, interactive, audio, and file-based programs.

## Quick start

### General Cortex-M33 code generation

At `-O1` through `-O3`, call-free binary32 expression trees use `s0` through
`s15` for intermediate results. Scalar float variables load directly with
`VLDR`; arithmetic and comparisons stay in FPU registers until a core-register
result is needed. Evaluation order and every source rounding step are retained.
There is no implicit `VFMA`/`VMLA` contraction. Calls, writes, float-dependent
indices, and trees needing more than sixteen FP registers use the original
spill/call path. Whole-function allocation additionally keeps eligible scalar
locals and parameters in callee-saved r6/r11 and s16-s31. The base/softfp
function ABI and scheduler context layout are unchanged.

Constant subscripts fold to byte offsets. Dynamic power-of-two strides use
scaled `ADD` or shifts instead of multiplication. Other element sizes remain
supported. Eligible `(value >> constant) & low_contiguous_mask` expressions
select `UBFX`, including signed shifts when no sign-fill bit survives.

The following compiler intrinsics are declared in `narm.tch`. They are generic
CPU operations, emit no firmware imports, and work at every optimization level.
Pointers must designate valid storage with the alignment required by their C
types. Arguments are evaluated once, left to right.

| Operation | Signature / behavior | Native selection |
| --- | --- | --- |
| Full unsigned product | `narm_umul32(a, b, unsigned *lo, unsigned *hi)` | `UMULL` |
| Full signed product | `narm_smul32(int a, int b, unsigned *lo, unsigned *hi)` | `SMULL`, or `MUL` and `SMMUL` |
| Modulo-2^64 product | `narm_mul_u64(a_lo, a_hi, b_lo, b_hi, lo_out, hi_out)` | `UMULL` and two integer `MLA` |
| Byte reversal | `unsigned narm_bswap32(unsigned)` | `REV` |
| Bit reversal | `unsigned narm_rbit32(unsigned)` | `RBIT` |
| Leading / trailing zeros | `unsigned narm_clz32(unsigned)`, `narm_ctz32(unsigned)` | `CLZ`, or `RBIT` and `CLZ`; zero returns 32 |
| Binary32 square root | `float narm_sqrtf(float)` or `sqrtf(float)` | `VSQRT.F32`, current runtime FP mode, no errno |
| Bulk memory | `memcpy(dst, src, unsigned bytes)`, `memmove(dst, src, unsigned bytes)`, `memset(dst, int value, unsigned bytes)` | Shared native word/byte loops |

Wide products capture all inputs and output addresses before storing the low
word, then the high word. Outputs may alias inputs; if the two output pointers
are identical the final value is the high word. These are two-word operations,
the C `long long` operations described below use the same native instructions.

Memory operations return the original destination. Zero length does not access
either buffer. `memcpy` requires nonoverlapping spans; `memmove` handles overlap
in either direction. Compatible aligned spans use word transfers; other spans
use byte transfers. Shared helpers preserve the ABI and poll the scheduler at
most every 256 transferred bytes, including when the callback overwrites
caller-saved core/FPU registers. Memory helper code is emitted only when used.
User-defined `memcpy`, `memmove`, `memset`, or `sqrtf` functions take precedence
over these standard-name builtins. For 64-bit host fixtures, `narm.tch` uses the
host's `<string.h>` declarations rather than declaring a 32-bit `size_t` ABI.

The compiler also supports C `long long`, `unsigned long long` and `double`.
Binary64 arithmetic/conversions and wide integer divide/remainder use the
generic firmware numeric service in API 1.17. Using `sqrtf` in place of a
source-required binary64 operation is a separate numerical decision. RP2350
DSP instructions are not substitutes for ordinary scalar float arithmetic.
Firmware rasterizers remain compiled by GCC.

Run the optional execution suite with Python plus `unicorn` and `capstone`:

```powershell
python narmcc_codegen_execution_tests.py --compiler .\narmcc.exe
```

The suite executes all four optimization levels against independently generated
integer, binary32 and memory expectations; tests overlap, zero lengths, aliases,
large frames, nested calls, deep FP trees, scheduler callbacks, preserved ABI
registers, instruction encodings, and explicit definitions of standard names.

Build NARMCC on Windows with MinGW `g++`:

```powershell
.\build_narmcc.ps1
```

### Building NARMCC on Debian

NARMCC is a normal C++17 host program. It does not need the Pico SDK, an Arm
cross-compiler, CMake, or firmware headers. On Debian, install the native C++
toolchain and Python (Python is needed only for the regression tests):

```bash
sudo apt update
sudo apt install build-essential python3
```

From the directory containing `narmcc.cpp`, build the compiler with:

```bash
g++ -std=c++17 -O2 -DNDEBUG narmcc.cpp -o narmcc
```

Confirm that the resulting Debian executable starts correctly:

```bash
./narmcc --help
```

Then compile NARM source exactly as on Windows, using Unix path syntax:

```bash
./narmcc ./examples/narmcc_video_test.tc -I . -o narmcc_video_test.narm
```

The generated `.narm` image is platform-independent: an image produced on
Debian is the same NARM format consumed by the RP2350 firmware and can be
copied directly to the internal FAT flash volume or SD. The `narmcc` host executable itself is an
x86-64/ARM64 Debian program and is not copied to the RP2350.

To build and exercise a fresh temporary compiler with the host regression
suite, run:

```bash
python3 ./narmcc_tests.py
```

If `g++` is installed but not found, verify that `/usr/bin` is present in
`PATH` and that `g++ --version` works. Any currently supported Debian release
whose GCC supports C++17 is sufficient.

Create `hello.tc`:

```c
#include "narm.tch"

int main(void)
{
    narm_clear(1);
    narm_fill_rect(80, 80, 559, 399, 9);
    narm_line(80, 80, 559, 399, 15);
    narm_line(559, 80, 80, 399, 15);
    narm_present();
    narm_sleep_ms(3000);
    return 0;
}
```

Compile it:

```powershell
.\narmcc.exe .\hello.tc -I . -o hello.narm
```

Copy `hello.narm` to internal flash or SD, then select and run it in the firmware
terminal:

```text
SELECT_PROG_FS "hello.narm"
RUN
```

or:

```text
SELECT_PROG_SD "hello.narm"
RUN
```

`main(void)` is the application entry point. Returning from `main`, or calling
`narm_exit(status)`, terminates that process. Alt+F2 cycles focus between the
terminal and running interactive applications, Alt+F3 switches the focused
application between foreground-only and background execution, and Alt+F4
closes the focused application.

## System architecture

### Compiler and image

NARMCC reuses the useful source-language parts of VMCC—preprocessing, tokens,
literals, source locations, and diagnostics—but has its own native parser,
type model, code generator, relocations, imports, and image writer. It never
generates VM instructions and never translates VM bytecode.

The generated `.narm` file (format 2) contains:

- a 0x64-byte header and a table of up to seven sections;
- position-independent Thumb-2 code in up to four code sections (flash,
  PSRAM, SRAM, SRAM-preferred);
- read-only data, initialized data, and on-chip-SRAM data, each with its
  BSS size;
- relocation records (12 bytes each: patch offset, addend, patch section,
  target section, kind) for stored addresses and function pointers;
- imported firmware-interface records;
- required capability bits;
- requested stack and private-heap sizes;
- an application name, build identifier, and CRC.

The loader validates all sizes, bounds, imports, capabilities, relocations, and
the CRC before executing any application code. It may place each section at any
suitable address. NARMCC emits section-relative code and loader relocations for
stored data and function pointers, so an application does not know or assume
where its code, globals, stack, or firmware are located. Calls between code
sections go through slots in the data section that the loader fills in.

This is the NARM equivalent of using position-independent code plus a GOT, but
the format is purpose-built: the loader resolves the small relocation/import
tables directly rather than exposing ELF or an SDK ABI to applications.
`tools/narm_image.py inspect FILE` prints an image's sections, relocations and
imports. Format 1 images are no longer accepted; rebuild them.

### Placement keywords

A program chooses where each function and global lives with a keyword before
its declaration:

| Keyword | Function code | Global or static variable |
|---|---|---|
| none | flash | PSRAM data |
| `const` | | read-only data (flash) |
| `__flash` | flash | flash; the variable must be `const` |
| `__psram` | PSRAM | PSRAM data |
| `__sram` | on-chip SRAM, or the launch fails | on-chip SRAM, or the launch fails |
| `__prefer_sram` | on-chip SRAM, else flash | on-chip SRAM, else PSRAM |

```c
const unsigned short palette[256] = { ... };   /* read-only, in flash */
__prefer_sram unsigned counts[300];

__prefer_sram void count_tile(unsigned tile) {
    ++counts[tile];
}
```

- Only one placement keyword is allowed per declaration. A keyword on a local
  variable is an error unless the variable is `static`.
- Writing to a `const` global is a compile error.
- A `const` table that holds addresses known only at launch (pointers to RAM
  data or to functions outside flash) cannot be in flash. Without `__flash`
  NARMCC moves it to PSRAM data with a note; with `__flash` it is an error.
- The `__sram` and `__prefer_sram` variables share one on-chip data section.
  If any of them is `__sram`, the whole section is required, not preferred.
- Each code section falls back on its own: if the preferred SRAM code does not
  fit, it runs from flash; `__sram` code that does not fit stops the launch.

### Embedding files

`#embed "file"` (or `<file>`, searched like `#include`) inside an array
initializer puts the file's bytes there, one element per byte, without
turning them into source text. With `const` the data goes to read-only data,
and so to flash:

```c
const unsigned char sound_bank[] = {
#embed "sounds/bank.snd"
};
```

Other elements may come before or after it; a fixed array size smaller than
the file is an error, and a larger one is zero-filled. Global arrays are at
least 4-byte aligned, as ARM GCC places them, so an embedded file can be read
as words. Changing an embedded file needs a rebuild.

The flash sections (flash code, `__prefer_sram` code and read-only data) are
installed into the firmware's flash program store on the first launch and run
from flash after that, so they take no RAM. Rebuilding a program gives it a
new CRC and build ID, and the next launch installs it again.

The firmware has a separate 364 KiB SRAM pool for these sections. The stack
tries a small 32 KiB SRAM arena before PSRAM; ordinary data always goes to
PSRAM. `NARM DIAG` over USB serial reports actual placement in the `NARM-FAST`
line. Firmware builds can override `NARM_FAST_SRAM_BYTES`, including setting it
to zero to measure an image with its preferred sections out of SRAM.

The compiler prints the size of every section. With `NARMCC_MAP=FILE` it also
writes a map of functions (sections `flash`, `psram`, `sram`, `prefer`) and
globals (`data`, `fdata`, `rodata`), one per line: section, hex offset and
name; a global's line adds its size in bytes and `bss` or `init`. Writable
`init` globals that the program never changes are the ones to mark `const`.

The native ABI reserves registers for runtime context and position-independent
addressing. Those registers are managed by compiler-generated code. Inline
assembly is not part of the supported language, and application code must not
try to address the runtime tables directly.

### Firmware services and capabilities

Firmware functionality is exposed through versioned interface tables. NARMCC
turns each built-in call into an indirect call through the validated process
context. A program therefore calls stable interfaces, not C++ symbols or fixed
firmware addresses.

NARMCC discovers services from the built-ins used by the source and writes the
matching imports and capability bits automatically:

| Capability | Bit | Used for |
|---|---:|---|
| framebuffer/graphics | `0x01` | VGA4, RGB332, 2D, and 3D drawing |
| keyboard | `0x02` | key state and key events |
| audio | `0x04` | Program-owned voice table mixed by the firmware (audio interface 2.0) |
| file I/O | `0x08` | internal FAT flash and SD operations |
| USB storage | `0x10` | explicit USB mass-storage mode control |

There is no application-side SDK configuration. If the running firmware cannot
satisfy a required import or capability, it rejects the image before entry.

### Shared resources and application lifetime

NARM graphics uses the firmware's existing framebuffers, depth buffer, depth
stamps, and renderer scratch storage. It does not allocate a framebuffer for
each program. Only the focused application owns graphics output. Background
applications use the same buffers after regaining focus; drawing calls made
without focus return the busy/not-owned error.

Keyboard events and key-state queries are exposed only to the focused
application. Audio: each process registers its own voice table with the
firmware mixer. A foreground-only process's voices pause while it is
unfocused; a background-mode process may keep playing. On exit the runtime
unregisters the table before releasing the process's allocations.

Execution is native, preemptively time-sliced, and not a security sandbox. A
5 ms scheduler tick saves the Cortex-M33 process context and returns to the
firmware scheduler. The focused process receives four slices for each eligible
background slice. While the terminal is focused, background work is limited to
approximately 20 percent of Core 0. Firmware service calls finish atomically
before switching. Code that corrupts its own pointers can still fault like
other native firmware code.

The runtime holds up to four processes. Every process has a generation-tagged
PID, private text/data/stack allocations, a selected mode, and an image default
mode. `AUTO` resolves to the image default. `FOREGROUND` suspends execution and
owned audio while unfocused. `BACKGROUND` remains runnable at the reduced
background share. Mode can be changed after launch with Alt+F3 or the terminal
`TASK MODE` command. The terminal provides `TASKS`, `TASK FOCUS <pid>`,
`TASK CLOSE <pid>`, and `TASK MODE <pid> AUTO|FOREGROUND|BACKGROUND`.

Focus and mode changes display a firmware-owned top-left overlay for three
seconds. Focus notices show `PID n - name` (the name comes from the NARM image
header), or `SYSTEM - TERMINAL`; mode notices also show the current mode.

### Pointer and memory rules

NARM pointers are ordinary byte addresses:

- `char *` advances by one byte;
- `short *` advances by two bytes;
- `int *`, `unsigned *`, and `float *` advance by four bytes;
- array indexing and structure layout follow normal 32-bit ARM rules;
- firmware validates pointer arguments against the application's data and
  stack ranges before using them.

`vmByteAddress(x)` is accepted as a VMCC source-compatibility built-in and is a
no-op under NARM: it evaluates to the same address. New NARM code should use
ordinary pointers directly.

The image header reserves an initial private heap (`4096` bytes by default),
but the current source API does not provide `malloc`/`free`. Use globals,
fixed-size local arrays, or an application allocator over explicitly reserved
storage when dynamic allocation is required.

## Compiling programs

Syntax:

```text
narmcc input.tc -o program.narm [options]
```

Options:

| Option | Meaning |
|---|---|
| `-I path` or `-Ipath` | Add an include-search directory. May be repeated. |
| `-DNAME` | Define preprocessor macro `NAME` as `1`. |
| `-DNAME=value` | Define a preprocessor macro with a value. |
| `-o path` | Set the output path. Default: input basename plus `.narm`. |
| `--name text` | Set the image display name. Default: input basename. |
| `--stack-bytes n` | Request a native stack size. Default: `8192`. |
| `--heap-bytes n` | Request initial private-heap storage. Default: `4096`. |
| `--default-mode foreground|background` | Select the policy used by `AUTO`. Default: `foreground`. |
| `--text-out path` | Also write the primary Thumb-2 text section for inspection. |
| `-O0` | Disable optimization: the original single-pass emitter. This is the default and is useful for compiler debugging. |
| `-O1` | Front-end folding plus the optimizing backend (IR, register allocation, loop optimization, inlining). |
| `-O2` | Additionally iterate front-end constant propagation and cleanup to a fixed point. Recommended. |
| `-O3` | Add whole-program unreachable-function elimination. |
| `--preemptive` | Omit cooperative safepoint polls. The image requires firmware API 1.20+ (PendSV preemption); older firmware refuses to load it. |
| `-h`, `--help` | Print command help. |

The compiler defines these macros:

```c
__NARM__             /* 1 */
__NARM_API_MAJOR__   /* 1 */
__NARM_API_MINOR__   /* 13 */
```

NARMCC compiles one entry source file. `#include` is the normal way to compose
multiple source files; there is currently no separate-object linker. Include
`narm.tch` for the complete stable runtime surface.

## Supported Tiny-C language

The current compiler supports:

- `void`, `bool`, `char`, signed/unsigned 8-, 16-, 32- and 64-bit integers,
  32-bit `long`, 64-bit `long long`, 32-bit `float` and 64-bit `double`;
- typed pointers, function pointers, fixed/inferred arrays, multidimensional
  arrays, pointer-to-array types, `typedef`, and `enum`;
- globals, BSS, string literals, constant scalar/array initializers, local
  arrays, and static locals;
- `struct` and `union`, natural ARM layout, bit-fields, member access,
  positional/designated initialization, and declaration compound literals;
- arithmetic, division/remainder, bitwise operations, shifts, comparisons,
  casts, Boolean short circuiting, `?:`, assignments, compound assignments,
  and pre/post increment and decrement;
- address-of, dereference, pointer assignment, and type-scaled pointer math;
- functions, recursion, callbacks, indirect calls, variadic call sites, and
  AAPCS32 argument passing (registers followed by an aligned stack);
- hardware single-precision floating arithmetic, comparison, negation, and
  integer conversion using the AAPCS base/softfp convention;
- `if`/`else`, `while`, `do`/`while`, `for`, `switch`/`case`, labels/`goto`,
  `break`, `continue`, and `return`.

Not yet supported are `long double`, nested aggregate initializers,
multiword aggregate pass/return, general compound
literals outside declarations, `va_list`/`va_arg`, a C standard library, and
the VM-only `exec_instr`. Unsuffixed floating literals have C `double` precision;
the `f` suffix selects `float`. `--legacy-float-literals` retains the former
single-precision literal policy for existing source. The `L` suffix (`0.3L`)
is always `double`: on this ABI `long double` is binary64. NARMCC diagnoses
unsupported constructs rather than silently assigning
them VM behavior.

### Wide scalars and the numeric runtime (API 1.17)

Wide scalars occupy eight bytes and have eight-byte object alignment, including
arrays, aggregate members, globals and stack locals. `sizeof(long)` remains 4;
`sizeof(long long)` and `sizeof(double)` are 8. LL/ULL integer literals, typed
constant evaluation, signed/unsigned promotions, casts, wide bit-fields,
comparisons, updates, compound assignments and switch selectors retain all bits.
This extends scalar support within the existing Tiny-C language subset.

The internal base/softfp ABI returns a wide scalar in r0 (low) and r1 (high).
Arguments use AAPCS32 even-word alignment: a pair uses r0:r1 or r2:r3, or an
eight-byte-aligned stack slot. Mixed-width and indirect calls use the same
layout. Variadic call sites apply default integer and float-to-double promotions.
There is no new `va_list` implementation. Firmware service argument records
continue to consist of 32-bit words; the external context layout is unchanged.

Native integer instructions implement wide addition/subtraction with carry,
multiply, bitwise operations, shifts, comparisons and negation. Division and
remainder use the generic numeric service. Arithmetic wraps at the selected
integer width; right shifts of signed integers are arithmetic. For runtime
wide integer division by zero, quotient is zero and remainder is the numerator;
INT64_MIN/-1 wraps to INT64_MIN with remainder zero.

Binary64 addition, subtraction, multiplication, division, comparisons and
integer/float conversions use the same general-purpose service. `sqrt` and
`narm_sqrt` produce binary64 results; `sqrtf` and `narm_sqrtf` remain binary32.
Arithmetic preserves separate rounding steps and never implicitly fuses multiply
and add. The numeric runtime uses round-to-nearest, ties-to-even. Floating-to-
integer conversions truncate and saturate outside the destination range, with
NaN returning zero. NaN payload propagation follows the arithmetic helper; no
floating environment or errno API is provided.

The firmware uses SDK DCP routines for a bounded normal-number domain and
portable integer IEEE arithmetic for unsupported IEEE cases. Conversions and the
special-case square-root fallback use exact integer logic. Zeros, subnormals,
infinities and NaNs therefore do not depend on the SDK's reduced special-case
handling. The DCP operation temporarily raises BASEPRI to defer the scheduler's
lowest-priority PendSV. Higher-priority interrupts still run, with SDK engaged-
state save/restore providing nesting protection. BASEPRI is restored exactly
after each operation. This avoids keeping DCP state live across non-LIFO task
resumes without changing process structures or allocating resident buffers.

The compiler emits API 1.17 and service 0x0012 requirements only when a runtime
numeric operation is used. Pure wide storage, native integer operations and
compile-time conversions can run on earlier firmware. Update the firmware
before launching an image that imports the numeric service.

### Whole-function scalar registers

At -O1 through -O3, a conservative function-wide scan ranks scalar uses with
extra weight for loops. Eligible values own callee-saved register homes across
branches, joins, backedges, recursive calls and firmware calls. r8-r10 remain
reserved. Address-exposed and volatile objects retain memory homes. Widths and
shadowed scopes are tracked by their distinct frame locations; pressure falls
back to the original stack slots. Register homes are not shared between
disjoint live ranges. Prologues/epilogues preserve every used callee-saved bank
and maintain eight-byte stack alignment. -O0 retains memory homes.

## Optimization pipeline

NARMCC has a real multi-level optimizer. Its organization follows the useful
small-compiler subset of GCC's design: source constructs are normalized and
simplified in a target-independent middle end, followed by Cortex-M33-aware
instruction selection. The implementation is independent; GCC is used as an
algorithmic and generated-code oracle rather than as a linked component.

`-O0` preserves the parsed program and uses general instruction lowering.

`-O1` enables:

- integer and IEEE-754 single-precision constant folding;
- unary, binary, comparison, cast, conditional-expression, and short-circuit
  folding while preserving side effects and evaluation order;
- algebraic identities such as `x + 0`, `x * 1`, and zero-distance shifts;
- constant `if` and `while (0)` elimination;
- removal of side-effect-free expression statements;
- Thumb immediate `ADD`, `SUB`, compare, and immediate shifts;
- multiplication by powers of two lowered to `LSL`;
- unsigned division by powers of two lowered to `LSR`;
- unsigned remainder by powers of two lowered to a mask.

`-O2` additionally performs conservative forward constant propagation inside
straight-line lexical blocks. Calls, escaped addresses, indirect writes, and
control-flow joins invalidate facts when aliasing cannot be proven. Folding,
propagation, and control-flow cleanup repeat to a fixed point, which exposes
secondary simplifications without making unsafe assumptions about memory.
Declarations made unused by propagation are removed when their initializers
are side-effect-free; this also reduces the native stack-frame size.

`-O1` and above compile each function with the optimizing backend described
in "Optimizing backend" below; `-O0` keeps the original single-pass emitter.

`-O3` adds whole-program reachability analysis starting at `main`. Direct
calls, function-address expressions, callbacks, and function relocations are
followed transitively; unreferenced function bodies are omitted from the NARM
image. Firmware cannot enter arbitrary application functions, so `main` is the
only implicit entry point.

The deterministic `narmcc_optimization_test.tc` regression compiles at every
level and verifies both monotonic text-size reduction and removal of an
unsigned hardware divide. On the current probe, Thumb text is 528 bytes at
`-O0`, 160 at `-O1`, 160 at `-O2`, and 140 at `-O3`. These figures are a
regression signal, not a claim that every program will shrink by the same
percentage.

These optimization levels retain normal C evaluation order and do not enable
unsafe floating-point reassociation. Division by zero, out-of-range shifts,
and signed division overflow are deliberately left to runtime lowering rather
than folded.

## Optimizing backend (-O1 to -O3)

Source: `narmcc_ir.inc` (lowering, inlining), `narmcc_ir_opt.inc` (analysis
and optimization), `narmcc_ir_ra.inc` (register allocation) and
`narmcc_ir_emit.inc` (Thumb-2 selection, frame layout, assembly), all
included into `narmcc.cpp`. `build_narmcc.ps1` is unchanged.

Each function is lowered to a control-flow graph of three-address
instructions over virtual registers. Non-address-taken scalar locals and
parameters are virtual registers; arrays, structs and address-taken locals
are frame objects. The pipeline then runs:

- copy coalescing, jump threading and block merging;
- superlocal value numbering: constant folding and propagation, copy
  propagation, common-subexpression elimination, store-to-load forwarding
  with simple alias analysis (same base and disjoint offsets, distinct frame
  objects, frame versus global data), redundant-extension removal from known
  bits, constant indices folded into addressing;
- instruction combining: address arithmetic folded into `[base, #imm]` and
  `[base, index, lsl #s]` operands, shifted operands, `MLA`/`MLS`, `UBFX`,
  `TST`;
- if-conversion of small branch diamonds and triangles into `IT`-predicated
  selects; `x < A || x > B` style range checks become one unsigned compare;
- loop-invariant code motion into created preheaders; loops are rotated so
  the test is at the bottom;
- promotion of global scalars to registers in call-free loops when no other
  access in the loop can overlap them (written back on every loop exit);
- induction-variable strength reduction for any affine address
  `B + (a*i + k)*size`, exit-test replacement by a pointer compare, or a
  count-down `SUBS`/`BNE` loop when the counter is otherwise unused. The
  counter is kept whenever it, or a value computed from it, is still used
  after the loop: an early `return`/`break`/`goto` reading `B[i*4 + 1]`
  needs the real `i`. (Fixed 2026-11-29: before, the increment was dropped
  and such searches always read row 0. `early_exit_iv` in
  `narmcc_codegen_execution_tests.py` covers it.)
- post/pre-indexed addressing (`LDR r,[p],#4`, `LDR r,[p,#4]!`, `VLDMIA`);
- inlining of small non-recursive functions (at most 40 IR instructions,
  with a per-function growth budget), arguments wired directly to the body;
- division by constants with multiply-high (`UMULL`/`SMMUL`) sequences;
- dense `switch` statements become `TBB`/`TBH` jump tables, sparse ones a
  binary search of compares. Whether a case target needs a `B.W` stub
  (it lies before its table) follows from the code order, not from label
  positions, and the assembler checks every label lands where the layout
  put it, falling back to the plain emitter otherwise. (Fixed 2026-12-01:
  stale label positions from an earlier layout round could reserve a stub
  that was never emitted, so every branch after the table landed 4 bytes
  late; `ir_tests/switch_table_layout.c` reproduces it.)

Registers are assigned by iterated register coalescing (George & Appel)
over r0-r7, r11 (unless SRAM-preferred data uses it), r12 and lr, and
s0-s31. Calls clobber the AAPCS caller-saved set; spilled constants and
addresses are rematerialized. Leaf functions without callee-saved registers
need no stack frame. Branches are relaxed to their shortest encodings
(`CBZ`/`CBNZ`, 16-bit `B<c>`), and `CMP #0` is omitted after a flag-setting
instruction. The ABI is unchanged, so backend and `-O0` functions call each
other freely.

Spilled values that are never live at the same time share a stack slot, and
the scratch areas of firmware-service calls overlay each other: only one is in
use at a time. Functions with `double` use the single-pass emitter, whose
scratch grows with the nesting of the largest expression; split long
expressions there to save stack.

Firmware built-ins without a native IR form (services, GPU, audio, file,
keyboard, mouse, `narm_sin`, ...) are computed by the backend and their call
is generated by the original emitter at that point. Functions using
`long long`, `double` or aggregate values are compiled by the original
emitter as a whole; set `NARMCC_IR_DEBUG=1` to list such fallbacks.

Safepoints: by default a function that makes calls polls once at entry
(`ldr`, `cbz`, `ldr`, `cbnz`), and each loop iteration loads the control word
through a pointer fetched once per function (`ldr`, `cbnz`). A null
`yield_requested` pointer is replaced by the address of that (zero) context
field. Counted loops with a constant trip count of at most 256 and no nested
loop do not poll. The yield path is cold and shared per image
(`.builtin.yield`); it preserves every register. With `--preemptive` there
are no polls at all.

Debugging aids: `NARMCC_NO_IR=1` uses the original emitter at every level,
`NARMCC_NO_INLINE=1` disables inlining, `NARMCC_IR_DUMP=<function|*>` prints
the IR at several stages.

### Performance against GCC

`narmcc_gcc_benchmark.py` compiles the kernels in `benchmarks/` with NARMCC
`-O3` and with `arm-none-eabi-gcc -O2 -mcpu=cortex-m33 -ffp-contract=off`,
runs both in Unicorn, checks that they agree and reports executed
instructions, an estimated Cortex-M33 cycle count and text size. Geometric
means over the 15 kernels (NARMCC / GCC; lower is better):

| Compiler | Instructions | Est. cycles | Text |
| --- | --- | --- | --- |
| Previous NARMCC `-O3` | 6.10x | 6.01x | 3.44x |
| NARMCC `-O3` | 1.31x | 1.40x | 1.50x |
| NARMCC `-O3 --preemptive` | 1.06x | 1.12x | 0.89x |

Most of the remaining difference with polls enabled is the safepoint load
and branch in every loop iteration. Across the larger programs in this
workspace (BASIC interpreter, file manager, synth studio, 3D engine demos),
`-O3` text is 0.65x of the previous compiler's.

### Correctness testing

- `narmcc_ir_tests.py [--fuzz N]` runs `ir_tests/` and `benchmarks/` at
  `-O0` to `-O3`, with and without `--preemptive`, against GCC's results.
- `narmcc_fuzz.py` generates random UB-free programs (wrapping arithmetic,
  masked indices and shifts, guarded division, loops of many shapes, struct
  and pointer accesses, switches, calls) and compares NARMCC with
  `gcc -O1 -fwrapv`.
- The existing execution suites (`narmcc_codegen_execution_tests.py`,
  `narmcc_argument_execution_tests.py`, `test_wide_*.py`) pass unchanged.

Fuzzing also found two front-end constant-folding bugs that affected the
previous compiler at `-O1` and above: a conditional with a constant
condition was folded to its selected operand without the conversion to the
operands' common type (`0 ? 1u : short_value` is `unsigned`). Both are
fixed. The original emitter (now only `-O0`) has further deviations from
C, for example comparing `unsigned char` with `int` as unsigned.

## Return values and common service errors

The explicit `narm_*` graphics, keyboard, and audio control calls generally
return `0` for success. Their common negative firmware-service errors are:

| Value | Meaning |
|---:|---|
| `-1` | unknown operation |
| `-2` | invalid arguments or invalid application pointer |
| `-3` | required capability unavailable |
| `-4` | resource busy/not owned, or a playback command could not be queued |

Compatibility graphics functions return `void`, so they intentionally discard
the service result. Use the explicit `narm_*` form when failure matters.

File functions have their own documented result convention and file error
codes; do not interpret a file return through the table above except for an
invalid ABI call rejected before the operation.

## Core built-ins

### `int narm_yield(void)`

Voluntarily ends the process's current time slice and returns `0` when it is
scheduled again. Preemption means this is not required for fairness, but it is
useful when a process has no useful work until another scheduler pass.

### Process and focus queries

These API 1.10 built-ins expose scheduler state without exposing firmware
structures:

- `unsigned narm_get_pid(void)` returns the caller's nonzero PID.
- `int narm_has_focus(void)` returns `1` only while the caller owns keyboard
  input and graphics, otherwise `0`.
- `int narm_get_run_mode(void)` returns the selected mode:
  `NARM_RUN_MODE_AUTO`, `NARM_RUN_MODE_FOREGROUND`, or
  `NARM_RUN_MODE_BACKGROUND`.
- `int narm_get_effective_run_mode(void)` resolves `AUTO` and returns
  `NARM_RUN_MODE_FOREGROUND` or `NARM_RUN_MODE_BACKGROUND`.
- `int narm_poll_system_event(void)` removes one process event, returning
  `NARM_EVENT_NONE` when empty. Events are `FOCUS_GAINED`, `FOCUS_LOST`,
  `CLOSE_REQUESTED`, and `MODE_CHANGED`.

Alt+F4 first queues `NARM_EVENT_CLOSE_REQUESTED`. The application has a short
grace interval to observe the event and return cleanly; the firmware then
terminates it regardless, so a process cannot refuse to close.

### `unsigned narm_millis(void)`

Returns the firmware millisecond counter as an unsigned 32-bit value. It wraps
modulo 2^32. Compute elapsed time with unsigned subtraction:

```c
unsigned start = narm_millis();
if ((unsigned)(narm_millis() - start) >= 1000u) { /* one second */ }
```

### `unsigned narm_micros(void)`

Returns the firmware microsecond counter as an unsigned 32-bit value. It also
wraps modulo 2^32; use unsigned subtraction.

### `unsigned narm_random_u32(void)`

Returns one firmware-provided pseudo/random 32-bit value. No application-side
seed or SDK random state is required.

### `int narm_sleep_ms(unsigned milliseconds)`

Waits for approximately the requested number of milliseconds while continuing
to service stop requests. Returns `0` on completion. Prefer this to a
busy delay.

### `void narm_exit(int status)`

Immediately terminates the application with `status`; it does not return.
Normal runtime cleanup still occurs. Returning an `int` from `main` is
equivalent for ordinary completion.

### `int narm_run_program(const char *path, unsigned storage)`

Requests a chain launch of another NARM image from `storage`, which must be
`NARM_STORAGE_LITTLEFS` (`0`) or `NARM_STORAGE_SD` (`1`). `path` must be a
NUL-terminated string in NARM-owned memory and may contain at most 255 bytes.
On success this call does not return: the firmware records the request,
performs the current program's normal cleanup, and then loads the requested
image. This replacement model avoids recursively entering one native program
from another. A negative service error is
returned if the request is rejected before the chain launch is committed.

### `int narm_spawn_program(const char *path, unsigned storage)`

Starts another NARM program while keeping the caller alive (API 1.11+). The
path and storage arguments follow `narm_run_program`. Returns the positive
child process ID on success, or a negative loader/service error on failure;
for example a missing file or insufficient memory/process slots. Loading is
deferred to the scheduler on the firmware stack, so filesystem and loader
operations cannot recursively run inside the caller's service.

The child receives screen and keyboard focus. A foreground-only parent is
suspended until focus returns; a background parent can continue running.
Alt+F2 switches between the parent, child and other applications. If the
focused child exits, its still-running parent receives focus automatically.
If loading fails, the caller keeps focus. FILEMGR uses this call to launch
programs without closing itself.

### `int narm_spawn_background(const char *path, unsigned storage)`

Starts another NARM program as a background process (API 1.21+, core service
`0x0013`, requests the file capability). Arguments, loading and return values
follow `narm_spawn_program`, but focus never moves: the caller keeps the
screen, keyboard and mouse, and the child is placed in background run mode so
it runs while unfocused (its voices play). The child's own
`narm_has_focus()` is 0 and `narm_get_run_mode()` reports
`NARM_RUN_MODE_BACKGROUND`. The user can still bring it forward with Alt+F2 or
the task list, or switch it back to foreground mode. When the child exits,
focus is unaffected and the caller is not notified; have the child report
through a file if the caller needs to know.

### `int narm_get_program_path(char *out, unsigned capacity, unsigned *storage_out)`

Copies this process's loaded program path, with a leading `/`, into an
application-owned writable buffer. Reports its source storage through
`storage_out`: `NARM_STORAGE_LITTLEFS` (`0`) or `NARM_STORAGE_SD` (`1`).
`capacity` includes the NUL terminator. Success returns the positive path
length in bytes excluding the NUL; a negative service error means the path
could not be copied without truncation or the supplied outputs were invalid.
Requires API 1.14+ (core service `0x0011`); no extra capability is requested.
This is a query, not a change to file-system working-directory semantics.
Programs can derive a resource directory from the returned path.

### USB storage mode (API 1.12+)

`narm_usb_storage_enable()` explicitly unmounts the internal FAT flash volume
from firmware and exposes it to the PC as a USB mass-storage drive. The caller
must be focused. While the mode is active, only the requesting NARM process is
scheduled and every NARM flash-file operation reports storage unavailable.

`narm_usb_storage_status()` returns `NARM_USB_STORAGE_DISABLED`, `ENABLED`,
`HOST_OWNED`, `EJECTED`, or `ERROR`. After copying files, safely eject the drive
on the PC and wait for `EJECTED`; `narm_usb_storage_disable()` then removes the
USB disk interface and remounts flash. Disable returns the busy service error
if the host has not ejected the volume. USB mass storage is absent and does no
work until one of these explicit enable requests is made.

### `float narm_sin(float value)` and `float narm_cos(float value)`

Return the single-precision sine or cosine of `value`, expressed in radians.
The firmware performs the operation using its native floating-point math
implementation. `narm.tch` also defines source-compatible `sin(value)` and
`cos(value)` macros that call these built-ins.

## Mouse built-ins (API 1.13+)

Include `narm.tch` and use the `NarmMouseState`, `NarmMouseMotion`, and
`NarmMouseEvent` structures declared there. These calls request mouse capability
bit 5 and discover interface `0x0101` version 1.0 through the stable API table.
The existing context layout and requirements of older programs are unchanged.

| Built-in | Behavior |
| --- | --- |
| `narm_mouse_get_state(&state)` | Current 640x480 physical screen coordinates, buttons, and flags. Returns zero on success. |
| `narm_mouse_poll_event(&event)` | Returns one event, zero when empty, or a negative service error. Keeps quick press/release transitions between application frames. |
| `narm_mouse_read_motion(&motion)` | Reads and clears raw `dx`, `dy`, and wheel deltas. Returns zero on success. Independent of polling events; movement is captured before the screen-edge clamp. |
| `narm_mouse_set_cursor_visible(0 or 1)` | Sets the focused application's cursor preference. Returns zero or a negative service error. |
| `narm_mouse_set_relative_mode(0 or 1)` | Freezes desktop coordinates and hides the cursor in relative mode. Raw movement continues; mode changes clear old events/motion. |
| `narm_mouse_dropped_events()` | Number of events discarded through overflow, reset on focus change. |

Positive `dx`/`dy` mean right/down. Wheel delta is zero for standard three-byte
PS/2 packets. Initialization negotiates IntelliMouse wheel mode and chooses the
packet length using the returned device ID. Basic mice retain three-byte
reports. Failed optional negotiation resets the device before basic-mode
fallback. Wheel counts reach both `event.wheel` and `motion.wheel`; reading
motion does not consume queued wheel events. Extra buttons are decoded if a
device selects ID 4; five-button Explorer mode is not explicitly requested.
Button bits are `NARM_MOUSE_BUTTON_LEFT`, `RIGHT`, `MIDDLE`, `BACK`, `FORWARD`.
State flags are `NARM_MOUSE_CONNECTED`, `FOCUSED`, `RELATIVE`, `CURSOR_VISIBLE`.
The visibility flag reflects connection and relative mode as well as preference.

Event `type` is a bitmask of `NARM_MOUSE_EVENT_MOVE`, `PRESS`, `RELEASE`, `WHEEL`,
`CONNECT`, `DISCONNECT`, and `RESYNC`; a report can contain several types.
`changed_buttons & buttons` identifies presses, and
`changed_buttons & ~buttons` identifies releases. Each event includes the current
position/buttons, raw deltas, and a wrapping microsecond timestamp.
Consecutive movement-only reports coalesce. The 32-event queue evicts movement
before button transitions; if discrete events alone overflow it, `RESYNC` supplies
the current buttons so applications can cancel drags and reconcile their state.

Background applications see neutral input: zero coordinates/buttons/motion,
connection status only, and an empty event queue. Cursor controls return busy
without focus. Focus loss or application exit resets cursor policy and relative
mode, and clears pending events/motion. Already-held buttons are suppressed on
focus gain until released. Output records must be in application writable memory;
invalid pointers are rejected before consuming input.

`examples/narmcc_mouse_test.tc` moves a square on left click, resizes it with
the wheel, toggles relative movement with R, and exits with Escape. The firmware keeps cursor rendering at
at most 60 Hz while input coordinates and deltas update on each mouse report.

## Keyboard built-ins

Key IDs are USB HID Keyboard/Keypad usage values, independent of whether the
physical keyboard is USB or PS/2. `narm.tch` defines `NARM_KEY_A` through
`NARM_KEY_Z`, Enter, Escape, Backspace, Tab, Space, F1-F12, arrows, and the
left/right Control, Shift, and Alt keys.

Event actions are `NARM_KEY_ACTION_PRESS`, `NARM_KEY_ACTION_RELEASE`, and
`NARM_KEY_ACTION_REPEAT`. Modifier bits are `NARM_KEY_MOD_SHIFT`,
`CONTROL`, `ALT`, `GUI`, `CAPS_LOCK`, and `NUM_LOCK`.

### `int narm_key_down(unsigned key)`

Queries the current state bitmap. Returns `1` while the HID key is held, `0`
while it is not held, or a negative service error. Use this for continuous
movement, games, and modifier state—not for text entry.

### `int narm_ps2_key_down(unsigned scan_code, unsigned extended)`

Queries the current key state using a legacy PS/2 Set-2 scan code. Pass `0`
for `extended` for ordinary codes and `1` for an `E0`-prefixed code. It returns
`1` while held, `0` while released, or a negative service error. This exists
for porting older applications such as FILEMGR and CALC; new programs should
prefer the transport-independent HID IDs accepted by `narm_key_down`.

### `int narm_next_key_event(unsigned *key, unsigned *action, unsigned *modifiers, unsigned *character)`

Removes the oldest normalized event from the focused application's queue.
Returns `1` when it wrote an event, `0` when the queue is empty, or a negative
service error. All four pointers must address writable NARM memory.

- `*key` receives the transport-independent HID key ID.
- `*action` receives press, release, or repeat.
- `*modifiers` receives the modifier bitmap at that event.
- `*character` receives the translated character code, or `0` if that key
  event has no text character.

“Normalized” means USB and PS/2 input have already been converted to the same
key IDs, action values, modifier bits, and character representation. For a
text editor, consume `character` on press/repeat. For a game, query
`narm_key_down` every frame. Both views come from the same organized keyboard
runtime and are intentionally available because they answer different needs.

```c
unsigned key, action, mods, ch;
while (narm_next_key_event(&key, &action, &mods, &ch) > 0) {
    if (action == NARM_KEY_ACTION_PRESS && key == NARM_KEY_ESCAPE)
        return 0;
    if ((action == NARM_KEY_ACTION_PRESS ||
         action == NARM_KEY_ACTION_REPEAT) && ch != 0) {
        /* append (char)ch to an input buffer */
    }
}
```

## Graphics model and data formats

There are two shared display surfaces:

| Surface | Resolution | Pixel format | Main use |
|---|---:|---|---|
| VGA4 | 640x480 | packed 4-bit firmware palette, indices 0-15 | terminal-like/high-resolution 2D |
| half-resolution | 320x240 | one-byte RGB332 | fast 2D and depth-tested 3D |

The foreground NARM program draws into firmware-owned buffers. Coordinates
outside the visible region are clipped. For half-resolution rendering only the
low eight bits of a color value are used.

RGB332 textures are stored row by row, with four one-byte pixels packed into
each `unsigned`. Each row occupies `(width + 3) / 4` words; row padding is
therefore significant when width is not divisible by four.

Masks and glyphs are one bit per pixel, row-major and MSB-first. Allocate at
least `(width * height + 31) / 32` words. A set bit draws the corresponding
pixel; a clear bit is transparent.

### VGA4 explicit functions

#### `int narm_clear(unsigned color_index)`

Fills the entire 640x480 VGA4 back buffer with palette index `0..15`.

#### `int narm_pixel(int x, int y, unsigned color_index)`

Writes one VGA4 pixel at `(x,y)` using palette index `0..15`.

#### `int narm_fill_rect(int x0, int y0, int x1, int y1, unsigned color_index)`

Fills the clipped rectangle whose inclusive corners are `(x0,y0)` and
`(x1,y1)`.

#### `int narm_line(int x0, int y0, int x1, int y1, unsigned color_index)`

Draws a clipped line including both endpoints.

#### `int narm_vga4_glyph(int x, int y, int width, int height, const unsigned *glyph, unsigned palette_index)`

Draws the set bits of a 1-bit glyph at `(x,y)` in palette index `0..15`; clear
bits leave the destination unchanged.

#### `int narm_present(void)`

Publishes the VGA4 back buffer to the display.

The VMCC-compatible aliases are `clearVga4`, `putPixelVga4`, `fillRectVga4`,
`drawLineVga4`, `putFontVga4`/`putGlyphVga4`, and `presentVga4`. They perform
the corresponding operation and discard its status.

### Half-resolution explicit functions

#### `int narm_half_clear(unsigned color)`

Begins a 320x240 frame: fills the shared RGB332 color buffer, advances the
depth-stamp generation so old depth does not affect the new frame, resets
renderer counters, and enables per-frame renderer scratch. Call this before
drawing each frame.

#### `int narm_half_clear_depth(void)` (optional firmware command 0x0009)

Starts a new depth pass without changing the completed RGB332 color image.
Check `renderStat(76)==0x44430001` before calling; older firmware returns zero.
It flushes earlier drawing, advances/wrap-clears depth stamps and invalidates
occlusion summaries, but preserves diagnostic flags/counters. Subsequent 3D
draws test depth against this pass only. It uses existing buffers, requires
foreground framebuffer ownership and takes no argument words. Ordinary frame
clearing/presentation and existing command meanings are unchanged.

#### `int narm_half_pixel(unsigned pixel_index, unsigned color)`

Writes one RGB332 pixel by linear index `y * 320 + x`. Valid visible indices
are `0..76799`.

#### `int narm_half_fill_rect(int x0, int y0, int x1, int y1, unsigned color)`

Fills an inclusive, clipped RGB332 rectangle.

#### `int narm_half_line(int x0, int y0, int x1, int y1, unsigned color)`

Draws a clipped RGB332 line including both endpoints.

#### `int narm_half_fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, unsigned color)`

Rasterizes a solid screen-space RGB332 triangle. This 2D call does not use the
3D transform.

#### `int narm_half_blit(int x, int y, int width, int height, const unsigned *texture)`

Copies a packed RGB332 texture to `(x,y)`, with display clipping. `width` and
`height` must be positive and `texture` must cover every padded source row.

#### `int narm_half_blit_masked(int x, int y, int width, int height, const unsigned *texture, const unsigned *mask)`

Performs the same blit, but writes only texels whose corresponding 1-bit mask
bit is set.

#### `int narm_half_glyph(int x, int y, int width, int height, const unsigned *glyph, unsigned color)`

Draws set bits from a 1-bit glyph in one RGB332 color. Clear bits are
transparent.

#### `int narm_half_present(void)`

Flushes pending renderer work and publishes the 320x240 buffer through the
firmware's display path.

The compatibility aliases are:

| Alias | Exact explicit operation |
|---|---|
| `clearBuffer(color)`, `clear(color)` | `narm_half_clear` |
| `putPixel(index,color)` | `narm_half_pixel` |
| `fillRect2D(...)` | `narm_half_fill_rect` |
| `fillRect2DTex(...)` | `narm_half_blit` |
| `fillRect2DTexMasking(...)` | `narm_half_blit_masked` |
| `putFont(...)`, `putGlyph(...)` | `narm_half_glyph` |
| `drawLine(...)` | `narm_half_line` |
| `fillTri(...)` | `narm_half_fill_triangle` |
| `drawBuffer()`, `present()` | `narm_half_present` |

A normal frame is:

```c
clearBuffer(0x03);
fillRect2D(20, 20, 120, 80, 0xe0);
drawLine(0, 0, 319, 239, 0xff);
drawBuffer();
```

## 3D graphics built-ins

All projected functions draw into the shared 320x240 RGB332 color buffer and
shared depth/stamp buffers. Begin the frame with `clearBuffer` and end it with
`drawBuffer`.

### Transform layout

Every projected function receives `const float *transform`, pointing to 18
floats:

| Index | Meaning |
|---:|---|
| `0..3` | camera X row: `cx=x*m[0]+y*m[1]+z*m[2]+m[3]` |
| `4..7` | camera Y row: `cy=x*m[4]+y*m[5]+z*m[6]+m[7]` |
| `8..11` | camera Z row: `cz=x*m[8]+y*m[9]+z*m[10]+m[11]` |
| `12` | horizontal focal scale |
| `13` | vertical focal scale |
| `14` | screen center X, normally `160` |
| `15` | screen center Y, normally `120` |
| `16` | near clipping plane; must be positive |
| `17` | far plane; enabled only when greater than the near plane |

Projection is `sx=center_x + cx*focal_x/cz` and
`sy=center_y - cy*focal_y/cz`. Polygons are clipped against near/far Z and the
screen. Smaller computed depth wins.

An identity-camera starting point is:

```c
float camera[18] = {
    1,0,0,0,  0,1,0,0,  0,0,1,0,
    260,260,160,120, 0.1,1000
};
```

### Screen-space Gouraud triangle

#### `void fillTriGouraud(...)`

Accepts three screen-space `(x,y,z,color)` vertices. It depth-tests and
interpolates RGB332 color over the triangle. `z` is the renderer's unsigned
depth value; smaller values are nearer. This call does not use a transform.

### Flat projected primitives

#### `void fillTri3DZ(..., unsigned color, const float *transform)`

Transforms, clips, projects, depth-tests, and fills one 3D triangle in a single
RGB332 color.

#### `void fillQuad3DZ(..., unsigned color, const float *transform)`

Does the same for four ordered vertices. The quad must describe a consistent
perimeter rather than a crossing/bow-tie order.

### Gouraud projected primitives

#### `void fillTri3DGouraudZ(..., color0, ..., color2, const float *transform)`

Projects a triangle and perspective/depth rasterizes it while interpolating
the three vertex RGB332 colors.

#### `void fillQuad3DGouraudZ(..., color0, ..., color3, const float *transform)`

The four-vertex equivalent.

`fillTri3DShadedZ` is an exact alias of `fillTri3DGouraudZ` and
`fillQuad3DShadedZ` is an exact alias of `fillQuad3DGouraudZ`.

### Textured projected primitives

#### `void fillTri3DTexZ(...)`

Each vertex supplies `(x,y,z,u,v)`. The function projects and depth-tests a
packed RGB332 texture. Ordinary `u,v` values are in texel coordinates.

#### `void fillQuad3DTexZ(...)`

The four-vertex version of `fillTri3DTexZ`.

#### `void fillQuad3DTexZTiled(...)`

Like the textured quad, but input `u,v` are tile units: the runtime multiplies
U by texture width and V by texture height before sampling. For example U=2
spans two texture repetitions when U wrapping is enabled.

#### `void fillTri3DTexZMask(..., const unsigned *mask)`

Textured triangle with a one-bit-per-texel mask. Clear mask bits are
transparent and do not write color/depth.

#### `void fillQuad3DTexZMask(..., const unsigned *mask)`

The masked four-vertex equivalent.

`fillTri3DTexZMasked` and `fillQuad3DTexZMasked` are exact spelling aliases of
the corresponding `...Mask` functions.

For all textured projected calls, `width` and `height` must be positive,
`texture` must use the padded packed-row layout described above, and `flags`
uses these bits:

| Flag | Meaning when set |
|---:|---|
| `0x001` | wrap U; otherwise clamp U |
| `0x002` | wrap V; otherwise clamp V |
| `0x100` | cull polygons with positive signed screen area |
| `0x200` | cull polygons with negative signed screen area |

Do not set both culling bits unless the intent is to reject all non-degenerate
polygons. Select the culling sign that matches the application's vertex order.

### Synchronous textured lists and conservative occlusion

`int drawTexturedList(const unsigned *commands, unsigned count, const float *transform, unsigned mode)`
uses video command `0x020b`. Each command is seven words: packed XYZUV vertex
pointer, RGB332 texture pointer, optional one-bit mask pointer, width, height,
textured flags and vertex count (3 or 4). The list is fully prevalidated before
drawing and consumed synchronously; at most 256 commands may be submitted.
Keep caller-owned inputs immutable until return. Success returns zero.

Worker modes remain `0` immediate, `1` single-core tiled and `2` dual-core tiled
(single-core fallback when Core 1 is offline). Firmware advertising
`renderStat(70)==0x43550001` additionally accepts mode bit `0x100` for
conservative depth occlusion in tiled modes: `257` or `258`. Mode `256` and
unknown bits are rejected. This bit is separate from the similarly numbered
sampler-diagnostic bit in `renderStats`; it does not enable diagnostics.

Occlusion summaries use actual fully covered 16x4-pixel depth cells from
completed tiled work, including masks' real holes. A candidate is rejected
only when every cell covering its conservative raster bounds proves that no
candidate pixel can pass the existing strict depth test. Uncertain numeric
bounds or incomplete coverage retain normal rendering. Equal-depth order,
UV/mask behavior and per-pixel depth arithmetic are unchanged; there is no
sorting, extra depth prepass or translucent blending. Transformation, clipping
and gradient preparation are still required before this triangle-level test.

The summary is private PSRAM state, invalidated when depth is cleared or its
buffer/frame identity changes. Native draw calls join workers before return.
Optional counters `71..75` report tested triangles, occluded triangles, summary
cell checks, fully covered cells published and unknown numeric bounds. They
are collected only with detailed flag `0x200`; reserved public IDs `60..64`
remain zero. Ordinary rendering adds no optional profiling clocks/counters.

Build 26's firmware is based on Build 24, without Build 25's retained mesh
experiment. Its `67..69` probes remain unsupported/zero; the compiler's optional
mesh builtin below is not a promise that every firmware exposes that service.

### Retained/indexed textured records

#### `int drawTexturedMesh(const unsigned *mesh, const unsigned *ranges, unsigned range_count, const float *transform, unsigned mode)`

Submits reusable caller-owned triangle or quad records through video command
`0x020c`. It does not register a firmware object or retain pointers between
calls. Guard this optional command with `renderStat(67) == 0x4d530001`; the
existing graphics APIs and interface-table layout are unchanged.

`mesh` is eight consecutive 32-bit words:

| Word | Meaning |
|---:|---|
| `0` | pointer to the record array |
| `1` | number of records |
| `2` | record stride in bytes |
| `3` | vertices per record: `3` or `4` |
| `4` | byte offset of the record's unsigned material index |
| `5` | optional pointer to canonical `unsigned short` vertex indices; `0` disables indexing |
| `6` | pointer to the material array |
| `7` | number of materials |

Each record begins with `vertex_count` packed binary32 `(x,y,z,u,v)` tuples.
The material index selects a six-word material:

| Word | Meaning |
|---:|---|
| `0` | packed RGB332 texture pointer |
| `1` | optional packed mask pointer; `0` means opaque |
| `2`, `3` | positive texture width and height |
| `4` | existing textured-primitive wrap/clamp and culling flags |
| `5` | enabled: exactly `0` or `1` |

`ranges` contains `range_count` two-word pairs: `first_record, record_count`.
Ranges are processed in supplied order, including repeated or overlapping
ranges; records within each range are ascending. No sorting or mesh reduction
is performed. There may be at most 256 ranges and at most 256 raw records in
their combined counts, including records with disabled materials.

If indexing is enabled, the index array contains one 16-bit entry per corner
of every record. For record `r`, corner `c`, read
`index[r * vertex_count + c]`. Its canonical source is record
`index / vertex_count`, corner `index % vertex_count` in this same record
array. Only XYZ comes from that source; UV always comes from the submitted
record's own corner. Shared positions can therefore retain different UV seams
and materials. The per-call transformed-position cache is reset for each
transform/submission; there is no cross-call cache lifetime obligation.

For a nonempty selection, records must number `1..16384`, materials `1..512`,
and the total vertex-ordinal count must not exceed 65536. Stride and material
offset must be multiples of four, the material index must follow all packed
vertices and fit within the stride, and all storage sizes must fit 32-bit
arithmetic. Descriptors, records, materials, textures and masks require aligned
readable NARM-owned storage; indices require two-byte alignment. All selected
record XYZUV values and referenced canonical XYZ values must be finite, even
for disabled materials. Referenced material indices and enabled bits are
checked; texture/mask storage and dimensions are checked only for referenced
enabled materials. Texture and mask rows use the existing padded packed-row
layouts.

`transform` is the standard 18-float transform: all elements must be finite and
the near plane must be positive. `mode` selects `0` immediate rendering,
`1` single-core tiled rendering, or `2` dual-core tiled rendering (single-core
fallback if Core 1 is offline). Tiled modes require available renderer scratch.
The complete selected input is validated before drawing, and the synchronous
call finishes/joins its workers before returning. Keep every input immutable
until return; it may be changed or released immediately afterward.

The return value is the number of enabled records submitted (`0..256`), not the
number surviving clipping, culling or masking. Empty selections return `0`
without requiring backing record/material/index arrays: the mesh header and
transform must still be readable, the transform and mode valid, and any range
array and range bounds valid. Zero-length ranges are permitted. A nonempty
all-disabled selection still validates its selected geometry, then returns
`0` without drawing. Invalid arguments return `-2`; unavailable capability or
buffers return `-3`; missing graphics ownership or busy/unavailable tiled
scratch returns `-4`. A missing video-submit interface returns `-1`. Do not
assume a later execution error rolls back pixels already drawn.

`renderStat(68)` reports actual XYZ transforms and `renderStat(69)` reports
canonical-position cache hits. These optional counters are collected only
with `renderStats` flag `0x200`, accumulate until the next half-resolution
clear, and are not frame-time measurements. Normal `renderStats(0)` rendering
does not run their per-corner counter logic. Statistics IDs `60..64` remain
reserved and unchanged.

### Packed terrain batches

#### `void fillPackedTerrainMeshList(int head, const unsigned *p0, const unsigned *p1, const int *next, unsigned mesh_limit, const float *config, const unsigned **top_textures, const unsigned **bottom_textures, const unsigned **side_textures, const float *transform)`

Walks a linked list of compact axis-aligned terrain faces and submits visible
faces as tiled, depth-tested textured quads. It is intended for voxel/chunk
renderers that would otherwise make one firmware call per face.

- `head` is the first record index; a negative value means an empty list.
- `p0`, `p1`, and `next` each contain at least `mesh_limit` elements.
- `next[i]` is the next record or a negative terminator. Traversal is capped at
  `mesh_limit`, and `mesh_limit` must be `1..65536`.
- `p0` packs `x0` in bits `0..6`, `z0` in `7..13`, `y0` in `14..19`, face in
  `20..25`, and block/texture ID in `26..29`.
- `p1` packs the inclusive maximum X/Z/Y fields in the same low positions;
  the renderer adds one to form the upper edge.
- face values are `1` top, `2` bottom, `4` negative Z, `8` positive Z,
  `16` negative X, and `32` positive X.
- `config[0..5]` is `x_offset, z_offset, scale, camera_x, camera_y, camera_z`;
  `scale` must be positive. Camera position is used for face-side rejection.
- each texture table contains 16 pointers indexed by the four-bit block ID.
  Top and bottom use their respective tables; all four sides use
  `side_textures`. Every texture is a packed 16x16 RGB332 texture.
- `transform` uses the standard 18-float layout.

### Renderer statistics

#### `void renderStats(unsigned enabled)`

Enables or disables collection of shared renderer counters for subsequent
work. This is a diagnostic switch, not a frame-present operation. Zero disables
diagnostics; extended collection flags include `0x200` for detailed pixel/cache
counters and `0x400` for stage timing. These diagnostic modes add overhead.

#### `unsigned renderStat(unsigned index)`

Returns one counter:

| Index | Counter |
|---:|---|
| `0` | triangles submitted |
| `1` | triangles culled |
| `2` | triangles rasterized |
| `3` | pixels tested |
| `4` | pixels written |
| `5` | depth rejects |
| `6` | fast untouched words |
| `7` | fast current words |
| `8` | quads submitted |
| `9..18` | extended span/sampler diagnostics |
| `19..66` | existing sampler/tile/stage protocols and diagnostics (`60..64` reserved, zero) |
| `67` | retained/indexed mesh protocol: `0x4d530001` |
| `68` | actual XYZ transforms, with detailed collection flag `0x200` |
| `69` | canonical-position cache hits, with detailed collection flag `0x200` |

The normal production firmware may compile the legacy per-pixel counters
`0..8` out for speed, in which case those values remain zero even after
`renderStats(1)`. Feature-protocol queries do not require counter collection.

## Audio built-ins

Audio interface 2.0 (firmware API 1.20). A program owns its voices.

- **The voice table.** The program keeps an array of `struct NarmAudioVoice`
  in its own memory (any number up to `NARM_AUDIO_MAX_VOICES`, 64) and
  registers it once.
- **The mixer.** The firmware's mixer on Core 1 reads every voice of every
  registered table at each 128-frame block (2.67 ms at 48 kHz). It
  interpolates each voice at its rate, ramps its gains across the block, sums
  the voices and sends the result to the DAC.
- **No firmware buffers.** The firmware reserves no voices and no sample
  memory, and it has no WAV streaming of its own.
- **Interface 1.x was removed.** Images built for it no longer load (the
  loader rejects their import).

| Field | Who writes it | Meaning |
| --- | --- | --- |
| `samples` | program | Signed 16-bit PCM, interleaved when stereo, in the program's code or data |
| `frames` | program | Frames in `samples`, 1 to 2^24 |
| `channels` | program | 1 or 2 |
| `loop_start`, `loop_end` | program | Loop region in frames; `loop_end` 0 plays once to `frames` |
| `rate` | program | Source frames per output frame (pitch): `source_hz / 48000`, 0 to 8 |
| `gain_left`, `gain_right` | program | 0 to 4, ramped across a block |
| `start`, `start_frame` | program | Increment `start` to (re)start at `start_frame` |
| `stop` | program | Increment to stop (fades out over one block) |
| `state` | mixer | `NARM_AUDIO_VOICE_IDLE`, `_PLAYING`, `_ENDED` or `_REJECTED` |
| `position`, `fraction` | mixer | Current frame and sub-frame position (Q32) |
| `seen_start`, `seen_stop` | mixer | The last `start` and `stop` the mixer applied |
| `applied_left`, `applied_right` | mixer | Gains applied at the end of the last block |

**Changing a voice.** `rate` and the gains can be written at any time: the
next block uses them. Every field is a 32-bit word, so a single write is
never torn. To start a sound:

1. Set `samples`, `frames`, `channels`, the loop fields and `start_frame`.
2. Increment `start`.

**Checks.** Every block the mixer checks each playing voice. A voice is
rejected (`state` 3) and plays nothing when:

- its sample range does not lie inside the program's text, data or fast
  data;
- its channel count or loop region is invalid;
- its position is past the end;
- its rate is outside 0 to 8.

A rejected voice can only silence that program's own sound.

**Timing.** A change is heard about 20–25 ms after the write. The mixer keeps
only 1024 frames queued ahead of the DAC.

**Limits.** At most `NARM_AUDIO_MAX_MIXED_VOICES` (48) voices are mixed per
block across all programs. Further playing voices wait in place.

**Lifetime.** Samples must stay valid while their voice plays. The firmware
unregisters a program's table, and waits for the mixer to leave it, before
the program's memory is released.

**Volume and focus.** The program's volume (Alt+F5/Alt+F6 or the terminal's
`AUDIO_VOLUME <pid> [percent]`) scales its whole table. A foreground-only
program's table is paused while it is unfocused: voices keep their positions.

### `unsigned narm_audio_status(void)`

Returns a status bitmap:

- bit `NARM_AUDIO_RUNTIME_READY` (`1`): the mixer is initialized;
- bit `NARM_AUDIO_OUTPUT_READY` (`2`): the I2S output is running.

### `int narm_audio_ready(void)`

Returns `1` when both status bits are set; otherwise `0`.

### `int narm_audio_voices(struct NarmAudioVoice *table, unsigned count)`

Registers the program's voice table, replacing any previous one, or
unregisters it when `count` is `0`.

- The table must lie in the program's data or fast data, not on its stack,
  and `count` must be at most `NARM_AUDIO_MAX_VOICES`.
- Returns `0`, or a negative service error. The call requires the program to
  be running and active.

### `unsigned narm_audio_underruns(void)`

Returns the cumulative count of output blocks the mixer missed while a voice
was playing. An internal-flash write can stall Core 1 for longer than the
21 ms lead.

### Helpers and streaming: `sdk/narm_audio.tch`

- **Voice helpers:**
  - `aud_play()` plays a sound once, and `aud_loop()` loops it;
  - `aud_stop()` stops it;
  - `aud_set_pitch()` (in hertz) and `aud_set_gain()` set live values;
  - `aud_playing()` reports whether it still plays.
- **WAV streaming.** `struct AudWavStream` streams an uncompressed PCM WAV
  (8/16/24/32-bit integer, mono or stereo) from SD or flash. One looping
  voice plays over a ring buffer the program provides.
  - `aud_wav_open()` parses the file.
  - `aud_wav_start()` starts or seeks.
  - `aud_wav_pump()` must be called every frame. It tops the ring up one
    chunk per file read.
  - `aud_wav_pause()` fades to silence and holds the position.
  - `aud_wav_frame()` reports the file frame now playing, and
    `aud_wav_stop()` stops.

  Each file read costs milliseconds, so use a ring of 0.5–1 s and chunks of
  several thousand frames.

Example: a looping tone that glides down an octave, and a one-shot on the
right channel.

```c
#include "narm.tch"
#include "narm_audio.tch"

short square[48];
short burst[16000];
struct NarmAudioVoice voices[2];

int main(void)
{
    unsigned i;
    if (!narm_audio_ready()) return 10;
    for (i = 0; i < 48; ++i) square[i] = i < 24 ? 6000 : -6000;
    for (i = 0; i < 16000; ++i) burst[i] = ((i / 20) & 1) ? 12000 : -12000;
    if (narm_audio_voices(&voices[0], 2) != 0) return 11;
    aud_loop(&voices[0], &square[0], 48, 1, 48000.0f, 0.5f, 0.5f);
    aud_play(&voices[1], &burst[0], 16000, 1, 16000.0f, 0.0f, 1.0f);
    for (i = 0; i < 100; ++i) {
        aud_set_pitch(&voices[0], 48000.0f * (1.0f - (float)i * 0.005f));
        narm_sleep_ms(10);
    }
    while (aud_playing(&voices[1])) narm_yield();
    aud_stop(&voices[0]);
    narm_sleep_ms(20);
    return narm_audio_voices(&voices[0], 0);
}
```

## File I/O built-ins

Storage IDs are `NARM_STORAGE_LITTLEFS` (`0`) and `NARM_STORAGE_SD` (`1`).
Paths are NUL-terminated NARM strings no longer than 255 characters. NARM
programs use bytes and ordinary pointers; no Arduino `File` or SdFat object is
exposed.

Boolean-style operations return `1` for success/true and `0` for
failure/false. Detailed operations use these file-layer errors:

| Value | Meaning |
|---:|---|
| `-1` | invalid path, storage ID, size, or pointer argument |
| `-2` | storage is unavailable or could not be mounted |
| `-3` | file was not found/openable for reading |
| `-4` | file could not be opened for writing |
| `-5` | seek failed |
| `-6` | filesystem read/write/size error |

### `int narm_storage_mount(unsigned storage)`

Ensures the selected storage is ready. Returns `1` when ready and `0` on
failure.

### `int narm_file_exists(const char *path, unsigned storage)`

Returns `1` if the path exists, otherwise `0`.

### `int narm_file_create(const char *path, unsigned storage)`

Creates or truncates a regular file. Returns `1` on success, `0` on failure.

### `int narm_file_delete(const char *path, unsigned storage)`

Deletes a regular file. Returns `1` on success, `0` on failure.

### `int narm_file_rename(const char *from, const char *to, unsigned storage)`

Renames/moves one path within the same storage. Returns `1` on success, `0` on
failure.

### `int narm_file_size(const char *path, unsigned storage, unsigned *size_out)`

Writes the byte length to `*size_out`. Returns `0` on success or a negative
file error. `size_out` is set only on success.

### `int narm_file_read(const char *path, void *buffer, unsigned file_offset, unsigned byte_count, unsigned storage)`

Opens the file, seeks to the byte offset, reads up to `byte_count` bytes, and
closes it. Returns the actual number of bytes read (possibly less at EOF) or a
negative file error. A zero-byte request returns `0`.

### `int narm_file_write(const char *path, const void *buffer, unsigned file_offset, unsigned byte_count, unsigned storage)`

Opens or creates the file without truncating an existing file, seeks to the
byte offset, writes up to `byte_count` bytes, and closes it. Returns the actual
number of bytes written or a negative file error. Use `narm_file_create` first
when truncation is required. A zero-byte request returns `0`.

### `int narm_dir_make(const char *path, unsigned storage)`

Creates a directory. Returns `1` on success, `0` on failure.

### `int narm_dir_delete(const char *path, unsigned storage)`

Removes a directory using the underlying filesystem's normal rules (normally
it must be empty). Returns `1` on success, `0` on failure.

### Open files

```c
int narm_file_open(const char *path, unsigned flags, unsigned reserve_bytes);
int narm_file_read_open(int handle, void *buffer, unsigned file_offset, unsigned byte_count);
int narm_file_write_open(int handle, const void *buffer, unsigned file_offset, unsigned byte_count);
int narm_file_sync(int handle);
int narm_file_close(int handle);
```

The calls above open and close the file every time, about 9 ms on the SD card.
These keep it open; use them for many small or scattered accesses. SD card
only, at most 4 open files per program and 8 in all. Needs firmware API 1.23.

- `flags`: `NARM_OPEN_READ`, `NARM_OPEN_WRITE`, `NARM_OPEN_CREATE` (make it if
  missing), `NARM_OPEN_EMPTY` (discard the old contents).
- `reserve_bytes`: 0, or a size to reserve in one piece, with WRITE, CREATE and
  EMPTY. The file then has that size. -7 if the card has no such free piece.
- `narm_file_open` returns a handle above 0, or a negative error. The others
  return as `narm_file_read` and `narm_file_write` do, or 0 for sync and close.
- Path calls see the new size of a file only after a sync or close.
- While a file is open, path calls cannot delete, rename, recreate or write it,
  and a file open for writing cannot be opened again.
- -2 means the card was mounted again: close the handle and open the file again.
- Files still open when the program ends are closed by the firmware.

### `int narm_dir_entry(const char *path, unsigned index, char *name_out, unsigned name_capacity, unsigned *name_length_out, unsigned *type_out, unsigned storage)`

Reads directory entry `index` in filesystem enumeration order.

- returns `1` for a complete name;
- returns `2` when the name was truncated to fit;
- returns `0` when the directory/index does not exist;
- returns a negative file error on failure;
- writes a NUL terminator when `name_capacity` is nonzero;
- writes the number of copied characters (not including NUL) to
  `*name_length_out`;
- writes `NARM_FILE_ENTRY` (`0`) or `NARM_DIRECTORY_ENTRY` (`1`) to
  `*type_out`;
- accepts a maximum `name_capacity` of 4096.

The compatibility macros are exact storage-specialized wrappers:

| SD | Flash | Operation |
|---|---|---|
| `sdMount()` | `narm_storage_mount(NARM_STORAGE_FLASH)` | mount/readiness |
| `sdFileExists` | `fsFileExists` | exists |
| `sdFileMake`, `sdFileCreate` | `fsFileMake`, `fsFileCreate` | create/truncate |
| `sdFileDelete` | `fsFileDelete` | delete |
| `sdFileSize` | `fsFileSize` | size |
| `sdFileReadBytes` | `fsFileReadBytes` | offset byte read |
| `sdFileWriteBytes` | `fsFileWriteBytes` | offset byte write |
| `sdDirMake` | `fsDirMake` | create directory |
| `sdDirDelete` | `fsDirDelete` | remove directory |

There is intentionally no `fsMount()` macro; call
`narm_storage_mount(NARM_STORAGE_FLASH)` when explicit flash readiness is
needed. `NARM_STORAGE_LITTLEFS` remains an alias for source compatibility.
Directory enumeration uses `narm_dir_entry` directly.

Example:

```c
#include "narm.tch"

int main(void)
{
    char message[] = "NARM file I/O\n";
    char copy[32];
    unsigned size = 0;
    int count;

    if (!narm_storage_mount(NARM_STORAGE_LITTLEFS)) return 20;
    if (!narm_file_create("/example.txt", NARM_STORAGE_LITTLEFS)) return 21;
    count = narm_file_write("/example.txt", message, 0,
                            sizeof(message) - 1,
                            NARM_STORAGE_LITTLEFS);
    if (count != (int)(sizeof(message) - 1)) return 22;
    if (narm_file_size("/example.txt", NARM_STORAGE_LITTLEFS, &size) < 0)
        return 23;
    count = narm_file_read("/example.txt", copy, 0, size,
                           NARM_STORAGE_LITTLEFS);
    if (count != (int)size) return 24;
    return 0;
}
```

## Complete built-in name index

This index is useful when auditing whether a name is a compiler built-in or an
ordinary user function.

- Core: `narm_yield`, `narm_millis`, `narm_micros`, `narm_random_u32`,
  `narm_sleep_ms`, `narm_exit`, `narm_run_program`, `narm_spawn_program`, `narm_spawn_background`, `narm_get_program_path`, `narm_sin`, `narm_cos`,
  `narm_get_pid`, `narm_has_focus`, `narm_get_run_mode`,
  `narm_get_effective_run_mode`, `narm_poll_system_event`, `vmByteAddress`.
- Keyboard: `narm_key_down`, `narm_next_key_event`, `narm_ps2_key_down`.
- VGA4: `narm_clear`, `narm_pixel`, `narm_fill_rect`, `narm_line`,
  `narm_present`, `narm_vga4_glyph`, `clearVga4`, `putPixelVga4`,
  `fillRectVga4`, `drawLineVga4`, `presentVga4`, `putFontVga4`,
  `putGlyphVga4`.
- RGB332 2D: `narm_half_clear`, `narm_half_pixel`, `narm_half_fill_rect`,
  `narm_half_line`, `narm_half_fill_triangle`, `narm_half_blit`,
  `narm_half_blit_masked`, `narm_half_glyph`, `narm_half_present`,
  `clearBuffer`, `clear`, `putPixel`, `fillRect2D`, `fillRect2DTex`,
  `fillRect2DTexMasking`, `putFont`, `putGlyph`, `drawLine`, `fillTri`,
  `drawBuffer`, `present`.
- 3D: `fillTriGouraud`, `fillTri3DZ`, `fillQuad3DZ`,
  `fillTri3DGouraudZ`, `fillTri3DShadedZ`, `fillQuad3DGouraudZ`,
  `fillQuad3DShadedZ`, `fillTri3DTexZ`, `fillQuad3DTexZ`,
  `fillQuad3DTexZTiled`, `fillTri3DTexZMask`, `fillTri3DTexZMasked`,
  `fillQuad3DTexZMask`, `fillQuad3DTexZMasked`,
  `fillPackedTerrainMeshList`, `renderStats`, `renderStat`.
- Audio: `narm_audio_status`, `narm_audio_ready`, `narm_audio_voices`,
  `narm_audio_underruns`.
- Files: `narm_storage_mount`, `narm_file_exists`, `narm_file_create`,
  `narm_file_delete`, `narm_file_rename`, `narm_file_size`, `narm_file_read`,
  `narm_file_write`, `narm_dir_make`, `narm_dir_delete`, `narm_dir_entry`.

The `sd*` and `fs*` names in `narm.tch` are preprocessor macros over the file
built-ins, not separate ABI calls.

## Program design patterns

### Interactive graphical loop

```c
#include "narm.tch"

int main(void)
{
    int x = 160;
    for (;;) {
        unsigned key, action, mods, ch;
        while (narm_next_key_event(&key, &action, &mods, &ch) > 0)
            if (action == NARM_KEY_ACTION_PRESS &&
                key == NARM_KEY_ESCAPE) return 0;

        if (narm_key_down(NARM_KEY_LEFT) > 0)  --x;
        if (narm_key_down(NARM_KEY_RIGHT) > 0) ++x;

        clearBuffer(0x00);
        fillRect2D(x - 5, 115, x + 5, 125, 0xff);
        drawBuffer();
        narm_sleep_ms(16);
    }
}
```

### Long computation

Native loops are preempted by the scheduler and no longer need cooperative
safepoints for multitasking. Use `narm_yield()` when no work is currently
available, and use `narm_sleep_ms()` for timed waits. Never replace a sleep
with a huge empty loop.

### Asset loading

Use `narm_file_size` to validate an asset before reading, then read it into a
fixed application buffer. Check that the returned byte count equals the
expected length. Firmware pointer validation prevents passing framebuffer or
arbitrary firmware addresses; asset destinations must be application memory.

### Choosing a graphics API

- Use VGA4 for high-resolution palette graphics and text-like interfaces.
- Use RGB332 2D for fast sprites, software UI, and compatibility with VMCC
  drawing code.
- Use projected 3D calls when the firmware should handle transform, clipping,
  depth, texture sampling, and rasterization.
- Use the packed terrain batch only for its documented compact axis-aligned
  face format.

## Tests and examples

Useful source examples in this package include:

- `narmcc_control_flow_test.tc`: computation, recursion, globals, BSS, and a
  relocated data pointer; returns `42`.
- `narmcc_video_test.tc`: obvious VGA4 visual output.
- `narmcc_keyboard_test.tc`: event input, modifiers, continuous key state, and
  Escape exit.
- `narmcc_audio_test.tc`: two voices of a program-owned table, a live pitch glide
  and a one-shot.
- `narmcc_file_io_test.tc`: flash create/write/size/read/rename/enumerate/
  remove workflow.
- `narmcc_usb_storage_test.tc`: API 1.12 mass-storage mode built-ins and imports.
- `narmcc_language_test.tc`: types, layout, callbacks, aggregates, arithmetic,
  calls, and hardware floating point.

Run the deterministic compiler regression suite with:

```powershell
python .\narmcc_tests.py
```

The indexed-mesh call-lowering regression additionally requires Unicorn:

```powershell
python .\narmcc_mesh_execution_tests.py --compiler .\narmcc.exe
```

It executes 48 Thumb probes covering all five `drawTexturedMesh` argument
words, modes, return values and missing-interface handling at `-O0..-O3`, and
checks invalid pointer types/arity. It is a compiler-boundary diagnostic, not
an RP2350 firmware or game emulator.

For backend work, `narmcc_gcc_oracle.py` compiles
`narmcc_gcc_reference.c` for Cortex-M33 at `-O2`, disassembles GCC and NARMCC
output, and compares the instruction families used for narrow loads/stores,
signed/unsigned arithmetic, remainder, shifts, comparisons, bit-fields,
conversions, and FPU operations. GCC is only a development oracle; ordinary
NARMCC compilation requires no Arm GCC installation.

The firmware's independent `native_image_tests` validator also accepts and
checks generated `.narm` images.

## Source of truth and compatibility

`narm.tch` is the authoritative public declaration header. This manual
documents API 1.14. When adding a firmware interface, update the ABI definition,
runtime implementation, NARMCC built-in lowering, `narm.tch`, regression tests,
and this manual together. Applications should call declared built-ins rather
than copying context-table offsets or firmware implementation details.
