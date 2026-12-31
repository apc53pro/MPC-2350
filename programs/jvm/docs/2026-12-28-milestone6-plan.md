# JVM milestone 6 (title screen on the board) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the original classes of Minecraft 1.0 draw their title screen on the board's HDMI output, and mouse and keyboard work there.

**Architecture:** the drawing code of milestone 5 is already part of `java.narm`; only its lowest functions (`plat_gpu*`, `plat_input`) are empty on the board. They get bodies that call the firmware. New are the sharing of the screen between the text console and a window, a mouse pointer, and the recovery after another program used the GPU. The board emulator gets the GPU project's reference renderer as its GPU, so its pictures can be compared with the PC's.

**Tech Stack:** as in milestone 5. Nothing to download.

**Spec:** `docs/2026-12-27-jvm-design.md`, part 7 and "Milestones". State of the VM: `docs/milestone5-results.md`.

## What a trial showed (2026-12-28)

Done in a copy outside the project: the simplest bodies for `plat_gpu*`, and the reference renderer behind the board emulator. The two changed files and the scripts are in `build/draft/m6/`.

- **`java.narm` already draws.** `Triangle`, `Cube`, `Letters`, `Glass` and `Mirror` give the same pictures as the PC build, with no pixel different, and use at most 6.8 KB of the 24 KB C stack.
- **The original title screen appears in the board emulator.** The logo's picture equals the PC's pixel for pixel. The title pictures were compared by eye only, since their landscape turns with the clock. The first one is cut off on the right on both. The game ran on and was closed after ten pictures; C stack 6.9 KB.
- **Until the title:** 711 million bytecodes (counted on the PC), about 2,300 page reads and 650 writes to the swap file, 1,135 card calls for library files. Then per picture 9 passes, 1.13 MB sent, 1.05 MB read back, 0 or 1 page reads.
- **The mouse pointer is missing.** The firmware draws none for programs, so Java must.
- **The hidden picture is busy for most of a title frame.** Of 6.5 to 8.3 million bytecodes, only the first 1.0 million run before the game copies from the hidden picture for its blur. A pointer can only be moved while the hidden picture is free (see "Decisions").

**Estimate for one title frame on the board** (nothing of it is measured there):

| Part | Time |
|---|---:|
| 6.5 to 8.3 million bytecodes at 4 to 12 million a second | 0.5 to 2.1 s |
| 1 MB back from the GPU. The firmware fetches each byte by itself. | 0.3 to 0.5 s |
| 1.1 MB to the GPU, at about 6 MB a second | 0.2 s |
| Page reads from the card (0 or 1) | under 0.02 s |

## Decisions

| Question | Decision | Why |
|---|---|---|
| Console and window | The console has the screen until `Display.create`. While a window is open, text goes only to the log and into the console's lines. At the end, or after an error, the console comes back with that text. | Both use the same graphics memory, and an error must be readable |
| Pointer | Our own plain arrow, 12×19 pixels, that `src/board/pointer.c` puts on each picture just before it is shown. When only the mouse moved, the shown picture is copied to the hidden one (9.2 ms in the GPU, from its documentation), the arrow is moved, and the two change places. At most ten times a second. | Then the pointer does not wait for a frame that takes a second or two |
| When it can move | From a shown picture until the program's first pass for the next one. On Minecraft's title screen that is only the start of a frame, so it moves in jumps there. Clicks still land where the mouse really is. | The GPU has two pictures, and only the hidden one can be changed |
| Pointer hidden | While `Mouse.setGrabbed(true)`, and until a mouse has been seen | As on a PC |
| Mouse position | Kept by `src/input.c` from the movements; the firmware's own position is not used | `Mouse.setCursorPosition` then works, although the firmware has no such function |
| Reading input | Every 20 ms from `plat_poll`, also in the middle of a frame | The firmware keeps only 32 events. A held key fills that in about three seconds, and its release would be lost. |
| Another program had the screen (Alt+F2) | The VM asks for system events just before each pass and each show; the firmware then changes programs only at such a point. After the return all textures are sent again and the picture that was being drawn is dropped. | Its records are gone. The next frame draws everything. |
| Screen copies in textures at that moment | Lost, they become what the program last uploaded | Keeping a second copy would cost 2 MB of page traffic in every title frame |
| Java in background mode (Alt+F3) without the screen | It waits at its next drawing call | The firmware refuses GPU calls then |
| The GPU reports a failure | The log gets the link's status bytes; the GPU is reset once and everything is sent again. Three failures without a good picture between them end the VM with a message. | One bad pass must not end hours of play |
| Alt+F4 | Ends the VM at once, as now | The firmware leaves 250 ms, too little for a game to save |
| Library classes for windows and pictures | Stay on the card (about 1.4 MB) | The game makes about 1,100 card calls for them once, an estimated 15 to 30 s. In flash they would leave no room for anything else. |

## Global Constraints

- Nothing outside `programs/jvm/` changes. The GPU project's and Half-Life's tools are read, never written.
- No firmware or FPGA change, and no app-specific FPGA image.
- No Mojang file in the repository, in `java.narm`, on the prepared card folder or in anything shared. Pictures of the game made by tests stay in `build/`.
- Nothing in the VM asks whether the program is Minecraft.
- C code keeps no real address across anything that could swap. No `malloc` and no C library beyond `runtime.c` in the board build.
- GPU rules of `AGENTS.md`: textures stay in graphics memory and only changed parts are uploaded; a fence before memory is replaced that the GPU may still read; everything is uploaded again after a reset or focus loss.
- Limits: flash block below 7.4 MB, PSRAM data with the C stack below 7,000 KB, on-chip memory at most 256 KB, at least 6 KB of the C stack left. PSRAM has 1.2 KB free now: `ARENA` 6580 → 6572 KB and `STORE_KB` 4448 → 4440 (also in `tests/game_tests.py`).
- Commits only when Enzo asks. The project's checkout has unrelated changes.

## Review Focus

1. The screen is lost in the middle of a texture upload, a screen copy or the sending of records: no pass is ever submitted whose lists another program has overwritten.
2. An exception, `System.exit`, `vm_fatal` or Alt+F4 while a window is open: the text is on the screen and in the log, and the VM ends within the firmware's 250 ms after Alt+F4.
3. A key or button that is held while the screen is lost: it does not stay pressed for the program.
4. A program that never clears its picture, or shows without drawing: no trail of arrows.
5. A program that opens a window, closes it and prints on, or opens a second one.

## Files

| File | Responsibility |
|---|---|
| `src/board/gpu_board.c` | New: `plat_gpu*`, failures, lost screen, times |
| `src/board/pointer.c`, `pointer.h` | New: the arrow |
| `src/board/input_board.c` | New: the firmware's keys and mouse as `InputEvent`s |
| `src/board/plat_board.c`, `plat_board.h`, `console.c` | The end of the stand-ins; who has the screen |
| `src/plat.h` | `plat_window`, `plat_gpu_lost`; `repeat` in `InputEvent` |
| `src/gpu.c`, `src/native_gl.c`, `src/input.c`, `src/input.h` | The hidden picture's number is asked for late; dropped pictures; keys let go |
| `overlay/org/lwjgl/input/Keyboard.java`, `opengl/Display.java` | Repeated keys, closing |
| `src/plat_gpu_pc.c`, `tools/screen.cpp` | A lost screen on the PC, for tests |
| `tools/board_emu.py`, `tests/board_tests.py` | The real GPU model, mouse, keys and failures in the emulator |
| `tests/java/gl/Screen.java`, `tools/build_board.py`, `tools/board_report.py` | The check for the real board, `@screen` and `@minecraft` |

---

### Task 1: Drawing

**Files:** Create `src/board/gpu_board.c`; modify `src/board/plat_board.c`, `src/board/main_board.c`, `src/gpu.c`, `tools/board_emu.py`; test `tests/board_tests.py`.

**Interfaces:** Produces `board_emu.Board(..., pictures=FOLDER)`: GPU commands go to `build/pc/screen.exe` by the protocol of `src/plat_gpu_pc.c`, and `b.picture(n) -> numpy array 480×640×3` is the nth picture shown. In C: `plat_gpu`, `plat_gpu_write`, `plat_gpu_read` with the meaning in `src/plat.h`; `GPU_PRESENT` gets the firmware's second argument, a counting token.

- [ ] **Step 1:** Write `gl.pictures` in `tests/board_tests.py`: for `Triangle`, `Cube`, `Letters`, `Glass`, `Mirror`, `Atlas`, `Large` and `Extras`, the text and every picture before the program's end equal those of the PC build, pixel for pixel.
- [ ] **Step 2:** Run `python tests/board_tests.py gl.pictures`. Expected: FAIL, `There is no screen to draw on`.
- [ ] **Step 3:** Implement the three functions, and lower `ARENA` and `STORE_KB`. `gpu.c` asks for `GPU_BACK` only when it submits, reads or shows; `ready()` no longer does. The pointer needs that in Task 4.
- [ ] **Step 4:** Run `python tests/board_tests.py gl.pictures room` and `python tests/run_tests.py gl. gpu.`. Expected: all pass. `no.screen` in `board_tests.py` is replaced by `gl.pictures`; its check of `Window` moves to Task 2.

### Task 2: The console and a window share the screen

**Files:** Modify `src/plat.h`, `src/native_gl.c`, `overlay/org/lwjgl/opengl/Display.java`, `src/board/plat_board.c`, `src/board/console.c`; create `tests/java/gl/Ends.java`.

**Interfaces:** Produces `void plat_window(bool open)`: called by `Display.create` and `Display.destroy`. The PC's does nothing.

- [ ] **Step 1:** Write `gl.console`: `Ends` prints "before", opens a window, prints "during", shows two pictures and then, by its argument, throws, calls `System.exit(3)`, or closes the window, prints "after", opens a second window with one picture, closes it and returns. In all three cases the last picture is the console with "before", "during" and what followed; the windows' pictures hold no letters; the log has everything. A fourth case: Alt+F4 (`happens` 3) during the pictures ends the VM within 250 ms of the emulator's clock.
- [ ] **Step 2:** Run it. Expected: FAIL, the console draws over the window's records and the renderer refuses the pass.
- [ ] **Step 3:** Implement. `console_poll` draws nothing while a window is open. `plat_window(false)` and `plat_exit` call `console_lost()`.
- [ ] **Step 4:** Run `gl.console`, `gl.pictures` and all `console` tests. Expected: PASS.

### Task 3: Keys and mouse

**Files:** Create `src/board/input_board.c`; modify `src/plat.h`, `src/input.c`, `src/input.h`, `src/native_gl.c`, `src/plat_gpu_pc.c`, `overlay/org/lwjgl/input/Keyboard.java`, `tools/board_emu.py`; test `tests/unit/test_board.c`, `tests/board_tests.py`, `tests/java/gl/Keys.java`.

**Interfaces:** Produces `bool repeat` in `InputEvent`, `Board(..., keys={microseconds: [(usb_key, action, character)]}, mouse={microseconds: (dx, dy, buttons, wheel)})`; `uint8_t board_key_code(uint16_t usb)` (LWJGL's number, 0 for none); `void input_let_go(void)`: every held key and button gets its release.

- [ ] **Step 1:** Write the unit case `board.keys`: a → 30, Enter → 28, Escape → 1, F1 → 59, F12 → 88, up → 200, page down → 209, keypad Enter → 156, right Ctrl → 157, left Windows → 219, Pause and unknown → 0; no two USB keys give the same number. Write `gl.input`: `Keys` on the board prints what it prints on the PC for the same actions; a key held for five seconds of the emulator's clock during one long frame gives one press and one release, and repeats only after `Keyboard.enableRepeatEvents(true)`, for which `isRepeatEvent()` is true.
- [ ] **Step 2:** Run both. Expected: BUILD FAILED, then nothing printed.
- [ ] **Step 3:** Implement. The mouse interface is `0x101` through `get_interface`, as in `programs/hl1/src/platform/plat_narm.c`. Its buttons 1, 2 and 4 are LWJGL's 0, 1 and 2. Buttons come from comparing `buttons` of each event with the last one, so an event of the kind RESYNC needs nothing special. One wheel step is 120. `plat_poll` calls `input_poll` while a window is open; the console keeps the keyboard otherwise.
- [ ] **Step 4:** Run the tests and `python tests/run_tests.py gl.`. Expected: PASS.

### Task 4: The pointer

**Files:** Create `src/board/pointer.c`, `src/board/pointer.h`; modify `src/board/gpu_board.c`, `src/native_gl.c`; test `tests/board_tests.py`.

**Interfaces:** Consumes `input_mouse(0)`, `input_mouse(1)`. Produces `bool pointer_draw(uint32_t back)` (before each show) and `void pointer_poll(uint32_t milliseconds, bool back_free)` (from `plat_poll`), and `bool input_held(void)`.

- [ ] **Step 1:** Write `gl.pointer`, with a program that shows a blue picture, sleeps two seconds, shows a second one and holds the mouse. Checked: with the mouse at (100, 50) the arrow's black edge and white inside are there and all else is blue; during the sleep the mouse moves twice, and the pictures that follow have exactly one arrow at the new place; at the lower right edge the arrow is cut off; with the mouse held, or without a mouse, there is none; the emulator counts at most ten extra pictures a second; a program that shows without drawing leaves one arrow.
- [ ] **Step 2:** Run it. Expected: FAIL, no arrow.
- [ ] **Step 3:** Implement. The pixels under the arrow (12×19) are read back, kept in the program's memory, mixed with the arrow and uploaded to `0x280c00`, which `gpu.c` leaves free; `COPY_RECT` puts them on the hidden picture. To move it, `COPY_RECT` of the whole shown picture (source kind 0), then the kept pixels, then the arrow. For a program that does not clear, the kept pixels go back onto the hidden picture before its first pass.
- [ ] **Step 4:** Run `gl.pointer` and `gl.pictures`. Expected: PASS.

### Task 5: The screen is lost, the GPU fails

**Files:** Modify `src/plat.h`, `src/gpu.c`, `src/board/gpu_board.c`, `src/plat_gpu_pc.c`, `tools/screen.cpp`, `tools/board_emu.py`; test `tests/unit/test_gpu.c`, `tests/java/gl/Lost.java`, `tests/board_tests.py`.

**Interfaces:** Produces `bool plat_gpu_lost(void)`: true once after another program had the screen or the GPU was reset; it asks for system events first. For tests: the helper's command `GPU_LOSE = 0x201` fills graphics memory and both pictures with rubbish; a line `FRAME lost` in a keys file; `Board(..., gpu_fails={n: result})` for the nth pass.

- [ ] **Step 1:** Write `gpu.lost` (unit): two textures and a screen copy are drawn; after `GPU_LOSE` between two frames, and in the middle of one, the second picture after it is the same as without the loss. Write `gl.lost` (board): the screen goes away and comes back at each of 40 moments spread over three frames of `Lost`, which has textures, a copy and lists; the renderer never refuses a pass, and the last picture is right. Write `gl.failing`: one pass answers −5, and the pictures go on; a key and a button held when the screen goes away are both released for the program afterwards; three in a row end the VM with status 2 and a message on the console.
- [ ] **Step 2:** Run them. Expected: FAIL, the renderer refuses a list full of rubbish.
- [ ] **Step 3:** Implement. `gpu.c` asks `plat_gpu_lost()` at the start of a flush, again after its last upload and right before the pass, before a show and around a screen copy. If it is true: `gpu_lost()`, the waiting records are dropped, and until the next show nothing is submitted or shown. The board's calls wait while the answer is −4. After −5: status bytes of `0x104` to the log, `GPU_RESET` (`0x106`), then as lost. Input: `input_let_go()`.
- [ ] **Step 4:** Run the tests, `gl.pictures` and `python tests/run_tests.py gl. gpu.`. Expected: PASS.

### Task 6: A check for the real board, and times

**Files:** Create `tests/java/gl/Screen.java`; modify `src/board/gpu_board.c`, `tools/build_board.py`, `tools/board_report.py`; test `tests/board_tests.py`.

**Interfaces:** With `-Xstats`, every 20 pictures one line `[frames] 21-40: 1480 ms each: 190 sending, 35 waiting, 610 reading back`. At the end, one line `[screen]` as on the PC. `Screen` prints lines `part NAME ok|WRONG MS ms` and `all right`, which `board_report.py` already understands.

- [ ] **Step 1:** Write `card.screen`: `@screen` on the prepared card ends with `all right` in the emulator. With a GPU that swaps red and blue (an option of the emulator) it says `WRONG`.
- [ ] **Step 2:** Run it. Expected: FAIL, `/java/screen.txt` is missing.
- [ ] **Step 3:** `Screen` draws, reads its picture back with `glReadPixels` and compares: corner colors, a texture, depth, blending, a screen copy, 2,000 polygons in several passes, 60 textures of 256×256 that do not fit at once. Then it measures: 1 MB read back, 1 MB sent, 2,000 polygons, 60 pictures shown. Last it shows a field for mouse and keys, writes each event to the log and ends with Escape, or after 60 s.
- [ ] **Step 4:** Add `screen.txt` and `minecraft.txt` (`-Xstats -cp mc.jar net.minecraft.client.Minecraft`) to the card. Correct its README: stopping is Alt+F4, not F4; what `@screen` and `@minecraft` do, how long they take, and that the game keeps its files in `/java/.minecraft`.
- [ ] **Step 5:** Run `python tests/board_tests.py card`. Expected: PASS.

### Task 7: The title screen

**Files:** Modify `tests/board_tests.py`, `tests/game_tests.py`.

- [ ] **Step 1:** Write `game.title` for the board: `@minecraft` with the user's `1.0.jar` in the emulator, whose clock advances 3 ms at each look (about the board's pace). The mouse is moved off the buttons first, because the highlighted one fails the check. At the tenth picture of the title the checks `wrong_title` of `tests/game_tests.py` hold, and the arrow is where the mouse is. Then a click on "Options..." shows the options, and "Done" and "Quit Game" end with status 0.
- [ ] **Step 2:** Run it alone, in the background. Look at the pictures. A fault first gets a small program in `tests/java/gl`.
- [ ] **Step 3:** Write down from the log: card calls, page reads, bytes sent and read, C stack.

### Task 8: Everything together

**Files:** Create `docs/milestone6-results.md`; modify `docs/2026-12-27-jvm-design.md` where it was wrong.

- [ ] **Step 1:** Run the PC suites (normal; 24, 64 and 100 pages; pages moved; collection at every step; aligned), `javac_tests.py` and `board_tests.py`. Expected: 0 failed.
- [ ] **Step 2:** `python tools/build_board.py --card`. Check that no Mojang file is in `build/board/card`.
- [ ] **Step 3:** One fresh reviewer checks everything against this plan. Fix what matters, each with a test that is seen to fail first, and run all suites again.
- [ ] **Step 4:** Write the results, with everything that only the board can show marked as open, and the instructions for Enzo's run.

## Enzo's board run

The milestone is done when the title screen has been seen on HDMI. In this order, since each step rules out causes for the next:

1. `@real` (milestone 3) and `@screen`: about a minute each, plus the first start's installation.
2. `@minecraft`: 3 to 6 minutes until the title, then a picture every 1 to 3 seconds. The Print Screen key saves a picture on the card.
3. `out.txt` of each run, and what was seen.

## Not in this milestone

- Drawing a world: fog, light, clouds, items (milestone 7). "Singleplayer" may be opened, but a world will not look right.
- Making frames faster. The measured `[frames]` lines decide what is worth it. Faster read-back or the open-file service would need firmware changes, which are Enzo's decision.
- Sound, and the five small defects listed in `milestone5-results.md`.
