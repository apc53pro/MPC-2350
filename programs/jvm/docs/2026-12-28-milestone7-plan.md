# JVM milestone 7 (a world on the board) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** in the original Minecraft 1.0 on the board, one can load a world, walk, break a block, save, quit, and find the block still missing after a restart.

**Architecture:** the drawing code gets the three things a world needs and a menu does not: a second texture looked up at each corner (the game's light), fog, and lamps for items and creatures. All three end up in the corner colors that the GPU already mixes. The program's clock gets a least time per picture, so that the game moves on although a picture takes many seconds. A world is prepared on the PC and copied to the card.

**Tech Stack:** as in milestone 6. Nothing to download.

**Spec:** `docs/2026-12-27-jvm-design.md`, part 7 and "Milestones". State of the VM: `docs/milestone6-results.md`.

## What a trial showed (2026-12-28)

Done in a copy outside the project, on the PC build. The changed sources, scripts, a world and pictures are kept in `build/draft/m7/`. They show the way and are not finished code. The board program was not built from them.

- **The goal is reached on the PC.** The unchanged game loaded a world, the player walked, broke a grass block, saved and quit to the title. A new start of the VM loaded the world with the hole in it (`hole.png`, `loaded-again.png`).
- **Today's code stops on entering a world**, at `glActiveTexture`. Fog and lamps draw nothing.
- **64 MB of Java heap are too few.** The game says "Out of memory!" while loading. A fresh world needs 78 MB and a settled one 67 MB. With `-Xmx=96M` the VM's own memory still fits: 6,487 of 6,572 KB in the PC build, whose tables are somewhat larger than the board's.
- **A fresh world is expensive.** Its first 306 chunks hold 130,000 waiting updates of sand and gravel. The game works through 1,000 a tick, and for every chunk that it saves it searches the whole list. With the board's memory, one picture of the save menu then unpacked 1.58 million pages, and saving takes at least 8 such pictures. After about 170 ticks and a second load of about 110, saving was cheap.

Counted with the board's memory (`-Xframes=400 -Xstore=4440K -Xmx=96M`) and the shortest view distance:

| | Bytecodes | Page reads | Write calls | Pages unpacked |
|---|---:|---:|---:|---:|
| Loading, fresh world | 1,990 M | 44,400 | 4,800 | 486,000 |
| Loading, settled world | 1,160 M | 19,300 | 2,100 | 245,000 |
| A picture with about one tick, fresh | 18 M | 1,460 | 60 | 8,700 |
| A picture with about one tick, settled | 19 M | 730 | 31 | 7,400 |
| Save and quit, settled | 266 M | 8,700 | 330 | 37,000 |

**Estimate for the board with the settled world.** It uses 4 to 12 million bytecodes a second, 13.5 ms per page read and 38.5 ms per write call, as measured in milestone 2. Unpacking a page was never timed on the board; 0.3 to 1 ms is a guess from the PC's 13 µs.

| | Time |
|---|---:|
| Loading, after the title | 9 to 15 minutes |
| A picture with one tick | 15 to 23 s |
| Walking 4 blocks, or breaking a grass block (about 20 ticks each) | 5 to 8 minutes |
| Save and quit | 3 to 4 minutes |

## Decisions

| Question | Decision | Why |
|---|---|---|
| Second texture | Looked up at each corner, between its four nearest texels, and multiplied into the corner's color. Any size works. | The GPU draws one texture at a time (design, part 7). The game's light changes from block corner to block corner anyway. |
| How a program finds it | `GL_ARB_multitexture` becomes true. The version stays 1.1 and `GL13` keeps throwing. | Claiming OpenGL 1.3 would promise cube maps and more. The game takes the ARB functions; tried. |
| Fog | A share per corner, from its distance in depth. Textured: corner color × (1 − fog), the share in the color's top byte, fog color in the effects word. Untextured: mixed into the corner color. | The GPU's documented way, 4 bytes more a polygon |
| Lamps | Ambient light and two directional lamps with ambient and diffuse parts, the material being the current color. No shine, no spot lamps, no point lamps: said once in the log. | That is what the game uses. OpenGL's own formula, nothing special. |
| Vignette (`GL_ZERO, GL_ONE_MINUS_SRC_COLOR`) | The texture is sent with inverted colors, and drawn with the GPU's darkening | Exact, and no GPU change |
| Light and normals in display lists | Light as two shorts, normals as three bytes: 4 bytes each per corner, only when present | A picture reads 77,000 corners from lists, and each byte is page traffic |
| Time | New setting `-Xpicture=MS`: the program's clock moves at least so much from picture to picture. `minecraft.txt` uses `-Xclock=1000 -Xpicture=50`: nearly every picture has exactly one tick, in menus too. | With `-Xclock=10` time stands still in a world. A clock slow enough for a world would make menus wait 20 s for a click. |
| Sleeping | When all threads sleep, the VM waits as long as the program asked in real time, then moves the clock to that moment | At `-Xclock=1000`, a sleep of 10 ms would otherwise take 10 s |
| Holding keys | New setting `-Xlatch`: while Scroll Lock is on, a pressed key or mouse button stays down until it is pressed again or Scroll Lock goes off | Digging needs the button held for about 20 pictures, so 5 to 8 minutes |
| World | `tools/make_world.py` makes one on the PC with the user's own jar, lets it settle, and puts it in `build/world/`. The user copies it. It is not part of the prepared card folder. | On the board a new world takes about 12 billion bytecodes, then hours until saving is cheap. It stays possible. |
| Game settings | Our own `options.txt` on the card: shortest view, fast graphics, no smooth light, no clouds, sound off | It holds only settings, nothing of Mojang's |
| Player's name | `Player` as an argument | Without it, the game makes a new name and new files at each start |

## Global Constraints

- Nothing outside `programs/jvm/` changes. The GPU project's and Half-Life's tools are read, never written.
- No firmware or FPGA change, and no app-specific FPGA image.
- No Mojang file in the repository, in `java.narm`, on the prepared card folder or in anything shared. Worlds and pictures of the game stay in `build/`. The user's real `.minecraft` is only read.
- Nothing in the VM asks whether the program is Minecraft, and none of the game's methods is replaced.
- C code keeps no real address across anything that could swap. No `malloc` and no C library beyond `runtime.c` in the board build.
- GPU rules of `AGENTS.md`: textures stay in graphics memory and only changed parts are uploaded; a fence before memory is replaced that the GPU may still read; everything is uploaded again after a reset or focus loss.
- Limits: flash block below 7.4 MB, PSRAM data with the C stack below 7,000 KB (about 8 KB are free), on-chip memory at most 256 KB, at least 6 KB of the C stack left.
- `tests/game_tests.py`: `BOARD_MEMORY` gets `-Xmx=96M`.
- Commits only when Enzo asks. The project's checkout has unrelated changes.

## Review Focus

1. The light texture is changed between two draws of one picture, or only a part of it: each draw uses the texels of its moment. (Task 1)
2. A polygon with fog and light reaches behind the viewer or over the clip edge: no jump in color where it is cut. (Task 2)
3. One thread sleeps or waits with a time limit while another computes: the clock is not moved ahead. (Task 5)
4. The screen is lost or the window closes while keys are latched: nothing stays pressed, and the next window starts clean. (Task 6)
5. The card is full while the game saves: the log says so, the VM goes on, and the world still loads. (Task 8)

## Files

| File | Responsibility |
|---|---|
| `src/gl.h`, `src/gl.c` | State of two texture units, fog, lamps, normals, offset; lists with light and normals |
| `src/gl_draw.c` | Light, lamps and fog at each corner; cutting them |
| `src/gpu.h`, `src/gpu.c` | Fog color in the records, inverted textures |
| `src/native_gl.c`, `overlay/org/lwjgl/opengl/{GL11,ARBMultitexture,ContextCapabilities}.java` | The functions for programs |
| `src/start.c`, `src/start.h`, `src/thread.c`, `src/launch.c`, `src/vm.h` | `-Xpicture`, sleeping, `-Xlatch` |
| `src/input.c` | Held keys |
| `tools/make_world.py` | New: a settled world, made on the PC |
| `tools/build_board.py`, `tools/board_report.py`, `src/mem.c` | Card folder, times |
| `tests/java/gl/{Lights,Fog,Lamps,Pace,Latch}.java`, `tests/unit/test_gl.c`, `test_gpu.c`, `tests/{gl,game,board}_tests.py` | Tests |

In all drawing tests the expected colors are worked out in the test from OpenGL 1.1's formulas, never copied from a picture of ours. The allowed difference is 2 of 255 before the picture's 16-bit rounding.

---

### Task 1: The second texture

**Files:** Modify `src/gl.h`, `src/gl.c`, `src/gl_draw.c`, `src/native_gl.c`, `GL11.java`, `ARBMultitexture.java`, `ContextCapabilities.java`; create `tests/java/gl/Lights.java`; test `tests/gl_tests.py`, `tests/unit/test_gl.c`.

**Interfaces:** Produces `GlArrays.light`; `gl.bounds[2]`, `gl.textured[2]`, `gl.unit`, `gl.light_at[2]`, a matrix stack of four for unit 1; list bits `GL_HAS_LIGHT = 4` (two shorts) and `GL_HAS_LIGHT_FLOAT = 16` (two floats, when the array's type is not `GL_SHORT`). Java: `glActiveTextureARB`, `glClientActiveTextureARB`, `glMultiTexCoord2fARB`. Units other than 0 and 1 are `GL_INVALID_ENUM`.

- [ ] **Step 1:** Write `gl.Lights`: a 16×16 second texture of known colors, its matrix scaled by 1/256 and moved by 8 texels as the game does it. A white quad and a textured quad, each by array, by `glBegin`, from a display list, and with one `glMultiTexCoord2fARB` for all corners. A 32×8 second texture. Between two draws of one picture, one row of the texture is changed with `glTexSubImage2D`. Unit 1 switched off gives the plain color again. `glPushAttrib` and `glPopAttrib` around all of it restore both units.
- [ ] **Step 2:** Run `python tests/run_tests.py gl.Lights`. Expected: FAIL, `Function is not supported`.
- [ ] **Step 3:** Implement. Calls that name a texture (`glBindTexture`, `glTexImage2D`, `glTexParameter`, the matrix mode 0x1702) work on the active unit. `gl_draw` copies a texture of up to 256 texels to a table once per change; `gpu.c` counts changes in `uint32_t gpu_texture_edits`. Larger ones are read texel by texel.
- [ ] **Step 4:** Correct `gl.Extras`, which expects the functions to be missing. Run `python tests/run_tests.py gl. gpu.`. Expected: PASS.

### Task 2: Fog

**Files:** Modify `src/gl.h`, `src/gl.c`, `src/gl_draw.c`, `src/gpu.h`, `src/gpu.c`, `src/native_gl.c`, `GL11.java`; create `tests/java/gl/Fog.java`; test `tests/gl_tests.py`, `tests/unit/test_gpu.c`.

**Interfaces:** Produces `uint32_t fog` in `Look`: 0 for none, else `1 << 24 | color`; the top byte of `GpuCorner.rgb` is the amount of fog, 0 to 255. `Vertex` gets `float fog`, `ATTRIBUTES` becomes 11.

- [ ] **Step 1:** Write `gpu.fog` (unit): textured quads with amounts 0, 128, 255 and a slope, opaque, by opacity and with clipping, against `(texture*corner + fog*amount) / 255`. Write `gl.Fog`: `GL_LINEAR`, `GL_EXP` and `GL_EXP2` at five distances, textured and not, with light; a long floor that passes under the viewer and out of the clip rectangle, whose color is checked at 40 points along it; fog switched off by `glDisable` and by `glPopAttrib`.
- [ ] **Step 2:** Run both. Expected: FAIL, no fog.
- [ ] **Step 3:** Implement. Distance is the absolute depth before the viewer. e^−x comes from `src/fdlibm.c`. `between()` also has to cut the top byte of the color. A textured polygon with any amount above 0 needs the record's flag for corner colors.
- [ ] **Step 4:** Run `python tests/run_tests.py gl. gpu.`. Expected: PASS.

### Task 3: Lamps and normals

**Files:** Modify the same files as Task 2; create `tests/java/gl/Lamps.java`.

**Interfaces:** Produces `GlArrays.normal`, list bit `GL_HAS_NORMAL = 8`, `gl.lamp[2]` with `ambient[3]`, `diffuse[3]`, `way[3]`. Corners between `glBegin` and `glEnd` keep their own light position and normal (36 bytes instead of 24).

- [ ] **Step 1:** Write `gl.Lamps`: a cube turned by 30° and 40°, lit as the game does it (two lamps, model ambient 0.4, diffuse 0.6); each visible side's color against `current * (model + Σ(ambient + max(0, n·way) * diffuse))`. The lamp's direction is turned by the matrix of the moment when it is set. The cube scaled by 0.5: brighter as in OpenGL without `GL_RESCALE_NORMAL` or `GL_NORMALIZE`, the same as before with either. By array, by `glNormal3f`, from a list. A normal changed inside `glBegin`.
- [ ] **Step 2:** Run it. Expected: FAIL, all sides have the current color.
- [ ] **Step 3:** Implement. Normals go through the inverse transposed 3×3 part of the model matrix, worked out once per draw. Without `GL_COLOR_MATERIAL` the material is OpenGL's default (0.2 and 0.8). `GL_SPECULAR`, `GL_SHININESS` and lamps with w ≠ 0 are said once in the log.
- [ ] **Step 4:** Run `python tests/run_tests.py gl. gpu.`. Expected: PASS.

### Task 4: Offset and the vignette

**Files:** Modify `src/gl_draw.c`, `src/gl.c`, `src/gpu.h`, `src/gpu.c`, `src/native_gl.c`, `GL11.java`; test `tests/java/gl/Extras.java`, `tests/java/gl/Glass.java`, `tests/unit/test_gpu.c`.

**Interfaces:** Produces `bool negative` in `Look`: the texture's colors are inverted in graphics memory. `glPolygonOffset` is a real function.

- [ ] **Step 1:** In `gl.Extras`: a second polygon on the first one with offset −3, −3 is seen whole, and with +3, +3 not at all. In `gl.Glass`: `glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR)` with a texture gives `behind * (1 − texture*color)`. In `gpu.negative`: one texture drawn plain, inverted and plain again in one picture is right three times.
- [ ] **Step 2:** Run them. Expected: FAIL.
- [ ] **Step 3:** Implement. The offset is `units / 65536` toward or away from the viewer, plus `factor` times the polygon's slope in depth. When a texture changes between plain and inverted, waiting records go out first, then it is uploaded again.
- [ ] **Step 4:** Run `python tests/run_tests.py gl. gpu.`. Expected: PASS.

### Task 5: Time

**Files:** Modify `src/vm.h`, `src/launch.c`, `src/start.c`, `src/start.h`, `src/thread.c`, `src/native_gl.c`; create `tests/java/gl/Pace.java`; test `tests/gl_tests.py`, `tests/error_tests.py`, `tests/java/Clocks.java`.

**Interfaces:** Produces `-Xpicture=MS` (0 to 1000, `config.picture`), `void vm_picture(void)` called by `Display.update` after each shown picture. `vm_deadline` now gives a moment of the program's clock, and `threads_pick` compares with `vm_nanos()`.

- [ ] **Step 1:** Write `gl.Pace` with `-Xclock=1000 -Xpicture=50`: 20 pictures without work take 950 to 1,050 ms of both `nanoTime` and `currentTimeMillis`. In `java.Clocks` with `-Xclock=1000`: `Thread.sleep(200)` takes 200 to 300 ms outside and at least 200 ms inside; `wait(200)` and `parkNanos` likewise; while a second thread computes for 300 real ms, a sleeping thread does not wake early and the clock moves less than 5 ms; without either setting the two clocks run as before. `errors.clock` expects today's long sleeps and is rewritten for the new rule; it also checks that `-Xpicture=1001` and `-Xpicture=x` are refused.
- [ ] **Step 2:** Run them. Expected: FAIL, unknown setting; the sleep takes 200 s, so give the test a limit of 10 s.
- [ ] **Step 3:** Implement. Both clocks get the same added time, and neither ever goes back.
- [ ] **Step 4:** Run `python tests/run_tests.py gl. errors. java.Clocks java.Threads`. Expected: PASS.

### Task 6: Keys that stay down

**Files:** Modify `src/vm.h`, `src/launch.c`, `src/input.c`; create `tests/java/gl/Latch.java`; test `tests/gl_tests.py`, `tests/board_tests.py`.

**Interfaces:** Produces `-Xlatch` (`config.latch`). Uses key 70 (Scroll Lock), which `input_board.c` already delivers.

- [ ] **Step 1:** Write `gl.Latch`, which prints events and the state of W and of button 0 in each picture. With `-Xlatch`, Scroll Lock pressed once: W down and up gives one press and it stays down; W again gives the release and no press; the same for button 0; Scroll Lock again releases what is still down. A key already down when Scroll Lock is pressed behaves normally. Without `-Xlatch` everything is as today. `lost` and closing the window release everything and switch the latch off.
- [ ] **Step 2:** Run `python tests/run_tests.py gl.Latch`. Expected: FAIL, unknown setting.
- [ ] **Step 3:** Implement in `src/input.c` only, so that PC and board behave the same. The program still receives Scroll Lock itself.
- [ ] **Step 4:** Run `python tests/run_tests.py gl.` and `python tests/board_tests.py gl.input`. Expected: PASS.

### Task 7: A world on the PC

**Files:** Create `tools/make_world.py`; modify `tests/game_tests.py`.

**Interfaces:** Produces `python tools/make_world.py [JAR]`: makes `build/world/New World/` if it is not there and prints its path. `game_tests.play(folder, keys, settings) -> pictures`, `game_tests.blocks(world) -> {(x, y, z): number}` for the chunks around the player, read from the region files in Python.

- [ ] **Step 1:** Write `make_world.py`. It drives the game by a keys file with `-Xclock=1000 -Xpicture=50`: "More World Options...", seed `6021703070335953551`, create; 180 ticks, save and quit; load, 110 ticks, save and quit. The trial's world with that seed stands on open ground near trees, at −222, 106.
- [ ] **Step 2:** Write `game.play` on a copy of that world: walk 40 ticks, look down, hold the button 40 ticks, save and quit, "Quit Game". Checks: status 0; the player in `level.dat` is more than 3 blocks from where they were; at least one grass block near the player is now air; the log has no "draws nothing". Then a second VM loads the world: the middle 200×200 pixels of its picture differ from the last one before saving by less than 3 on average. Write `game.light`: with the player's picture at noon, the ground under the trees is darker than the open ground, and the farthest ground is nearer to the fog's color than the near one.
- [ ] **Step 3:** Run `game.play` and `game.light`. Before Tasks 1 to 6 they fail on entering the world. Look at the pictures. A fault first gets a small program in `tests/java/gl`.
- [ ] **Step 4:** Write `game.world`: loading, 45 ticks, save and quit with `BOARD_MEMORY`, ending with status 0. Compare its counts with the table above; more than a quarter above it needs an explanation. Split the run so that no part takes more than about two minutes on the PC.

### Task 8: The board

**Files:** Modify `tools/build_board.py`, `tools/board_report.py`, `src/mem.c`, `src/start.c`, `tests/board_tests.py`.

**Interfaces:** `minecraft.txt` becomes `-Xstats -Xclock=1000 -Xpicture=50 -Xlatch -Xmx=96M -cp mc.jar net.minecraft.client.Minecraft Player`. The card folder gets `.minecraft/options.txt`. With `-Xstats`, `[stats] store` also says how long squeezing and unpacking took, and each `[frames]` line also has page reads and pages unpacked.

- [ ] **Step 1:** Extend `card`: both files are there with these contents, and no file of the folder comes from the game or a world. Extend the README text: copying the world to `/java/.minecraft/saves`, holding keys with Scroll Lock, the times from this plan, and that the power may only go off after "Quit Game".
- [ ] **Step 2:** Write `game.save` for the emulator: `@minecraft` with the user's jar and the settled world; load, walk with Scroll Lock for 5 ticks, break the block in front, save and quit, "Quit Game". The card's region files show the missing block, and the PC build loads the world. Write `game.full`: the same world with a card that has 100 KB left; the log names the failure, the title comes back, and the PC build still loads the world.
- [ ] **Step 3:** Run `python tests/board_tests.py card room`, then each `game.` test alone in the background, with a limit of 3,600 s (the title alone took 576 s in milestone 6). Expected: PASS, at least 6 KB of the C stack left, and `room` within the limits.
- [ ] **Step 4:** If memory runs out, `STORE_KB` goes down in steps of 40 KB (also in `game_tests.py`). Write down page reads, card calls, bytes sent and the C stack.

### Task 9: Everything together

**Files:** Create `docs/milestone7-results.md`; modify `docs/2026-12-27-jvm-design.md` (Minecraft's clock, heap size, settled worlds).

- [ ] **Step 1:** Run the PC suites (normal; 24, 64 and 100 pages; pages moved; collection at every step; aligned), `javac_tests.py` and `board_tests.py`. Expected: 0 failed.
- [ ] **Step 2:** `python tools/build_board.py --card`. Check that no Mojang file and no world is in `build/board/card`.
- [ ] **Step 3:** One fresh reviewer checks everything against this plan. Fix what matters, each with a test that is seen to fail first, and run all suites again.
- [ ] **Step 4:** Write the results, with everything that only the board can show marked as open, and the instructions for Enzo's run.

## Enzo's board run

The milestone is done when this has been seen on HDMI. Steps 1 and 2 are still open from milestones 3 to 6 and come first, because they rule out causes for the rest.

1. `@real` and `@screen`, about a minute each.
2. `@minecraft` until the title appears.
3. `python tools/make_world.py` on the PC (some minutes). Copy `build/world/New World` to `/java/.minecraft/saves/` on the card.
4. `@minecraft`, "Singleplayer", the world, "Play Selected World". Wait 9 to 15 minutes.
5. Move the mouse a little and wait for the next picture. Scroll Lock on, press W once; after some pictures press it again. Look at the ground, press the left button once, and again when the block is gone.
6. Scroll Lock off, Escape, "Save and quit to title", "Quit Game". Start again and load the world.
7. `out.txt` of each run, and what was seen. Steps 4 to 6 take about an hour.

## Only the board can show

- Every time in this plan, above all what unpacking a page costs.
- Whether fog and light have the right colors on the real GPU. The emulator uses the GPU project's reference renderer.
- Whether playing at 15 to 23 seconds a picture is bearable. `-Xpicture=100` would give two ticks per picture.

## Not in this milestone

- Sound and method handles (milestone 8).
- Making a tick faster. The new times say what is worth it: unpacking pages, or fewer card reads. The open-file service needs a firmware change, which is Enzo's decision.
- The crosshair's inverted colors (it stays white), the glint on enchanted items, and the End portal's surface.
- A new world made on the board as a tested case. It should work, but takes hours.
- Saving the whole running program at power-off.
