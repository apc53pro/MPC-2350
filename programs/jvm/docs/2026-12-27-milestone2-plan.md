# JVM milestone 2 (the VM on the board) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `java.narm` runs hello world on the MPC-2350 with the real Java 8 library, and measures how fast bytecodes and swapping are there.

**Architecture:** the VM's sources stay shared with the PC. A second platform layer in `src/board/` talks to the firmware's existing services. The classes most programs need are in flash inside `java.narm`; everything else comes from the SD card. The interpreter, new objects and thread stacks use on-chip memory.

**Tech Stack:** C11, Arduino-Pico's Arm GCC through Half-Life's `build_narm.py`, Python 3.14, the Unicorn emulator through Half-Life's `narm_emu.py`, Zulu 8 for the class library.

**Spec:** `programs/jvm/docs/2026-12-27-jvm-design.md`. The state of the VM: `docs/milestone1-results.md`.

## What a trial showed

On 2026-12-27 a throwaway build outside the project ran the unchanged VM sources as a `.narm` in the emulator. **Nothing has run on the board.**

| | |
|---|---|
| VM code | 170 KB, of which 19 KB is the interpreter and page lookup |
| Classes hello world loads | 206, 778 KB |
| Classes hello world and 20 test programs load | about 770, 2.3 MB |
| Hello world, start to end | 54 million instructions, mostly reading classes |
| Simple bytecodes in a loop | about 17 instructions each |
| A method call | about 700 instructions |
| C stack | 5.7 KB in the tests, plus 248 bytes for each superclass in a long chain |
| `rt.jar` | 61 MB with a 1.9 MB directory |

- 25 of 26 programs printed the same as on the PC, once two C library functions were replaced. `Library` stopped at a class from `jsse.jar`, which the trial did not include.
- Those two are why this plan has its own `double.c`. Half-Life's `double` division treats tiny numbers as zero, and its square root is only `float`. Exact versions agreed with the PC's processor on 20 million mixed values.
- The VM worked when its memory was only aligned to 32 bytes, which is all the firmware promises. A PC build that traps misaligned accesses ran 25 programs without one.
- **Estimate for the board:** 4 to 18 million bytecodes per second, and about a second to start hello world. The emulator does not model PSRAM delays, so the board decides.

## Global Constraints

- All paths are relative to `MPC-2350_Firmware/programs/jvm/` unless they start with `/` (the SD card) or `programs/`.
- No firmware change and no FPGA change. The open-file service is not used, and approving it is a separate decision.
- Nothing outside `programs/jvm/` changes. `programs/hl1/tools/build_narm.py` and `narm_emu.py` are imported as they are.
- The PC build keeps passing in all its settings: 78 of 78 normally, 77 of 77 under stress.
- No `malloc` and no C library in the board build. Variables in on-chip memory cannot be `static`.
- The flash block (code and read-only data) stays under 7.4 MB. Data in PSRAM stays under 7,000 KB, so that `java.narm` also starts from FILEMGR.
- On-chip memory: at most 256 of the 364 KB, because the OpenGL layer needs some later.
- `java.narm` contains OpenJDK classes (GPL version 2 with the Classpath exception). It is written to `build/`, which git ignores, and is not shared without the source offer.
- Each test command finishes in about a minute, with independent tests in parallel.
- Commit steps apply only if Enzo has asked for commits. Then name the paths explicitly.

**Choices made in this plan** (my calls)

- **Ordinary class files in flash, not prepared images.** Reading hello world's 206 classes costs roughly 0.1 to 0.3 s, so images wait until Minecraft's 999 classes make them worth it.
- **One command line, in `/java/run.txt`.** The list of jars to choose from comes with compressed jars in milestone 3.
- **`System.in` is at its end.** Keyboard input comes in milestone 3.
- **Java's clock starts at the build date.** Continuing from the card needs files from Java, milestone 3.
- **The swap file uses today's file calls.** This gives the "before" figure for the open-file service.

## Review Focus

1. **No card, no `/java/run.txt`, or a mistake in it:** a message on the screen that says what to do, not a silent exit (Task 3).
2. **The card is full or pulled out while swapping:** one message with the firmware's error, then the program ends. It does not hang (Task 4).
3. **A class that is not in flash, and no `rt.jar` on the card:** Java's normal error, plus one line that names the missing file (Task 4).
4. **A program prints, then computes for minutes; or prints without end:** the last lines are on the screen, and the log file stops growing at 1 MB (Task 5).
5. **The user switches to another program and back:** the text is there again (Task 5).

## Files

| File | Responsibility |
|---|---|
| `src/launch.h`, `src/launch.c` (new) | options, `vm_fatal`, starting the VM; shared by both platforms |
| `src/main.c` | PC only: defaults and the command line |
| `src/plat.h` | three new functions, below |
| `src/mem.c`, `src/thread.c`, `src/interp.c`, `src/jar.c`, `src/link.c` | on-chip pages and code, late reading of a jar's directory, limit for nested class loading |
| `src/board/plat_board.c` | firmware services: files, time, memory, exit |
| `src/board/main_board.c` | `/java/run.txt`, defaults for the board |
| `src/board/console.h`, `console.c`, `font.h` | text screen |
| `src/board/format.c`, `runtime.c`, `double.c` | the few C library functions the VM uses; exact division and square root |
| `tools/build_board.py`, `tools/boot_classes.txt` | builds `java.narm` and the card folder; which classes go in flash |
| `tools/board_emu.py` | the emulator with the VM's files, a swap file, and card failures |
| `tests/board_tests.py`, `tests/unit/test_board.c` | tests |
| `tests/java/Board.java` | the program for the board run |

New in `src/plat.h`:

```c
void *plat_fast_ram(uint32_t bytes);    // on-chip, zeroed, aligned to 8 bytes, never given back; NULL if there is not enough
void  plat_poll(void);                  // called about every 1,000 jumps and at every thread switch
bool  plat_stack_low(void);             // under 6 KB of C stack left
```

`plat_ram` promises 8-byte alignment from now on, not a page.

---

### Task 1: Sources that build without a C library

**Files:** Create `src/launch.h`, `src/launch.c`, `src/board/format.c`, `src/board/double.c`, `tests/unit/test_board.c`. Modify `src/main.c`, `src/plat_pc.c`, `src/link.c`, `src/start.c`, `tools/build_pc.py`.

**Interfaces — Produces:**

```c
typedef struct { VmConfig vm; char *boot, *path; const char *main_class; uint32_t count; const char *const *args; } Launch;
void launch_parse(int argc, char **argv, Launch *);   // over the defaults already in it; argv[0] is skipped; vm_fatal on a mistake
_Noreturn void launch_run(const Launch *);            // mem_start ... interp_run, plat_exit(0). Paths are split at ';' in place
int  vsnprintf(char *, size_t, const char *, va_list);   // format.c: c s d i u x X p %, with - 0 width precision * l ll
double __aeabi_ddiv(double, double);                     // double.c
double sqrt(double);
```

`config` and `vm_fatal` move from `plat_pc.c` to `launch.c`. The unit test compiles `format.c` and `double.c` with `-DHOST_TEST`, which prefixes their functions with `board_`.

- [ ] **Step 1: Write `tests/unit/test_board.c`:**

```c
test_division, test_root: 5,000,000 pairs each from a fixed seed, a sixth each of: any bits, denormals, powers of two,
                          exponents within 47 of each other, few mantissa bits, zeros/infinities/NaN.
                          Same bits as the PC's / and sqrt; any NaN equals any NaN
test_format:  the same text and length as the PC's vsnprintf for "%d %u %x" (0, -1, INT_MIN), "%5d|%-5d|%05d",
              "%lld %llu" (INT64_MIN, UINT64_MAX), "%.*s|%.0s|%10s", "%c%%", and a buffer that is too small
test_options: {"java","-Xframes=64","-Xnursery=8","-cp","a;b","Main","x","y"} fills Launch; "-Xframes=5" and "-Xbad" end with status 2
```

- [ ] **Step 2: Run** `python tests/run_tests.py board`. Expected: build failure, `launch.h` missing.
- [ ] **Step 3: Implement.** Division and root work bit by bit on integers with one rounding step at the end, denormals included. Remove `strdup`, `strtoull` and `fprintf(stderr, ...)` from the shared files; `plat_out(2, ...)` replaces the latter.
- [ ] **Step 4: Fix the crash of `-Xframes=1048576`** found in milestone 1. The upper limit becomes 262,144 (1 GB); above it, the usual message. Add it to `test_options`.
- [ ] **Step 5: Add `python tools/build_pc.py --aligned`,** which writes `build/aligned/java.exe` with `-fsanitize=alignment -fsanitize-trap=alignment`, and `run_tests.py --aligned`, which runs the Java tests with it. The emulator does not notice misaligned 8-byte accesses, but the board stops on them.
- [ ] **Step 6: Run** the suite in its five settings and with `--aligned`, in parallel. Expected: 82 passed normally (four new unit tests), 81 in each other setting, and every Java test with `--aligned`.
- [ ] **Step 7: Commit** `jvm: shared launcher, exact doubles without a C library`.

### Task 2: On-chip pages

**Files:** Modify `src/vm.h`, `src/plat.h`, `src/plat_pc.c`, `src/mem.h`, `src/mem.c`, `src/launch.c`, `tests/unit/test_mem.c`.

**Interfaces — Consumes:** Task 1. **Produces:** `VmConfig.fast_frames` (option `-Xfast=N`, part of `frames`); `MemStats.fast` (on-chip pages in use) and `MemStats.demoted`; `plat_fast_ram`.

**Rules:**

- Frames `0 .. fast_frames-1` are on-chip, the rest are ordinary.
- Only pages given to `mem_pin_fast` and pages in `STACK_AT .. NATIVE_AT` go there.
- When a stack page needs room, a clock over the unlocked, unpinned on-chip pages picks one. It **moves to an ordinary frame** and stays marked changed. It does not go to the card directly.
- If all on-chip pages are locked or pinned, the new page takes an ordinary frame.
- If `plat_fast_ram` returns NULL, `fast_frames` becomes 0 and everything works as before.
- The default is `nursery_pages + 16`, or `nursery_pages + 2` with fewer than 256 frames.

- [ ] **Step 1: Add to `test_mem.c`:**

```c
test_fast_stack:   64 frames, 6 fast, 2 pinned: 4 pages at STACK_AT are fast; writing 20 of them keeps stats.fast == 6,
                   stats.demoted == 16, stats.writes == 0, and all 20 read back
test_fast_heap:    writing 40 pages at HEAP_AT leaves stats.fast at the pinned 2
test_fast_locked:  6 fast, none pinned: with 6 stack pages locked, a 7th is usable, and the locked addresses are unchanged
test_fast_none:    plat_fast_ram fails (VM_NO_FAST=1 in the environment, PC only): the first test's contents are still right
test_random:       also with 6 fast frames and addresses at STACK_AT
```

- [ ] **Step 2: Run** `python tests/run_tests.py mem`. Expected: build failure, `fast_frames` unknown.
- [ ] **Step 3: Implement.** `frame_host(f)` picks one of two blocks. `mem_shake` rotates pages within each block, so on-chip pages stay on-chip.
- [ ] **Step 4: Run** the whole suite in its five settings. Expected: 86 passed normally, 85 in each other setting.
- [ ] **Step 5: Commit** `jvm: on-chip pages for new objects and stacks`.

### Task 3: Hello world as a board program

**Files:** Create `src/board/plat_board.c`, `src/board/main_board.c`, `src/board/runtime.c`, `tools/build_board.py`, `tools/boot_classes.txt`, `tools/board_emu.py`, `tests/board_tests.py`. Modify `src/jar.c`, `src/vm.h`, `src/mem.c`, `src/interp.c`, `src/thread.c`.

**Interfaces — Consumes:** Tasks 1 and 2. **Produces:**

```c
// vm.h: on the PC both are empty
#define VM_HOT   __attribute__((section(".hot"), noinline))      // code in on-chip memory
#define VM_FAST  __attribute__((section(".bss.fast")))           // variables there; not static
```
```python
# tools/build_board.py
def build_java(out: Path) -> BuildInfo            # java.narm, with the boot classes in flash
def build_card() -> Path                          # build/board/card/java/: java.narm, run.txt, classes/
# tools/board_emu.py
class Board(narm_emu.Emu):                        # Board(image, symbols, run="-cp /java/classes Hello", files={}, fail=None, **emu_options)
    log: str                                      # /java/out.txt as text
    def run(self) -> int                          # the exit status; fail: (nth write to the swap file, firmware error or bytes written)
```

**Platform rules:**

- `build_board.py` sets `build_narm.RUNTIME` to `src/board/runtime.c` before calling `build_narm.build`, so Half-Life's inexact math is not linked. Stack 24,576 bytes, name `java`.
- `VM_HOT`: `interp_run`, `deliver`, `mem_miss`, `mem_lock`, `mem_unlock`, `frame_push_at`, `frame_push`, `frame_pop`. `VM_FAST`: `tlb_read`, `tlb_write`, `call_cache`, and 48 pages. That is about 221 KB with the code.
- `plat_ram` hands out parts of one zeroed array of 6,900 KB. Defaults: 1,450 frames, 32 for new objects, 48 on-chip, heap 32 MB.
- The path `flash:boot.jar` is the program's `asset_pack`. `plat_open` and `plat_read` serve it from flash. The other places searched for the library are `/java/lib/rt.jar`, `jsse.jar` and `charsets.jar`, then `-cp`, by default `/java/classes`.
- `jar.c` reads a jar's directory when a class is first looked for in it, not in `path_add`. A program whose classes are all in flash never reads `rt.jar`. Reading its directory takes about 460 file calls, roughly 10 s.
- `/java/run.txt`: the first line, up to 1,000 characters, split at spaces. No quotes.
- The swap file is `/java/swap.bin`: removed and created at the first use, removed at exit.
- `plat_nanos` combines the firmware's milliseconds (32 bits, 49 days) with its microseconds (which wrap every 71 minutes): the value nearest to the milliseconds whose low 32 bits are the microseconds.
- All output goes to `/java/out.txt` through a 4 KB buffer, written when it is full and at exit. The last line is `exit N`.
- `boot_classes.txt` lists names only. `build_board.py --classes` makes it again from: the classes loaded by every program in `tests/java`, their subclasses of `Throwable` named in a string in `src/*.c`, and the replacement classes in `overlay/`. The test programs' own classes are left out.

- [ ] **Step 1: Write `tests/board_tests.py`** with these tests, in parallel, one emulator each. `python tests/board_tests.py [name ...]`:

```
hello:      log == "hello\nto errors\nexit 0\n" (stdout and stderr in order), status 0, no read of /java/lib
hello.odd:  the same with the program's data at an address that is only 32-byte aligned
hello.args: run.txt "-cp /java/classes Hello one two three": the arguments are printed
hello.small: "-Xframes=64 -Xnursery=8 -Xfast=10": the same text, and the swap file was used and is gone at the end
no_run:     without run.txt: status 2, the log says that /java/run.txt is missing and gives an example line
bad_run:    "-Xbad Hello": status 2 and "unknown option -Xbad"
time:       plat_nanos never goes back and is right within 1 ms, called through Emu.call with the clock at 0, 4,294 s,
            4,295 s and 40 days
flash:      build_board's flash block is under 7.4 MB, data under 7,000 KB, on-chip under 256 KB
```

- [ ] **Step 2: Write `tools/board_emu.py`.** It leaves out `narm_emu`'s hook for every block of code unless instructions are counted, which makes it 10 times faster (hello world in 1 s). A write that starts after the end of a file returns -5, as the firmware's does. `/java/lib/*` is read from the Zulu folder.
- [ ] **Step 3: Run** `python tests/board_tests.py`. Expected: failure, `build_board` missing.
- [ ] **Step 4: Implement** the platform files, the build script and the late reading of jars.
- [ ] **Step 5: Run** `python tests/board_tests.py`, and `python tests/run_tests.py` in its five settings. Expected: 8 passed; 86 and 85 as before.
- [ ] **Step 6: Commit** `jvm: hello world as a board program in the emulator`.

### Task 4: Every Java test as Arm code, and failures of the card

**Files:** Modify `tests/board_tests.py`, `tools/board_emu.py`, `src/link.c`, `src/class.h`, `src/throw.c`, `src/plat_pc.c`, `src/board/plat_board.c`. `board_tests.py` writes and compiles the classes for the two `deep` tests.

**Interfaces — Consumes:** Task 3. **Produces:** `LOAD_DEEP` (a `LoadResult`, thrown as `StackOverflowError`), `plat_stack_low`.

- [ ] **Step 1: Add the tests:**

```
java.<name>:     each program of tests/java and the Odd classes. The log's lines, sorted, equal those of real Java's stdout
                 and stderr; same status. Numbers takes 40 s and Library 25 s, so these two start first
java.swap.<name>: Garbage, Threads, Library and Reflect with "-Xframes=64 -Xnursery=8 -Xfast=10"
stack:           after every test, the C stack's untouched part is at least 6 KB
deep.50:         a class with 50 superclasses works (about 15.7 KB of stack)
deep.200:        one with 200 gives StackOverflowError, caught by the program, which then loads another class
card.full:       the 3rd swap write returns 0 bytes, as the firmware does for a full card and for a write error alike: status 2,
                 "the swap file /java/swap.bin cannot be written: the card is full or failing"
card.pulled:     the 3rd returns -2: status 2, "... cannot be written: no card (-2)"
no_library:      a program that uses java.util.Observable, with no /java/lib: NoClassDefFoundError with the class's name,
                 and once "java: /java/lib/rt.jar is not on the card"
```

- [ ] **Step 2: Run** `python tests/board_tests.py`. Expected: `deep.200`, `card.*` and `no_library` fail. Any other failure is a real difference between the PC and Arm: find its cause before going on.
- [ ] **Step 3: Implement.** `class_load` checks `plat_stack_low()` before it loads a superclass or interface. On the PC the function returns false, so there is no limit there.
- [ ] **Step 4: Run** `python tests/board_tests.py`. Expected: all pass, in about a minute.
- [ ] **Step 5: Commit** `jvm: the Java tests pass as Arm code`.

### Task 5: The text screen

**Files:** Create `src/board/console.h`, `src/board/console.c`, `src/board/font.h`. Modify `src/board/plat_board.c`, `src/interp.c` (`plat_poll` at `pick:`), `src/plat_pc.c`, `tests/board_tests.py`, `tools/board_emu.py`.

**Interfaces — Consumes:** Task 3. **Produces:**

```c
void console_write(int stream, const char *text, uint32_t bytes);   // 1: light gray, 2: light red; UTF-8, '?' for what the font lacks
void console_poll(uint32_t micros);                                 // draws if something changed and 100 ms have passed
void console_end(int status);                                       // last line "Java ended (N). Press Escape", draws, waits for the key
```

**Rules:**

- 80 columns, 30 rows, 8×16 pixels, on black. Long lines wrap. `\n`, `\r`, `\t` (every 8 columns) and `\b` work.
- `font.h` is the 8×16 font of `NARM_IDE/lib/con_font.h`, copied by a small script in `tools/`.
- Each row of text is a 640×16 picture in graphics memory, from `0x280000` (31 × 20,480 bytes, a ring). **Only a row whose text changed is made and uploaded again.** A frame is one copy per row, then a present. Scrolling uploads one row.
- `GPU_FENCE` before an upload that could change a row still being copied.
- After `FOCUS_GAINED` or a redraw request (events 1 and 5), all rows are uploaded again.
- If a GPU call fails, the console stays off and the program goes on. The log file still has the text.
- The log file ends after 1 MB with the line `[the log is full]`. The `exit N` line is still added.

- [ ] **Step 1: Add the tests.** `board_emu.screen()` rebuilds the shown frame from the recorded commands and returns 30 strings by comparing cells with the font.

```
console.hello:   after "Hello": row 0 "hello", row 1 "to errors" in light red, last text row "Java ended (0). Press Escape"
console.scroll:  a program that prints 100 numbered lines: the last 29 and the ending line are shown
console.wrap:    200 characters without a line break take 3 rows; "a\tb" puts b in column 8
console.late:    prints one line, then loops for 5 million bytecodes: the line is presented before the loop ends
console.focus:   FOCUS_LOST then FOCUS_GAINED while running: all rows are uploaded again, the same screen
console.few:     printing one more line on a full screen uploads one row (20,480 bytes), not 30
console.flood:   2 MB of output: the log is 1 MB + the two closing lines, and at most 11 frames per second are presented
```

- [ ] **Step 2: Run** `python tests/board_tests.py console`. Expected: 7 failures.
- [ ] **Step 3: Implement,** then run all board tests. Expected: all pass.
- [ ] **Step 4: Look at a picture** of the hello world screen, made from the rebuilt frame, before calling it right.
- [ ] **Step 5: Commit** `jvm: text screen on the board`.

### Task 6: The program for the board run

**Files:** Create `tests/java/Board.java`, `tools/board_report.py`. Modify `src/start.c` and `src/mem.c` (`-Xstats`), `src/vm.h`, `src/launch.c`, `tools/build_board.py`, `tests/board_tests.py`, `tests/run_tests.py`.

**Interfaces — Consumes:** Tasks 3 to 5. **Produces:** `-Xstats`, which prints at the end, without slowing the interpreter as `-Xcount` does:

```
[stats] start-up 812 ms, all 95013 ms
[stats] swap: 2048 reads 24576 ms, 256 write calls 2048 pages 9000 ms
[stats] collections: 3 of new objects, 1 full
```

**`Board` does, in this order** (about 2 minutes; `quick` as an argument divides all counts by 20):

1. Prints `hello from the board`, the Java version and the memory limit.
2. **Checks arithmetic on the real processor:** `int`, `long`, `float` and `double` loops over seeded values, with denormals, compared with constants from real Java. Prints `numbers ok` or which one differs.
3. **Speed:** nine loops of 200,000 rounds: empty, `int` arithmetic, fields and arrays, static calls, interface calls, `double` multiply and add, `double` division, `float`, and new small arrays (50,000). Prints `speed <name> <rounds> <microseconds>`.
4. **Swapping:** fills 8 MB of 4 KB arrays, adds them up in order, then 500 at random. Prints `swap <fill|order|random> <pages> <milliseconds>` and checks the sums.
5. **A class from the card:** loads `java.util.Observable`, which includes reading the directory of `rt.jar`, then `java.util.TimerTask`, which does not. Neither is in flash. Prints the milliseconds for each, or `no library on the card`.

- [ ] **Step 1: Write the tests:** `Board quick` prints `numbers ok` and correct sums on real Java, on the PC build and in the emulator. Its lines have the form above; times are not compared. `-Xstats` in the emulator reports as many reads and writes as the emulator counted.
- [ ] **Step 2: Run** `python tests/run_tests.py Board` and `python tests/board_tests.py board`. Expected: failures.
- [ ] **Step 3: Implement.** The names that `Board` loads from the card must not be in `boot_classes.txt`; `build_board.py` checks this.
- [ ] **Step 4: Write `tools/board_report.py LOG`.** It runs the same loops on the PC with `-Xcount` to learn their bytecode counts, takes the empty loop off, and prints a table: bytecodes per second for each kind, milliseconds for each page read and for each write of eight pages, start-up time, and the design's Minecraft world (11.0 billion bytecodes) at the measured speed. Test it on the emulator's log.
- [ ] **Step 5: `build_card()`** writes `run.txt` with `-Xstats -cp /java/classes Board`, the test classes, and `README.txt`: what to copy, how to start it, and the three jars from the Zulu folder for step 5 of the program. The script does not copy those jars.
- [ ] **Step 6: Run everything:** the PC suite in its five settings and `--aligned`, and `python tests/board_tests.py`. Expected: all pass, with 87 and 86 in the PC suite.
- [ ] **Step 7: Commit** `jvm: board test program and report`.

### Task 7: The board run and the results

**Needs Enzo.** Everything before this works without the board.

- [ ] **Step 1: Hand over.** Send the card folder's path and these steps:
  1. Copy `build/board/card/java` to the root of the SD card.
  2. Copy `rt.jar`, `jsse.jar` and `charsets.jar` from `C:\Program Files\Zulu\zulu-8\jre\lib` to `/java/lib` on the card. Without them, only the test of loading from the card is skipped.
  3. Start `/java/java.narm`. The first start installs about 2.5 MB in flash.
  4. After `Java ended (0)`, press Escape and send back `/java/out.txt`.
- [ ] **Step 2: If it fails,** use superpowers:systematic-debugging with `out.txt`, the screen, and the firmware's `NARM FAULT` line from USB serial. Reproduce it in the emulator before changing code.
- [ ] **Step 3: Write `docs/milestone2-results.md`:** the report's table, start-up time, on-chip and PSRAM use, C stack use, every difference from the PC, and which of the design's estimates were wrong.
- [ ] **Step 4: Put the measured speeds in the design** in place of the estimates in "Interpreter", and in the open-file design in place of "Write speed is unknown".
- [ ] **Step 5: Commit** `jvm: milestone 2 results`.

**Milestone 2 is done when** `Board` ends with status 0 on the MPC-2350, with `numbers ok` and correct sums, and the results are written.

**What the numbers decide:** whether the interpreter's 700 instructions per call need work before milestone 4, and how much the open-file service would save.
