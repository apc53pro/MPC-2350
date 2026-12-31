# JVM milestone 8 (open files, sound, method handles) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the VM keeps its files on the card open, Minecraft's sound effects are heard, and programs that use `java.lang.invoke` run, up to Java 8's own JavaScript engine.

**Architecture:** the swap file and the last few files read stay open through the firmware's new file commands; without them the VM works as today. OpenAL's state lives in C, sound data in swappable memory, and small rings in fixed memory feed the firmware's voice table. Method handles use OpenJDK's own `java.lang.invoke` classes unchanged; the VM adds what HotSpot adds: linking call sites, `MethodHandleNatives`, and hidden classes.

**Tech Stack:** as in milestone 7. Firmware API 1.23 for open files, audio interface 2.0. Nothing to download.

**Spec:** `docs/2026-12-27-jvm-design.md`, "Milestones" and part 7. State of the VM: `docs/milestone7-results.md`. Firmware: `OPEN_FILE_DESIGN.md`, `AUDIO_VOICE_TABLE_DESIGN.md`, `audio_mixer.h`, `native_abi.h`.

## What a trial showed (2026-12-28)

Done in a copy outside the project, on the PC build. The trial's sources and scripts are in `build/draft/m8/trial/`. They show the way and are not finished code. The board program was not built from them. Open files were not tried, only counted.

**Method handles work.** About 190 lines of C, 50 of Java, and small changes elsewhere were enough.
- `Handles.java` prints the same as real Java 8, except for one stack trace: the library's hidden helper methods show up in it. Also with 24 pages, with moving pages, and with a collection at every step.
- **Java 8's JavaScript engine (Nashorn) ran a script** with a recursive function, JSON, a sorted array and a Java list. The output is the same as real Java's: 65 million bytecodes, 0.7 s on the PC. With the board's memory it took 12 s on the PC, because 465,000 pages were unpacked.

**Sound works up to OpenAL.** The original game found its sound files, decoded them, and asked OpenAL to play them, with a stand-in that wrote down each call.
- **One fault in today's VM:** the game's sound library reserves 32 buffers of 5 MB. Java allows as much direct memory as the heap (96 MB), so the sound system died with `OutOfMemoryError`. The buffers are hardly touched, so with a higher limit they cost almost nothing.
- Six sounds were compared with ffmpeg's decoding: at most 2 of 32,768 steps apart.

| Measured | |
|---|---:|
| Decoding a new effect of 0.3 to 0.5 s | 19 to 25 M bytecodes, once per sound |
| Decoding music | about 50 M bytecodes per second of music |
| Page reads until just inside the world, sound off / on | 25,300 / 27,500 |
| The same after 45 more pictures | 54,500 / 62,800 |
| A longer run with walking and digging | 99,300 / 141,000 to 146,000 |
| 128 KB less memory taken from the page frames | +2% page reads, +6% unpacking |
| 128 KB less memory taken from the page store | +9% page reads |
| Swap file at the end of 45 pictures | 111 to 118 MB |

At the board's 4 to 12 million bytecodes a second, **a new effect comes 2 to 6 seconds late the first time**, and music would need 4 to 12 times the board's speed.

**What open files should save.** The firmware's design estimates 4 ms per 4 KB page through an open file, against 13.5 ms measured today. `file_bench.narm` has not run on the board yet.

| Card reads only | Today | Estimate |
|---|---:|---:|
| To the title (3,200 pages) | 43 s | 13 s |
| Loading the world (14,000) | 3.2 minutes | 1 minute |
| A picture in the world (630 to 780) | 8.5 to 10.5 s | 2.5 to 3 s |

## Decisions

| Question | Decision | Why |
|---|---|---|
| Swap file | One handle for reading and writing. 256 MB reserved in one piece at the start, else 128 MB, else a file that grows as today. | In one piece, no position costs a table lookup. A full card shows at the start instead of during a save. |
| Reserved but unwritten parts | Written in order from the start | On exFAT, a write far past the last one fills the gap first, which can take minutes |
| Other files | The three other handles hold files that were read twice in a row. The one unused for longest is closed. | Opening costs about as much as one read today, so a single read would gain nothing |
| Writes by Java programs | Stay as they are, by path. A held file is closed first. | A run with walking and digging makes about 240 such writes, and more than 6,000 to the swap file. |
| Card changed while running | The swap file is opened again without emptying it, and a random mark in its first 32 KB is compared. Wrong mark: the VM stops and says so. | The firmware's design asks for this |
| Older firmware | API 1.23 is asked for at run time. Without it: today's calls, and one line in the log. | `tools/build_narm.py` belongs to Half-Life and writes 1.22 |
| Where sound data lives | In the VM's swappable memory. Eight fixed rings of 16 KB feed the firmware, a voice for each. | Decoded, the effects are 35 MB. The firmware needs samples at fixed addresses. |
| Memory for it | `FRAMES` from 400 to 366 (136 KB) | Cheaper than taking it from the store, see the table |
| A stall longer than a ring (174 ms mono, 87 ms stereo at 44.1 kHz) | Silence, then the sound goes on where it would be. Nothing repeats. | The VM can be busy for long, for example in a collection |
| More than eight sounds at once | The quietest have no ring but keep running, silently | The game has 32 sources and seldom uses more than a few |
| Distance and direction | OpenAL 1.1's default distance formula, mono sounds panned with equal power. No Doppler effect, no cones: said once in the log. | That is what the game's library uses |
| Direct memory | The limit is 256 MB unless `-Dsun.nio.MaxDirectMemorySize` is given | It is address space, not memory. The VM has 384 MB of it for this, and each 5 MB buffer takes 8 MB. |
| Music | Off in our `options.txt` (`music:0.0`), effects on (`sound:1.0`) | Decoding cannot keep up. It can be turned on, and then stutters. |
| Sound files | The user copies `newsound` from their own `.minecraft/resources`. Not part of the card folder. | They are Mojang's |
| Method handles | OpenJDK's Java code unchanged. Lambdas keep their own path in C. | Tried. A lambda through the library would cost far more. |
| Nashorn | A test, if the installed JDK has it. Not in `java.narm`. | The hardest test of method handles at hand |

## Global Constraints

- Nothing outside `programs/jvm/` changes. No firmware or FPGA change, and no app-specific FPGA image. The GPU project's and Half-Life's tools are read, never written.
- No Mojang file in the repository, in `java.narm`, on the prepared card folder or in anything shared. Sounds, worlds and pictures of the game stay in `build/`. The user's real `.minecraft` is only read.
- Nothing in the VM asks whether the program is Minecraft, and none of the game's methods is replaced.
- C code keeps no real address across anything that could swap. No `malloc` and no C library beyond `runtime.c` in the board build.
- Limits: flash block below 7.4 MB, PSRAM data with the C stack below 7,000 KB (about 2 KB are free), on-chip memory at most 364 KB (the VM uses 236; the JIT design wants 96 more), at least 6 KB of the C stack left. No static buffer above 600 bytes for method handles; the trial's `d[8000]` must go.
- The audio mixer runs on the other core and reads the voice table every 2.67 ms. Only the eleven program-owned words of a voice are written, `start` last.
- `BOARD_MEMORY` in `tests/game_tests.py` becomes `-Xframes=366 -Xstore=4440K -Xmx=96M`.
- Commits only when Enzo asks. The project's checkout has unrelated changes.

## Review Focus

1. The card is pulled and put back, or exchanged, while the swap file is open: the VM goes on with the right card and never writes to the wrong one. (Task 1)
2. A program reads a file, writes it, renames it, and reads it again, with the path in other letter case: always the new contents. (Task 2)
3. The VM is busy for a second in the middle of a sound: silence, no buzzing, and the sound still ends. (Task 3)
4. A program deletes a buffer or source that is playing, or ends without `AL.destroy`: no old sound goes on, and nothing reads freed memory. (Task 4)
5. A bootstrap method throws, or two threads reach a new call site together: the exception arrives as in real Java, and both use the same target. (Task 7)

## Files

| File | Responsibility |
|---|---|
| `src/board/plat_board.c` | Handles: swap file, held files, remounting |
| `src/mem.c` | Room for the mark, size of the reserved file |
| `src/sound.h`, `src/sound.c` | New: OpenAL's sources and buffers, rings, distance and panning |
| `src/native_al.c`, `overlay/org/lwjgl/openal/{AL,AL10}.java` | The functions for programs |
| `src/plat.h`, `src/plat_sound_pc.cpp`, `src/board/sound_board.c` | New: the voice table on the board; on the PC the firmware's own `audio_mixer.h` writes a WAV file |
| `src/handles.h`, `src/handles.c`, `overlay/java/lang/invoke/VmLink.java` | New: linking, `MethodHandleNatives`, hidden classes |
| `src/interp.c`, `ops.inc`, `refmap.c`, `gc.c`, `link.c`, `classfile.c`, `lambda.c` | Call-site instructions, roots, the hidden words of `MemberName` |
| `src/launch.c`, `src/vm.h`, `src/start.c` | `-Xsound=FILE`, direct memory, `-Xstats` lines |
| `tools/board_emu.py`, `tools/build_pc.py`, `tools/build_board.py`, `tools/board_report.py`, `tools/make_world.py` | Commands 0x0b to 0x0f, audio interface, card folder |
| `tests/unit/test_sound.c`, `tests/java/al/*.java`, `tests/sound_tests.py`, `tests/java/invoke/*.java`, `tests/gen/Sites.java`, `tests/board_tests.py`, `tests/game_tests.py` | Tests |

---

### Task 1: The swap file stays open

**Files:** Modify `src/plat.h`, `src/plat_pc.c`, `src/board/plat_board.c`, `src/mem.c`, `src/start.c`, `tools/board_emu.py`, `tools/board_report.py`; test `tests/board_tests.py`, `tests/unit/test_board.c`.

**Interfaces:** Produces `bool plat_open_swap(PlatFile *, const char *path)`, called once in `mem_start`. `PlatFile` gets `int handle` (0: none) and `uint32_t mark`. Swap place `n` lies at `32768 + n * 4096`. `plat_board.c`: `static int32_t card_open(const char *path, uint32_t flags, uint32_t reserve)`. The emulator gets `api_minor` (22 or 23), `remount()` and counts of calls by handle.

- [ ] **Step 1:** Give the emulator commands 0x0b to 0x0f, with the rules of `OPEN_FILE_DESIGN.md`: 4 files a program, one writer or many readers, −2 for all old handles after `remount()`, −7 when `reserve` is above its free space, path commands refused on an open file, reserved bytes filled with 0xa5. `NARM_IDE/tools/narm_run.py` has an example.
- [ ] **Step 2:** Write the board tests. `swap.open`: a program that swaps 2,000 pages gets the right data, all swap traffic goes through one handle, and writes to new places go up in order. `swap.reserve`: with room for 200 MB, 256 fails and 128 is taken; with 20 MB, the file grows as today. `swap.old`: with API minor 22, today's calls and the line `[files] this firmware keeps no files open`. `swap.remount`: after `remount()` in mid-run the program ends correctly; with another card's file there, the VM ends with `the card was changed` and that file is untouched.
- [ ] **Step 3:** Run `python tests/board_tests.py swap.`. Expected: FAIL, no handle used.
- [ ] **Step 4:** Implement. A result of −2 closes the handle, opens the file again with `READ | WRITE`, compares the mark, and repeats the call once. `-Xstats` says `[stats] swap file: 256 MB reserved, open` or how it differs.
- [ ] **Step 5:** Run `python tests/board_tests.py swap. files. card room` and `python tests/run_tests.py mem.`. Expected: PASS.

### Task 2: Files that are read again stay open

**Files:** Modify `src/board/plat_board.c`; create `tests/java/files/Again.java`; test `tests/board_tests.py`.

**Interfaces:** Produces `static int32_t held_read(const char *path, void *to, uint32_t at, uint32_t bytes)`, used by `plat_read` and `plat_read_at`, and `static void held_drop(const char *path)` (NULL: all), called before each write, create, remove and rename. Three places.

- [ ] **Step 1:** Write `files.Again`: read a file five times, write it by path, read it, rename it, read it under the new name, make the old name anew with other contents, read both. The same with the path in capitals. Rename the folder above it. Four files read in turn, 20 rounds. Compare with real Java on the PC. In the emulator also check: no path command is refused because of a held file, never more than 4 files are open, and one jar read 100 times costs at most 2 reads by path.
- [ ] **Step 2:** Run `python tests/board_tests.py files.Again`. Expected: FAIL at the count of reads by path.
- [ ] **Step 3:** Implement. Paths are compared without regard to case, as `same()` does. If a file cannot be opened, it is read by path. A −2 drops all held files.
- [ ] **Step 4:** Run `python tests/board_tests.py files. swap.`. Expected: PASS. Write down page reads and calls for `game.world`'s counts.

### Task 3: Rings that never repeat

**Files:** Create `src/sound.h`, `src/sound.c`, `tests/unit/test_sound.c`; modify `src/plat.h`, `tools/build_pc.py`.

**Interfaces:** Consumes the layout of `NativeAudioVoiceV2` (72 bytes), copied as `Voice` with a `_Static_assert` on its size. Produces:

```c
enum { RINGS = 8, RING_BYTES = 16384, SOURCES = 64 };
bool sound_start(void);                 // false: no audio
void sound_stop(void);
void sound_hush(uint64_t now);          // callable from anywhere: silences what was already played
void sound_feed(uint64_t now);          // only where memory may be swapped: fills the rings
void sound_play(uint32_t source); void sound_halt(uint32_t source); void sound_pause(uint32_t source); void sound_rewind(uint32_t source);
bool plat_sound(Voice *table, uint32_t count);   // NULL: none
```

- [ ] **Step 1:** Write `test_sound.c` with the firmware's `audio_mixer.h`, a made-up clock and a buffer that counts up from 1. Check: a sound longer than three rings comes out sample for sample at 48,000 Hz and pitch 1; at 11,025, 44,100 and 192,000 Hz and pitch 0.5 and 2 it lasts as long as it should, within one block; a stall of 50 ms, 1 s and 60 s with only `sound_hush` called, and with nothing called: every sample heard is either in order or 0; two queued buffers join without a gap; a loop repeats; pause and play go on at the same sample; a ninth sound that is louder takes the ring of the quietest, which is at the right place when it gets a ring back.
- [ ] **Step 2:** Run `python tests/run_tests.py sound.`. Expected: FAIL, no `sound.c`.
- [ ] **Step 3:** Implement. The voice loops over its whole ring. What was played follows from `position`, and from the clock once more than half a ring's time has passed since the last look. After the end of a sound the ring is filled with zeros, and the source stops when the end has been played.
- [ ] **Step 4:** Run the test. Expected: PASS.

### Task 4: OpenAL for programs

**Files:** Create `src/native_al.c`, `src/plat_sound_pc.cpp`, `src/board/sound_board.c`, `tests/java/al/{Tones,Places,Queue,Wrong}.java`, `tests/sound_tests.py`; modify `AL.java`, `AL10.java`, `src/launch.c`, `src/start.c`, `src/interp.c`, `src/board/plat_board.c`, `src/board/main_board.c`, `tools/board_emu.py`.

**Interfaces:** Consumes Task 3. Produces the functions of `AL10` that the stubs already name, `-Xsound=FILE` on the PC, and an audio interface 0x0700 in the emulator that runs the PC's mixer.

- [ ] **Step 1:** Write the programs and tests. `al.Tones`: three sine tones of known pitch, mono and stereo, 8 and 16 bit; the WAV file's strongest frequency is within 2 Hz. `al.Places`: gain, listener gain, distance 1, 4 and 16 with two rolloffs, and a source left, right and behind; levels are worked out in the test from OpenAL 1.1's formula `ref / (ref + rolloff * (d - ref))` and equal-power panning, within 2%. `al.Queue`: buffers queued, processed and taken back, with `AL_BUFFERS_PROCESSED` and the states of a source as in the specification. `al.Wrong`: wrong names, deleting a playing buffer (`AL_INVALID_OPERATION`), deleting a playing source (it stops), `alGetError` resets; a program that ends in mid-sound leaves no voice playing. `java.Direct`: 32 direct buffers of 5 MB can be reserved, and asking for 300 MB in all gives `OutOfMemoryError`, not a stopped VM.
- [ ] **Step 2:** Run `python tests/run_tests.py al. java.Direct`. Expected: FAIL, functions not supported; `OutOfMemoryError`.
- [ ] **Step 3:** Implement. `alBufferData` copies to swappable memory. `sound_feed` runs in the interpreter's regular `plat_poll` and in sleeping; `sound_hush` in `board_attend`. Without audio `AL.create` throws `LWJGLException`, and the log says why. While another program has the screen, sounds go on.
- [ ] **Step 4:** Run `python tests/run_tests.py al. java. sound.` and `python tests/board_tests.py al. room`. Expected: PASS, and memory within the limits.

### Task 5: The game with sound

**Files:** Modify `tools/make_world.py` (`OPTIONS`), `tools/build_board.py`, `tests/game_tests.py`, `tests/board_tests.py`.

**Interfaces:** Produces `game.sound`; `options.txt` on the card with `music:0.0` and `sound:1.0`.

- [ ] **Step 1:** Write `game.sound`: the settled world, a copy of the user's `newsound` in the test's folder, walk and dig, `-Xsound`. Check: no exception from the sound system; the log of OpenAL calls has at least one step on grass and one digging sound; the WAV file is not silent at that moment. Without `newsound` the test says so and is skipped. The other game tests keep the sound off.
- [ ] **Step 2:** Run it. Before Tasks 3 and 4 it fails. Listen to the WAV file.
- [ ] **Step 3:** Extend `card`: no sound file is in the card folder. README: copying `newsound`, that new sounds come late, that music stutters and how to switch it on. The free space to keep on the card goes from 200 to 300 MB (Task 1).
- [ ] **Step 4:** Run `game.world` with sound off and on and write down the counts. More than a quarter above the trial's table needs an explanation.

### Task 6: Method handles

**Files:** Create `src/handles.h`, `src/handles.c`, `overlay/java/lang/invoke/VmLink.java`, `tests/java/invoke/{Handles,Trace}.java`; modify `ops.inc`, `src/interp.c`, `src/refmap.c`, `src/gc.c`, `src/link.c`, `src/classfile.c`, `src/start.c`, `tools/library.py`; test `tests/java_tests.py`.

**Interfaces:** Produces the instructions `CALL_BASIC`, `CALL_SITE`, `LINK_TO`; `bool handle_site(Thread *, Ref cls, uint32_t cp, uint32_t what, uint32_t *site)` with 0 a constant, 1 `MethodHandle.invoke`, 2 `invokedynamic`; `Ref member_target(Ref member)`; `void handles_each_root(Ref (*visit)(Ref))`. `MemberName` objects end with two hidden words: the method or field, and a spare.

- [ ] **Step 1:** Take the trial's `Handles.java` as `invoke.Handles`. Add handles with 1, 5 and 20 arguments with `long` and `double` between them, `invokeSpecial`, an interface method missing in the object's class, a private and a varargs method, and a `VolatileCallSite`. `invoke.Trace`: stack traces through handles.
- [ ] **Step 2:** Run `python tests/run_tests.py invoke.`. Expected: FAIL, `not supported yet`.
- [ ] **Step 3:** Implement after the trial. The operand stack grows by one word only in methods with such a call. Methods with `@LambdaForm.Hidden` get `MF_HIDDEN`. `getMemberVMInfo` and `expand` work instead of throwing. A site's two words are written so that a collection never sees half of it.
- [ ] **Step 4:** Run `python tests/run_tests.py invoke. java. features.` normally, with 24 pages, with `-Xshake` and with `-Xgc-always`. Expected: PASS.

### Task 7: Other uses of `invokedynamic`, and JavaScript

**Files:** Modify `src/handles.c`, `src/lambda.c`, `src/interp.c`; create `tests/gen/Sites.java`, `tests/java/invoke/script.js`; test `tests/java_tests.py`, `tests/board_tests.py`.

**Interfaces:** Consumes Task 6. Produces `bool lambda_known(Ref cls, uint32_t cp)`: the call site is `LambdaMetafactory`'s and stays with `lambda.c`.

- [ ] **Step 1:** Write `gen/Sites.java`, which makes a class file as `gen/Odd.java` does, since `javac` never makes these: `ldc` of a method type and of each of the nine kinds of method handle; `invokedynamic` with an own bootstrap method with 0, 1 and 3 constants, returning constant, mutable and volatile sites; a bootstrap that throws, returns null, and returns a site of the wrong type. Two threads meet a new site together 100 times. `invoke.js`: Nashorn runs the trial's script plus regular expressions, exceptions, closures and a Java interface made from a function.
- [ ] **Step 2:** Run `python tests/run_tests.py invoke.`. Expected: FAIL in `Sites`.
- [ ] **Step 3:** Implement. If two threads link one site, the first result counts. A failed bootstrap leaves the site unlinked.
- [ ] **Step 4:** Run all `invoke.` tests in the four settings of Task 6, and `invoke.Handles` on the board emulator. Expected: PASS, at least 6 KB of the C stack left.

### Task 8: Everything together

**Files:** Create `docs/milestone8-results.md`; modify `docs/2026-12-27-jvm-design.md` (open files, sound, method handles).

- [ ] **Step 1:** Run the PC suites (normal; 24, 64 and 100 pages; pages moved; collection at every step; aligned), `javac_tests.py` and `board_tests.py`, with independent parts side by side. Expected: 0 failed.
- [ ] **Step 2:** `python tools/build_board.py --card`. Check that no Mojang file, sound or world is in `build/board/card`.
- [ ] **Step 3:** One fresh reviewer checks everything against this plan. Fix what matters, each with a test that is seen to fail first, and run all suites again.
- [ ] **Step 4:** Write the results, with everything that only the board can show marked as open, and the instructions for Enzo's run.

## Enzo's board run

1. `file_bench.narm`. It shows whether open files are as fast as hoped, and it takes about a minute or two. This can be done today, before anything is built.
2. The new card folder, then `@real` and `@screen`. Both are still open from milestones 3 to 7.
3. Copy `newsound` from your `.minecraft/resources` to `/java/.minecraft/resources/newsound`, and the settled world as in milestone 7.
4. `@minecraft`. A click on a button should make a sound, some seconds late the first time. Then the world, a few steps, and digging.
5. `out.txt` of each run, and what was heard.

## Only the board can show

- Every time in this plan, above all what a page costs through an open file.
- Whether sounds are clean while the card is busy. On the board both share the memory bus, and the emulator has no such effects.
- How loud it is, and whether left and right are the right way round.

## Not in this milestone

- Fluent music. Only faster code can bring it (JIT design).
- Java programs' own writes through open files.
- Sound input, Doppler effect, `EFX`, MIDI and `javax.sound`.
- Speed of method handles. A call through one costs about 9.5 times a plain call (measured on the PC).
