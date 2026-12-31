# NARM IDE: on-board C compiler and editor for the MPC-2350

Status: first version. Everything here has been tested on the PC, under the
Unicorn-based runner in `tools/narm_run.py`, which mocks the firmware API,
keyboard, GPU and files. **None of it has been run on real hardware yet.**

Two NARM programs:

| Program | Source | What it is |
|---|---|---|
| `ide.narm` | `ide/ide.c` and `ide/ide_*.h` | The editor. It starts `ncc.narm` for each build and your program for each run. |
| `ncc.narm` | `ncc/ncc_cli.tc` | The compiler, a separate program driven by a job file (`ncc_args.txt`). |

A build goes:

1. The IDE saves every open file with changes and writes the job to `<ide folder>/ncc_args.txt`.
2. It starts `ncc.narm` with `narm_spawn_program` and is suspended inside
   that call.
3. ncc compiles, writes `ncc_result.txt` and `ncc_diag.txt` next to the job
   file, and exits. Its memory is freed.
4. The firmware gives focus back to the IDE, which reads `ncc_result.txt`.
   On an error it jumps to the line; on success, F5 then starts the program
   the same way.

The compiler's memory is in use only while a build runs.

## ncc, the compiler

ncc is a one-pass C compiler written in Tiny-C. It emits Thumb-2 code
straight into a NARM v1 image: no assembler, no object files, no linker.
It folds constants as it parses (value descriptors), resolves branches and
calls with per-function fixups, and writes the image with its CRC.

It is self-hosting:

- ncc compiles its own source (`ncc_cli.tc`), and the result compiles it again
  to a byte-identical image;
- the same image comes out whether ncc itself was built by gcc
  (`host/ncc_host.c`), by ncc, or by NARMCC.

`tools/bootstrap.sh` checks all three.

Sources (`ncc/`):

| File | Contents |
|---|---|
| `ncc_base.tch` | Limits (all overridable with `#define` before inclusion), options, results, diagnostics |
| `ncc_lex.tch` | Lexer and preprocessor (`#include`, object/function macros, `#`, `##`, `#if` expressions, `__LINE__`, `__FILE__`) |
| `ncc_arm.tch` | Thumb-2 encoders, labels, fixups |
| `ncc_type.tch` | Types, symbols, scopes |
| `ncc_expr.tch` | Expressions and code generation |
| `ncc_decl.tch` | Declarations, initializers, statements, functions |
| `ncc_image.tch` | Runtime helpers, linking, NARM image writer, `ncc_compile()` |
| `ncc.tch` | Includes the above, in order |
| `ncc_cli.tc` | The stand-alone driver |

### Language

ncc implements freestanding C99 (C99 4p6): the whole language except
`_Complex`, which a freestanding implementation may leave out, plus these
NARM extras:

- `int`, `char`, `short`, `long`, `unsigned`, `float`, `double`,
  `long long`, `unsigned long long`, pointers, arrays, structs, unions,
  enums, typedefs, function pointers;
- the NARM type names `uint`, `int8`, `uint8`, `int16`, `uint16`;
- all operators and statements, including `switch` (also on a `long long`)
  and `goto`;
- initializers;
- the whole `narm_*` firmware API as built-ins, including `narm_sqrt` /
  `sqrt`, `narm_audio_ready` and `narm_mul_u64`;
- `bool`, `true`, `false` and `NULL` without a header.

C99 parts added on 2026-12-21:

- designated initializers (`.x = 1`, `[4] = 2`, chains such as `.a.b[2]`),
  compound literals (in a function, or static at file scope), local arrays
  sized by their initializer (`int a[] = {1, 2, 3};`);
- variable-length arrays, also several dimensions and `sizeof` at run time.
  Their stack goes back at the end of the block and on `break` and
  `continue`; a `goto` out of the block keeps it until the function returns.
  Arithmetic on a pointer to a VLA gives an error (indexing works). In a
  parameter only the outer size may be a run-time expression
  (`int v[n]`, `int v[static 3]`, `int v[*]`);
- flexible array members, anonymous struct and union members;
- bit-fields, laid out as gcc does for ARM: a field never crosses a unit of
  its declared type, `:0` starts a new unit, plain `int` fields are signed.
  `long long` bit-fields give an error;
- structs passed and returned by value; functions with `...`, with
  `stdarg.h`; `float` extra arguments become `double`;
- K&R function definitions, `__func__`, `offsetof`, main without a
  `return` returning 0;
- hex float constants, `\u`/`\U` names (UTF-8 in strings, also in
  identifiers), wide strings and characters (`L"..."`, 32-bit `wchar_t`),
  multi-character constants, trigraphs and digraphs, `_Pragma`, `#line`,
  `#include MACRO`, `__STDC_VERSION__` (199901L), `__STDC_HOSTED__` (0);
- built-in headers: `stddef.h`, `stdint.h`, `stdbool.h`, `stdarg.h`,
  `limits.h`, `float.h`, `iso646.h`. A file with the same name on the drive
  wins. Their source is in `tools/headers/`; `tools/make_headers.py` turns
  it into `ncc/ncc_hdr.tch`.

There is no hosted library: no `stdio.h`, `stdlib.h`, `string.h` or
`math.h`. Use `console.h`, the `narm_*` built-ins and `memcpy`/`memset`.

64-bit types, as in NARMCC:

- `long` is 32 bits; `long long` and `double` are 8 bytes with 8-byte
  alignment.
- Constants follow C: a decimal constant too big for `int` is `long long`,
  a hex one is `unsigned` first. An unsuffixed float constant (`0.5`) is a
  `double`; `0.5f` is a `float`. So `f * 0.5` with a `float f` computes in
  double. `--legacy-float-literals` (a `ncc_host` option, or a line in
  `ncc_args.txt`) makes unsuffixed constants `float` again, as before.
- `long long` `+ - *`, bitwise operations, shifts and comparisons are inline
  code. `long long` `/` and `%`, every `double` operation and every
  conversion to or from `double` call the firmware numeric service (API
  1.17, service 0x12) through one shared helper, `__ncc_num`; a program that
  uses none of them does not import the service.
- A float constant is converted exactly when its significant digits fit
  2^53 and its power of ten is at most 22, which covers nearly all literals;
  others can be off in the last bit.
- Calls: arguments are a sequence of 32-bit words, the first four in r0-r3
  and the rest on the stack; a 64-bit argument takes two consecutive words
  (low first) and may be split between r3 and the stack. 64-bit results
  come back in r0:r1. This is ncc's own convention (NARMCC aligns 64-bit
  arguments to even registers), which is fine because ncc code is never
  linked with NARMCC code.
- A struct argument takes as many words as its size rounded up to 4,
  copied by the caller. A struct result is written through a hidden pointer
  that the caller passes as argument word 0; the callee returns it in r0.
- A function with `...` or a struct parameter starts with `push {r0-r3}`,
  so all its argument words lie in order in memory and `va_list` is a
  `char *` that walks them.
- Built-ins that take `int` get a `long long` or `double` argument converted
  to `int` (`sqrtf` to `float`).


Measured cost under the emulator:

| Job | Instructions |
|---|---:|
| ncc compiling itself (5,700 lines) | about 221 M |
| hello.c with `console.h` (510 lines) | about 19.5 M |

At 150 MHz that is about 1.5 s and 0.13 s of pure CPU time. On the board,
add PSRAM latency and the SD card time for reading sources and for any
swapping. Neither has been measured on the board.

Going through the paged tables costs about 2x the instructions of the old
fixed arrays: the self-compile took 109 M before.

### Program size: no fixed limit

ncc has no table whose size limits how big a program can be:

- Code, data, fixups, relocations, labels, symbols, types, struct members,
  identifiers, macros and the file table live in paged segments
  (`ncc_vm.tch`). Each segment is cut into 4 KB pages.
- 128 pages (512 KB, `NCC_VM_FRAMES`) stay in RAM. When more are needed, the
  least recently used page goes to a swap file, `ncc_sNN.tmp`, one per segment.
- The swap files sit next to the job file (`/ide/` on the SD card) and are
  deleted at the end of the build.
- Source files are not loaded whole. The innermost file streams through a
  16 KB window, and an `#include` resumes the including file where it stopped.
- String literals longer than 2 KB are lexed in pieces and joined, like
  adjacent literals.

A bigger program therefore only means larger swap files and a slower build,
not an error. ncc compiling itself does not swap at all with 128 pages.

What is still limited is depth and single items, not program size:

| Limit | Value |
|---|---|
| Includes plus live macro expansions, nested | 64 |
| `#if` nesting | 64 |
| Text of the live macro expansions | 64 KB |
| One token (identifier or number) | 16 KB |
| Arguments of one macro call | 63 |
| Path length | 127 characters |
| `-I` directories | 4 |
| Image size | 8 MB (the NARM image format) |

### The job file

`ncc.narm` looks for `ncc_args.txt` in its own folder on its own drive, then
for `/ncc_args.txt` on flash and on the SD card:

```
1                     default drive: 0 flash, 1 SD
sd:/src/prog.c        input
sd:/prog.narm         output
-I sd:/ide/include    optional, may repeat
--stack 16384         optional
--heap 4096           optional
--name Prog           optional
```

A path may start with `sd:` or `flash:`; otherwise it is on the default
drive. ncc writes two files next to the job file:

- `ncc_diag.txt`: all messages, as `file:line: error: text`;
- `ncc_result.txt`: `key value` lines for the program that started it:
  `ok 0|1`, `image BYTES`, `warnings N`, `errors N`, and on failure
  `line N`, `file PATH`, `error TEXT` (the first error).

The exit status is 0 on success, 1 on a compile error, 2 if there is no job.

## The IDE

An 80x30 text editor, using the same console library that programs use
(`lib/console.h`):

- syntax colors;
- a file panel, folders as a tree, and a tab for each open file;
- a help reference with every built-in and `console.h` function;
- line numbers;
- the line with the last error is marked red in the gutter;
- a mouse pointer, text and block (column) selection, a clipboard;
- no limit on file, line or clipboard size (see "Text storage" below).

| Key | Action |
|---|---|
| F1 | Help; with the cursor on a function's name, that function |
| F2 / Ctrl+S | Save (asks for a name the first time) |
| F3 / Ctrl+O | Open a file, or a folder in the panel, by typing its path |
| F4 | Go to the file panel, and back to the text |
| F6 | Choose the panel's folder |
| F7 / Ctrl+B | Build the file shown: saves all files, compiles, jumps to the first error |
| F5 / Ctrl+R | Run the file shown: builds if needed, starts the program, returns to the editor when it exits |
| F8 | Go to the last build error, also when it is in another file |
| F10 / Ctrl+Q | Quit (asks about each file with unsaved changes) |
| Ctrl+E | Show or hide the file panel |
| Ctrl+W | Close the tab |
| Ctrl+Tab, Ctrl+PgDn / Ctrl+Shift+Tab, Ctrl+PgUp | Next / previous tab |
| Ctrl+N | New program (a `console.h` hello-world template) |
| Ctrl+F / Ctrl+L | Find (the match is selected) / find again |
| Ctrl+G | Go to line |
| Shift + arrows, Home, End, PgUp, PgDn | Select |
| Ctrl+A | Select all |
| Ctrl+C / Ctrl+X / Ctrl+V | Copy / cut / paste (Ctrl+U also pastes) |
| Esc | Deselect |
| Ctrl+K | Cut the line (repeat to add the next lines) |
| Ctrl+D | Duplicate line |
| Home | Smart home |
| Ctrl+Home / Ctrl+End | Start / end of file |
| Tab | Four spaces |
| Enter | New line, keeping the indent |
| `}` | Dedents |

Typing, Tab, Backspace and Delete replace or remove the selection.

| Mouse | Action |
|---|---|
| Left click | Place the cursor |
| Left drag | Select text; past the top or bottom edge the view scrolls |
| Shift+click | Extend the selection to there |
| Double-click / triple-click | Select a word / a line (dragging after it extends by words / lines) |
| Click or drag on the line numbers | Select whole lines |
| Middle drag, or Alt+left drag | Select a block of columns |
| Wheel | Scroll 3 lines a notch (the cursor stays) |
| Shift+wheel | Scroll sideways |
| Click on an F-key label in the bottom bar | That key |
| Click in the file panel | Open or close a folder; show a file |
| Double-click a file in the panel | Show it and keep its tab |
| Drag the panel's right edge | Resize it (12 to 44 columns) |
| Click a tab / its `x`, or middle click | Show it / close it |

The firmware does not draw a pointer, so the IDE (`console.h`) draws an arrow
over the text. A block copy is pasted as a block: each piece goes on the
next line at the cursor column; short lines are padded with spaces, and lines
are added at the end of the file if needed. A Ctrl+K copy is pasted as whole
lines above the cursor line.

### Files, tabs and the panel

- The panel (`ide_tree.h`, `ide_panel.h`) shows one folder as a tree, folders
  first. F6 opens a picker that walks both drives. In the panel, arrows move,
  Right and Left open and close folders, Enter opens a file, Space previews
  it, and a letter jumps to the next name starting with it.
- `narm_dir_entry` walks the folder from its start on every call, so the
  panel reads for 8 ms at a time while the IDE waits for keys and fills in as
  it goes. It reads open folders again after a run and when the IDE gets
  the screen back. The list is in paged memory: no limit on files.
- Each open file has a tab (`ide_tabs.h`), without a limit. A file with
  unsaved changes keeps its text in the paged store while another is shown;
  an unchanged one is read again from the drive.
- As in VS Code, a file opened with one click is a preview (gray tab): the
  next file takes over its tab, unless it was edited, built or double-clicked.
- F7 and F5 build the file shown. All other named files with changes are
  saved first, so an edited header counts. Switching files always makes F5
  build again.
- A file with a zero byte in its first 4 KB is refused as not text.

### Help

F1 opens `helpText` (`ide_help.h`): keys, working with files, every compiler
built-in and `console.h` function with its arguments and what it does, and the
language. Arrows, PgUp/PgDn and the wheel scroll, 0-9 or a click choose a
section, Ctrl+F finds and Ctrl+L finds again. **When you add a built-in to
ncc or a function to `console.h`, add it here too**: `tests/ide/help_test.py`
fails otherwise.

### Text storage

The text is not in one big array. It is a chain of 4 KB blocks in the same
paging engine as the compiler (`ncc/ncc_vm.tch`):

- 16 pages (64 KB) stay in RAM, and the rest goes to `<ide folder>/ide_sNN.tmp`;
- the clipboard is a second chain of blocks in the same store, so it has no
  size limit either;
- an edit moves bytes inside one block only: a full block splits, and a
  block that empties is freed;
- for syntax colours, the comment state at line starts is remembered every
  16 KB or so, so drawing never scans far;
- saving writes `<file>.sav`, then deletes the old file and renames the new
  one over it, so a failed write (for example, a full card) leaves the saved
  copy intact.

On a 1.5 MB file under the emulator, opening takes about 96 M instructions.
Ctrl+End the first time takes about 63 M; it scans the comment state once.
A keystroke then takes about 2 M.

Paths:

- `/dir/file.c` uses the drive the IDE was started from;
- `sd:/...` and `flash:/...` pick a drive;
- `prog.c` builds `prog.narm` next to it.

The IDE remembers the open files, the panel's folder and its width in
`<ide folder>/last.txt`.

### Files on the device

```
/ide/ide.narm                 the IDE (any folder works; it finds its own)
/ide/ncc.narm                 the compiler       (build/ncc.narm)
/ide/include/console.h        console library   (from lib/)
/ide/include/con_font.h       its font          (from lib/)
/ide/include/narm.tch         firmware API      (optional, from ../Compiler_For_NARM)
/ide/include/narm_gpu.tch     GPU commands      (optional, from the firmware's sdk folder)
/ide/last.txt                 written by the IDE
/ide/ncc_args.txt             written by the IDE for each build
/ide/ncc_result.txt           written by ncc
/ide/ncc_diag.txt             written by ncc
/ide/ncc_s00.tmp ...          ncc's swap files, only during a build that needs them
/ide/ide_s00.tmp ...          the IDE's text and clipboard swap files, deleted on quit
<file>.sav                    only during a save
```

`build/ideroot/` is this layout, used for the tests.

### Memory

| Program | Code + data | bss | Stack | Total | Loaded |
|---|---:|---:|---:|---:|---|
| IDE | 132 KB | 149 KB | 32 KB | about 0.31 MB | always (suspended while a child runs) |
| ncc | 198 KB | 0.68 MB | 64 KB | about 0.92 MB | only during a build |
| Your program | | | 16 KB | as built | only while it runs |

Native programs share one PSRAM arena of 8 MB minus 64 KB
(`NARM_PSRAM_ARENA_BYTES` in the firmware), with no per-program cap.

- During a build, IDE and ncc together take about 1.2 MB, whatever the
  size of the program (the rest goes to swap files).
- While your program runs, only the IDE stays loaded, so about 7.7 MB is
  left for it, less whatever other programs are holding.
- The IDE's size does not depend on the file being edited.

Programs are built with a 16 KB stack and a 4 KB heap.

Each `console.h` program uses its own GPU memory for the row cache:

- 3.2 MB from `0x280000`;
- the IDE redraws everything when it gets the screen back, so they can
  share it.

Of ncc's bss, 512 KB is the page cache (see "Program size" above) and
80 KB is the source window plus macro expansion space. Of the IDE's,
64 KB is the text page cache.

## console.h, the console library

Its source is `lib/console.h`. It was called `con.h` until 2026-12-28, but
Windows reserves the name `CON`, and the Arduino IDE refuses a sketch folder
with such a file in it.

```c
#include "console.h"
int main() {
    con_init();
    con_puts("Hello, world!\n");
    con_getkey();          /* shows the screen and waits for a key */
    return 0;
}
```

It provides an 80x30 grid with 16 colors (CGA palette) and an 8x16 font.
The font is drawn pixel by pixel in `lib/con_font.txt` (2-pixel stems,
capitals on rows 3–12, x-height 6–12, descenders to row 15).
`python tools/make_font.py [preview.png]` turns it into `lib/con_font.h`.
Edit the text file, not the header.

| Group | Functions |
|---|---|
| Output | `con_putc`, `con_puts`, `con_int`, `con_uint`, `con_hex(v, digits)`, `con_float(f, decimals)` |
| Screen | `con_clear`, `con_color(fg, bg)`, `con_goto(col, row)`, `con_show_cursor` |
| Direct | `con_set(col, row, ch, attr)`, `con_write`, `con_fill`, `con_scroll` |
| Input | `con_getkey`, `con_getkey_timeout(ms)` (0 on timeout), `con_poll_key`, `con_key_mods`, `con_gets(buf, cap)`, `con_atoi` |
| Mouse | `con_mouse_enable(on)`, `con_mouse_sync` |
| Other | `con_present`, `con_invalidate`, `con_sleep(ms)`, `con_split(col)` |

Keys:

- characters come back as themselves: Enter `'\n'`, Backspace 8, Tab 9,
  Escape 27, Ctrl+letter 1–26;
- other keys come back as `0x100 + HID id` (`CON_KEY_F1`, `CON_KEY_UP`, ...).

Mouse: after `con_mouse_enable(1)`, `con_present` draws a pointer, and the
key functions also return `CON_KEY_MOUSE` for:

- a button press or release;
- a wheel turn;
- a move while a button is held (other moves only move the pointer).

The details are in `conMouseX`, `conMouseY` (pixels), `conMouseButtons`,
`conMouseType`, `conMouseChanged`, `conMouseWheel` (negative is up) and
`conMouseTime` (µs). Programs that never call `con_mouse_enable` see no
change.

How it draws: each text row is rendered once into a 640x16 image kept in
GPU memory, keyed by its exact contents. A frame is then 30 rectangle
copies plus the cursor. Only rows that were never shown before are
uploaded. `con_split(col)` caches the two sides of a column separately (60
copies a frame), so a program with a side panel can scroll one side without
uploading the other; the IDE uses it.

## Building and testing on the PC

The commands below are for Git Bash, from `NARM_IDE/`. They need:

- MSYS2 mingw64 gcc at `C:\msys64\mingw64\bin\gcc` (override with `GCC=`);
- Python with `unicorn` and `Pillow`;
- `narmcc.exe` in `../Compiler_For_NARM` (override with `NARMCC=`).

```sh
# the compiler as a PC program
/c/msys64/mingw64/bin/gcc -O1 -fno-strict-aliasing -w -o host/ncc_host.exe host/ncc_host.c

# build the IDE with ncc (or with NARMCC: narmcc ide/ide.c -o ... --stack-bytes 32768 --preemptive -O1)
MSYS_NO_PATHCONV=1 host/ncc_host.exe -o build/ide.narm --stack 32768 ide/ide.c

# compare gcc and ncc output on the test programs
bash tests/run_tests.sh

# self-hosting check; also writes build/ncc.narm
bash tools/bootstrap.sh

# refactors that must not change output: compare with the frozen reference compiler
bash tools/regress.sh

# a generated program past every old limit (about 7 minutes with the stress build; STRESS=0 skips it)
bash tools/big_test.sh

# drive the IDE with a key script and save screenshots to build/ideroot/shots/
cp build/ide.narm build/ncc.narm build/ideroot/ide/
rm -f build/ideroot/ide/last.txt
MSYS_NO_PATHCONV=1 python tools/narm_run.py build/ideroot/ide/ide.narm --root build/ideroot \
    --keys build/ideroot/keys.txt --run-children

# IDE editing tests (each takes an optional ide.narm; default build/ide.narm)
python tests/ide/mouse_test.py      # mouse gestures, selections, block paste, save by clicking
python tests/ide/drag_test.py       # drag past the bottom edge scrolls and extends
python tests/ide/comment_test.py    # comment colours far into a file
python tests/ide/files_test.py      # panel, picker, tabs, multi-file builds, F8, session
python tests/ide/help_test.py       # help text against the compiler's and console.h's functions, and the viewer
python tests/ide/bigfile_test.py    # a 1.5 MB file, doubled by copy and paste (about 1.5 minutes)
```

`narm_run.py` loads a NARM image into Unicorn, applies its relocations and
answers firmware calls. With `--keys` it adds a scripted keyboard and a GPU
mock that saves screenshots. Script commands:

- `type TEXT`
- `key NAME [ctrl|shift|alt]`
- `wait N`
- `shot FILE`
- `focus`
- `end`
- mouse, at pixel coordinates (button `left`, `right` or `middle`; mods
  `shift`, `ctrl`, `alt` held while the event is read): `mouse X Y`,
  `press X Y`, `release X Y`, `click X Y`, `dclick X Y`, `tclick X Y`,
  `drag X1 Y1 X2 Y2`, `wheel N [X Y]`

With `--run-children`, a program started with `narm_spawn_program` really
runs, in its own runner on the same root, before focus returns. Without it,
spawned programs are only logged.

### NARM image format 2 (2026-12-10, emulator only)

ncc writes NARM format 2 (`ncc/ncc_image.tch`): a 0x64-byte header and a
section table with two sections, flash code and data (data plus BSS).
Relocations are 12 bytes and name their patch and target sections. ncc
does not support the placement keywords (`__sram`, `__prefer_sram`,
`__psram`, `__flash`); every function goes to flash and every global, `const`
included, to data. A function address is now built PC-relative
(`movw`/`movt`, `add rd, pc`), because r8 is the read-only data base in
format 2, not the code base.

- `run_tests.sh` 9 of 9, `bootstrap.sh` (all three builds agree) and the IDE
  tests (`mouse_test`, `drag_test`, `comment_test`, the key script with
  `--run-children`) pass.
- `regress.sh`: before the reference was frozen again, 19 files were
  identical and 13 differed only in the header and in the function-address
  sites. The old reference is `build/ref_pre_format2/`; all 32 now match.
- `narm_run.py` loads images through `Compiler_For_NARM/tools/narm_image.py`.

### C99 (2026-12-21, emulator only)

- New differential tests, compared with gcc (`-mno-ms-bitfields`, so that
  mingw lays bit-fields out as ARM does): `c99.c` (initializers, compound
  literals, VLAs, flexible arrays, K&R, `__func__`, `offsetof`, hex floats),
  `bitf.c` (layout, signedness, assignment, `++`, unions, anonymous members)
  and `callconv.c` (struct values in and out, big structs, function
  pointers, `stdarg.h` with int, double, long long, struct and `va_copy`).
  `run_tests.sh`: 12 of 12. `WORK=dir` lets two runs share the tests folder.
- Wide strings, UCNs, trigraphs, digraphs, `#line` and the predefined macros
  are checked by small ncc-only programs (gcc on Windows has a 16-bit
  `wchar_t`).
- New error tests `e20`-`e23`; `e19` (`08`) is now an error.
- `bootstrap.sh`: stage 2 equals stage 1, and NARMCC still builds ncc to the
  same image. `regress.sh`: every old program is 4 bytes longer (the
  `return 0` added at the end of `main`), nothing else changed.
- The IDE tests (`help`, `files`, `mouse`, `drag`, `comment`) pass with both
  the ncc-built and the NARMCC-built IDE; `bigfile_test` passes with the
  ncc-built one.

### File panel, tabs and help (2026-12-21, emulator only)

- `files_test.py` and `help_test.py` are new. They read the screen back as
  text (`tests/ide/session.py`) and check the files on the drive. They, and
  `mouse_test`, `drag_test`, `comment_test`, pass with both the ncc-built and
  the NARMCC-built IDE; `bigfile_test` passes with the ncc-built one.
- ncc now resolves `.` and `..` in `#include` paths itself. SdFat, the SD
  card library, refuses them, so `#include "../lib/x.h"` could not have worked
  from the card. `narm_run.py` refuses them now too. After the change:
  `run_tests.sh` 9 of 9, `bootstrap.sh` (all three builds agree),
  `regress.sh` 32 same.
- Uploads per key, with a 22-column panel / without: cursor down 22 / 43 KB,
  scrolling one line 36 / 61 KB, typing 24 / 44 KB. Instructions per key are
  about the same (1.7 to 1.9 M).

### Register locals (2026-12-22, emulator only)

Scalar locals and parameters (integers, pointers, `float`; not `long long`,
`double` or bit-fields) live in r4, r5, r6 and r11 when their address is
never taken. r7 is the frame pointer, r8-r10 are the runtime's bases, and
ncc images have no fast data, which would need r11.

- Before a function body is parsed, ncc records its tokens on a token tape
  (`SEG_TAPE`, in the swap file like every other table) and reads them back
  for parsing. While recording, it:
  - marks every name that follows a unary `&` (`&p[i]`, `&p->m` and `&s.m`
    do not count); those names stay in the frame;
  - lists the declared names and weighs each name by its uses. A use counts
    4 times more for each enclosing loop (its header included) and 4 times
    less for each enclosing braced `if`, `else` or `switch` block.
- The four heaviest names are "hot". A register is held back for every hot
  name not yet declared; other locals get what is left, in declaration
  order. A register comes back at the end of its block.
- The function saves the registers it used below its frame:
  `[push {r0-r3}] push {r7,lr}; mov r7,sp; [sub sp,#n]; [push {saved}]`.
  An odd number of low registers adds r3 to keep sp 8-byte aligned. The
  epilogue is `pop {saved}` (with a VLA, `ldmdb` from r7), then
  `mov sp,r7; pop {r7,pc}`. The prologue is written when the function ends,
  into 20 reserved bytes; the unused bytes are cut out.
- Operands in registers are used directly, without the push/pop of the
  accumulator code. An instruction that computes r0 is changed to write the
  local's register itself. A post-increment whose value is unused is a
  single `add`. `add r0,rn,rm,lsl #s; ldr r0,[r0]` becomes
  `ldr r0,[rn,rm,lsl #s]`.

Instructions run on the 15 kernels of `Compiler_For_NARM/benchmarks`
(`narm_run.py --count`):

| Kernel | ncc before | ncc now | now / before | NARMCC -O2 --preemptive | ncc now / -O2 |
|---|---:|---:|---:|---:|---:|
| bits | 297,975 | 165,762 | 0.56 | 77,031 | 2.2 |
| bubble_sort | 435,418 | 202,444 | 0.46 | 71,626 | 2.8 |
| callbacks | 61,748 | 48,544 | 0.79 | 9,321 | 5.2 |
| crc32 | 96,393 | 59,521 | 0.62 | 38,932 | 1.5 |
| fib | 459,725 | 394,050 | 0.86 | 186,079 | 2.1 |
| fixedpoint | 240,776 | 134,824 | 0.56 | 68,262 | 2.0 |
| floats | 235,333 | 173,934 | 0.74 | 39,349 | 4.4 |
| globals | 120,096 | 90,262 | 0.75 | 21,535 | 4.2 |
| interp | 214,995 | 158,454 | 0.74 | 61,048 | 2.6 |
| matmul | 99,031 | 78,381 | 0.79 | 15,842 | 4.9 |
| quicksort | 136,100 | 56,935 | 0.42 | 33,040 | 1.7 |
| sieve | 355,943 | 194,973 | 0.55 | 73,136 | 2.7 |
| strings | 170,854 | 116,608 | 0.68 | 62,369 | 1.9 |
| structs | 531,622 | 432,842 | 0.81 | 150,450 | 2.9 |
| sum_array | 120,567 | 35,955 | 0.30 | 22,175 | 1.6 |

Geometric means: ncc now runs 0.62 times the instructions it did before,
and 2.6 times those of NARMCC `-O2` (before: 4.2 times). The kernels'
images are 25% smaller. Cycles on the board were not measured.
NARMCC is still ahead mostly on:
- temporaries, which ncc pushes to the stack;
- calls, where every argument goes through the stack;
- `float`, which goes through the FPU registers one operation at a time.

Checks, all in the emulator:
- `run_tests.sh`: 12 of 12.
- `bootstrap.sh`: stage 2 equals stage 1, and NARMCC still builds ncc to the
  same image.
- `big_test.sh`, the stress build included: passes.
- The 23 error tests give the same messages and exit codes as before.
  `e1` and `e19` first hung: when the lexer gave up inside a recorded body,
  the parser kept waiting for a `}`.
- The IDE tests pass with the ncc-built IDE (`bigfile_test` included) and
  with the NARMCC-built IDE, which now runs the new `ncc.narm`.
- Every image changed, so `regress.sh` was frozen again; the old reference
  is `build/ref_pre_reg/`.
- Code size: the ncc image `text` went from 244,916 to 220,372 bytes, and
  the ncc-built IDE from 113,670 to 94,292.

### Last verified (2026-12-24, emulator only)

NARM GPU interface 2.0 (firmware API 1.22): `narm_gpu_encode_primitive` is
gone and `narm_gpu_write_heap_during_pass` is new. Programs that use the GPU,
the IDE included, need that firmware and a GPU image with protocol 0.4.
- `run_tests.sh`: 12 of 12. `bootstrap.sh`: the three builds agree.
- The help, mouse, drag, comment and files tests pass.
- The new `narm_gpu_draw.tch` compiles after `narm.tch`. It was not run.

### Last verified (2026-12-08, emulator only)

- `run_tests.sh`: 9 of 9 programs match gcc. `wide.c` covers `long long`
  and `double`: literals and their types, all operators, shifts by every
  count, conversions both ways, NaN and -0.0, `++`/`--` and compound
  assignment through locals, globals, pointers and members, 64-bit
  arguments in registers, split across r3 and the stack, and on the stack,
  `switch` on `long long`, the new type names, `narm_mul_u64` and `sqrt`.
  `sdkwide.c` runs the SDK's 64-bit triangle-setup functions (copied from
  `narm_gpu_draw.tch` and `narm_gpu_triangle.tch`) on 1,500 random
  triangles.
- The emulator's numeric service (`tools/narm_run.py`) gives the same bits
  as the firmware's `native_numeric_runtime.h`, compiled on the PC, on
  103,000 operations (all 29 operations, with infinities, NaNs, subnormals
  and saturating conversions).
- `bootstrap.sh`: the three builds agree. The compiler's own source now uses
  `long long` and `double` (constant folding, float literals), so this also
  runs them through ncc and the numeric service.
- `build/ncc.narm` under Unicorn compiles `wide.c`, `sdkwide.c` and
  `floats.c` to the same images as `ncc_host`.
- The SDK headers `narm_gpu_draw.tch`, `narm_gpu_triangle.tch` and
  `narm_audio.tch` compile after `narm.tch`, and so does
  `programs/car_sim` (292 KB of code). Neither was run.
- `regress.sh`: all 32 corpus files give byte-identical images and
  messages to the reference compiler. The reference was frozen again after
  the 64-bit work (the old one is `build/ref_pre_wide/`); before that, every
  corpus file without 64-bit code gave the same image as the old
  reference.
- `big_test.sh`: a generated program past every old fixed table, with
  4,000 functions, 20,000 symbols, 12,000 fixups, 82 source files and a
  12,000-character string literal. The source is 785 KB and the image
  958 KB, with 857 KB of code.
  - Its output matches gcc's.
  - The host build swaps 1,845 pages in and 1,280 out at 128 pages.
  - `ncc.narm` itself, under Unicorn, compiles it in 54 s to the same
    image, swapping through the firmware file calls, and leaves no swap
    files behind.
  - A build with only 8 pages, a 4 KB window and 16-byte string pieces
    gives the same image after 254,475 page reads and 86,419 page writes.
- IDE session (both the ncc-built and the NARMCC-built IDE), with `ncc.narm`
  really running as a separate program for every build:
  - help, save as `hello.c`, build (11,461-byte image);
  - add an error line, build: the error is reported on line 7 and the cursor
    goes there;
  - cut the line, run: ncc builds, the program runs, the IDE comes back;
  - quit.
- `ncc.narm` missing: the IDE says so.
- An error inside an included header is shown with its file and line.
- The built `hello.narm` prints its text and waits for a key.
- `tests/ide/`, on both the ncc-built and the NARMCC-built IDE:
  - `mouse_test.py`: drag-select and paste, middle-button block cut and
    paste, double-click word, triple-click line, Shift+click, a gutter
    click, wheel, Shift+arrows, saving and quitting by clicking the bottom
    bar. The saved file matches the same edits done in Python.
  - `drag_test.py`: holding the pointer below the text scrolls the view and
    the selection follows it.
  - `comment_test.py`: a comment from line 1500 to 2500, with `/*` inside
    strings, escaped quotes and `//` comments before it, is coloured right
    when jumping forwards and back.
  - `bigfile_test.py`: on a 1.5 MB, 40,000-line file:
    - Ctrl+End and type, Ctrl+Home and type;
    - go to a line, find and replace;
    - select all, copy, paste at the end (3 MB);
    - save.
    The file matches, and no swap or `.sav` file is left behind. The whole
    session takes about 494 M instructions; before the block-at-a-time
    scans it took 1,436 M.

| IDE build | Code |
|---|---:|
| NARMCC | 69 KB |
| ncc | 92 KB |

ncc keeps up to four locals per function in registers (see "Register locals"); temporaries still go through r0, r1 and the stack.

### Next steps

- Run `ide.narm` on the board. Check:
  - real compile times;
  - free memory with a child program running;
  - that the row cache survives the child program;
  - what the screen shows while ncc runs (it draws nothing), and how long
    loading `ncc.narm` from SD adds to each build;
  - if you switch back to the IDE (Alt+F2) during a build, the IDE resumes
    early and reports "The compiler did not finish";
  - the mouse with a real PS/2 mouse: wheel direction, double-click timing,
    pointer flicker (it is redrawn over the text each frame);
  - editing speed with the swap files on a real SD card (the emulator's
    file calls cost nothing).
- On the board: run a program that uses `double` and `long long`, to check
  the numeric service calls for real.
- On the board: copy the new `ncc.narm` and `ide.narm`, rebuild a program,
  and time a benchmark kernel to see the register-locals gain in cycles.
- Add an undo command to the IDE.
- On the board: build and run `tests/c99.c`, `tests/bitf.c` and
  `tests/callconv.c` with the new `ncc.narm`.
- On the board, look at the file panel: how fast a big folder fills in, and
  whether typing stays smooth meanwhile (the emulator's file calls cost
  nothing).
