# Milestone 6: Java's graphics on the board

2026-12-28. Checked on the PC and in the board emulator. **Nothing of it has run on the real board.**

## Result

`java.narm`, the program for the board, starts the unchanged Minecraft 1.0 in the emulator and shows its original title screen. The arrow follows the mouse and buttons light up under it. "Options..." opens the options, "Done" goes back, and "Quit Game" ends the program with status 0.

The emulator runs the board's machine code. The pictures come from the GPU project's reference renderer. The firmware's side (events, focus, results of GPU calls) is imitated from reading its source, so a misreading there would not show in any test.

## What was built

- **Drawing** through the firmware's GPU calls (`src/board/gpu_board.c`).
- **Sharing the screen:** a window takes it from the console and gives it back at its end, with everything that was printed.
- **Keyboard and mouse** (`src/board/input_board.c`), with key repeats, and an **arrow** (`src/board/pointer.c`) that also moves while the program computes, until it begins to send the next picture.
- **Recovery** when another program had the screen or the GPU fails. After three failures in a row the VM ends with a message.
- **`@screen`**, a check of the graphics for the board that also measures times.
- **`-Xclock=N`**: a second for the program takes N real ones. See below.

## Minecraft's clock

This was not in the plan. The game's timer counts no time at all if more than one second passes between two pictures. The menu then never reacts to a click. A picture is expected to take 1 to 3 seconds on the board, so the title screen would have looked right and been dead.

`-Xclock=10` slows the clock that Java programs see (`nanoTime`, `currentTimeMillis`, `sleep`, `wait`, `park`). It works for any program and changes nothing in the game. `minecraft.txt` uses it. The menu then reacts as long as a picture takes less than ten seconds; the landscape turns ten times slower. Milestone 7 needs it too.

## Only the board can show

- Whether anything appears at all, and in the right colors.
- The time for a picture. **1 to 3 seconds is an estimate**, and so are the minutes until the title appears.
- The real speed of sending to the GPU and reading back.
- Whether the arrow moves smoothly enough while the game computes.
- Alt+F2 and back, Alt+F4, and the firmware's text over the picture.

## On the board

1. Copy `build/board/card/java` to the root of the SD card. Delete an old `/java` first, but keep your own files from it, such as `mc.jar`. The folder already contains the class library.
2. Start `/java/java.narm`, type `@screen`. It should say "all right"; then try the mouse and a few keys. Escape ends it. Keep `/java/out.txt`.
3. Put your `1.0.jar` at `/java/mc.jar`, start again, type `@minecraft`. Nothing may happen on the screen for many minutes. "Quit Game" ends it. Keep `out.txt` again.

`python tools/board_report.py out.txt` sums up a log.

## Different from a PC

- What milestone 5 lists (nearest texels, 16 steps of opacity, no fog yet) still holds.
- A new window's first two pictures start black, and the arrow starts in the middle.
- After another program had the screen, a texture that was only copied from the screen goes back to what the program gave it.
- `Display.destroy` ends OpenGL; calls after it throw.
- A program that never clears its picture can keep the firmware's text in it, if it draws while that text is shown. `Display.isDirty` tells it to draw again.

## Tests

| Run | Passed | Failed |
|---|---:|---:|
| Normal | 233 | 0 |
| 24 pages, 2 for new objects, 128 KB store | 228 | 0 |
| 100 pages, 1 MB store | 228 | 0 |
| 64 pages, 256 KB store, pages moved all the time | 228 | 0 |
| The same, and a collection at every step | 227 | 0 |
| Stops at misaligned accesses | 232 | 0 |
| Compiler tests (`javac_tests.py`) | 35 | 0 |
| Board emulator | 168 | 0 |

The board run is on the final code. After the runs in lines 2 to 4, 6 and 7 only `src/board/gpu_board.c` changed, which the PC build does not contain.

The full run after the review's fixes found one more fault: the first fix for Alt+F4 looked at the clock before each of the thousands of small transfers of a title picture, and in the emulator the menu was dead again. The VM now looks after every 16 KB. Some tests also ran into their time limits while the PC was busy with other work; they pass with longer limits.

## The review

One fresh reviewer checked everything and found six defects. All are fixed, and each test failed on the old code first:

| Defect | Test |
|---|---|
| Alt+F4 was not noticed while a program sent textures or read the screen, so the firmware killed the VM and the log lost lines | `gl.busy` |
| After Alt+F2 and back, the next picture was thrown away | `gl.still`, `gpu.lost` |
| The firmware's text could stay in a still picture for good | `gl.banner` |
| A forced switch between programs was taken for a GPU failure | `gl.lost` |
| A GPU reset takes 1 to 10 seconds; the log is now written before it | `gl.failing` |
| Keys and clicks from before a window opened reached it | `gl.twice` |

Still open, both small: Alt+F4 during a GPU reset loses the "closed" line. If the mouse moves at one exact moment while the firmware's text is shown, a program that never clears may keep an old arrow; the reviewer tried and could not make it happen.

## Memory

PSRAM with the C stack: 6,992 KB of 7,000. Flash: 308 KB of code besides the class library. The title screen uses 6.7 KB of the 24 KB C stack.
