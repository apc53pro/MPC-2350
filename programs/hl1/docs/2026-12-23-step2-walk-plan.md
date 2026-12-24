# Step 2: Walk One Map Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A NARM program that loads a converted map from SD and lets the player walk through it on the MPC-2350, with measured frame rate and SD speed.

**Architecture:** A C11 program built with GCC. It loads `.hlp` packages into one static arena, moves the player with Valve's `pm_shared` code over collision code adapted from Xash3D, and draws with its own BSP renderer that writes GPU records directly. The same source also builds as a PC test program with a fake platform layer.

**Tech Stack:** Arduino-Pico's `arm-none-eabi-gcc` 14.3, `narm_image.py`, MSYS2 gcc for PC tests, Python `unittest`, Unicorn, the Nano-20K-GPU timing model.

**Spec:** `docs/2026-12-23-hl1-port-design.md`

## Global Constraints

- Everything stays under `MPC-2350_Firmware/programs/hl1`. Do not change firmware, compiler, SDK or FPGA files.
- No MPC3D code. Its `gpu_cost.cpp` may be *run* as a measuring tool.
- The renderer writes GPU records itself. It does not include `narm_gpu_draw.tch`. The triangle plane arithmetic may be adapted from there.
- `vendor/` stays unmodified. Adapted Xash3D files are copied to `src/`, keep their GPL header and say what changed.
- No game data in tracked files. Nothing is committed unless Enzo asks.
- Graphics memory: `0x280000..0x7FFFFF`. An upload is 1 to 956 bytes. Color and depth buffers are 640x480 in 300 tiles of 32x32.
- Unchanged surfaces are never uploaded twice while resident (firmware `AGENTS.md`).
- Registers: `r9` is the data base and `r10` the runtime context. Build with `-ffixed-r10`.
- Targets: about 15 FPS in typical rooms. Below about 8 FPS, stop and rethink.

## Test maps

| Map | Why |
|---|---|
| `c1a0` | Typical indoor map, 3,695 faces |
| `c2a5` | Large outdoor map, 5,357 faces |
| `c5a1` | Largest map data, 2,369 KB |

## Review Focus

1. **The package is missing, truncated or an old version:** show a plain message naming the file, wait for Escape, exit cleanly. (Task 3)
2. **The player leaves the map or starts inside a wall:** no crash. Outside the map, draw every surface in view instead of using visibility data. (Tasks 4 and 5)
3. **More triangles than the record buffer holds:** drop the farthest world surfaces and count them on screen. Never overrun the buffer. (Task 6)
4. **Focus is lost and regained:** forget which textures are resident, upload again, and pause input meanwhile. (Task 7)
5. **A long frame, such as an SD read:** split movement into steps of at most 50 ms, so the player cannot pass through walls. (Task 4)

## File Structure

| Path | Responsibility |
|---|---|
| `tools/build_narm.py` | GCC build, linker script, pointers to relocations, image |
| `tools/tests/test_build_narm.py` | Packer tests under Unicorn |
| `src/platform/plat.h`, `plat_narm.c`, `plat_pc.c` | Time, files, input, GPU commands, sound-free |
| `src/core/arena.c`, `package.c`, `mathlib.c` | Memory, `.hlp` loading, vectors |
| `src/core/trace.c` | Hull traces, adapted from Xash3D `pm_trace.c` |
| `src/core/move.c` | Fills `playermove_t` and runs Valve's `PM_Move` |
| `src/render/world.c` | Visibility, tree walk, clipping, projection |
| `src/render/surfcache.c` | Baking surfaces and managing graphics memory |
| `src/render/records.c` | Triangle setup, tile lists, passes, presentation |
| `src/render/overlay.c` | Text and timing display |
| `src/main.c`, `src/probe.c` | The walk program and the hardware probe |
| `tests/pc/` | PC tests |

---

### Task 1: Build tool

**Files:** Create `tools/build_narm.py`, `tools/tests/test_build_narm.py`

**Interfaces — Produces:** `build(sources: list[Path], out: Path, *, name: str, includes=(), defines=(), stack=32768, hot_symbols=()) -> BuildInfo(flash, sram, data, bss, relocations)`, and the same as a command line.

It extends the approach of `programs/pacman_gpu/build_gcc.py`:

- Flags: `-O2 -mcpu=cortex-m33 -mthumb -mfloat-abi=softfp -mfpu=fpv5-sp-d16 -fPIC -msingle-pic-base -mpic-register=r9 -mno-pic-data-is-text-relative -ffixed-r10 -Wl,--emit-relocs`, and the image flag `uses_fpu`.
- Every `R_ARM_ABS32` in initialized data becomes a relocation: to data, to flash, or `RELOC_THUMB_FUNC` for functions. Constants that contain pointers move from flash to data.
- Functions marked `HL_HOT` go in `.hot`, written as a `CODE_SRAM_PREFER` section. Flash and SRAM are not a fixed distance apart, so calls between them go through function pointers. The tool rejects any direct branch from one to the other and names both functions.

- [ ] **Step 1: Write the tests.** Each builds a small C file and runs it under Unicorn with `narm_image.load_unicorn`:
  - `test_pointer_table`: a constant array of three strings and one of two function pointers give the right results at two different load addresses.
  - `test_float`: `1.5f * 4.0f` stored to memory is `6.0f`.
  - `test_hot_call`: a hot function called through a pointer, and calling back through one, returns 42.
  - `test_direct_hot_branch`: a direct call into `.hot` fails the build and names the symbol.
  - `test_large_bss`: a 7 MB static array builds, and `BuildInfo.bss` reports it.
- [ ] **Step 2:** Run `python -m unittest tests.test_build_narm` in `tools`. Expected: import error.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run again. Expected: 5 pass.

### Task 2: Hardware probe

**Files:** Create `src/platform/plat.h`, `src/platform/plat_narm.c`, `src/probe.c`

**Interfaces — Produces (`plat.h`):**

```c
uint32_t plat_micros(void);
int      plat_file_size(const char *path, uint32_t *size);              // 0 on success
int      plat_file_read(const char *path, void *to, uint32_t at, uint32_t bytes);
int      plat_file_write(const char *path, const void *from, uint32_t at, uint32_t bytes);
int      plat_key(unsigned hid);
void     plat_mouse(int *dx, int *dy);                                  // since the last call
int      plat_focus_event(void);                                        // 1 lost, 2 regained
int      plat_gpu(unsigned command, const uint32_t *args, unsigned words);
void     plat_sleep(unsigned ms);
void     plat_exit(int status);
```

The probe measures, 64 times each, and reports the median and worst:

- SD reads of 4, 32 and 128 KB at random offsets in a map package. This is the delay behind on-demand sounds and animations.
- Uploads of 64 KB to graphics memory.
- 10,000 calls of a small function in flash, PSRAM-backed data reads, and the same function in SRAM.

It shows the results on screen and writes `/hl/probe.txt` to the SD card.

- [ ] **Step 1:** Write `test_probe` in `test_build_narm.py`: under Unicorn with mocked services, the probe exits with 0 and writes a `probe.txt` with one line per measurement.
- [ ] **Step 2:** Run it. Expected: fail, no source.
- [ ] **Step 3:** Implement, and build `data/sd/hl/probe.narm`.
- [ ] **Step 4:** Run it. Expected: pass.
- [ ] **Step 5: Give it to Enzo.** Work continues without waiting. When the results arrive, add them to the design. If a 32 KB read takes over 50 ms at worst, on-demand sounds need a plan for hiding the delay.

### Task 3: Memory and packages

**Files:** Create `src/core/arena.c`, `src/core/package.c`, `src/core/hl_map.h`, `src/platform/plat_pc.c`, `tests/pc/run.py`, `tests/pc/test_package.c`

**Interfaces — Produces:**

```c
void *arena_alloc(uint32_t bytes);             // 8-byte aligned; NULL when full
uint32_t arena_mark(void);  void arena_release(uint32_t mark);
typedef enum { PKG_OK, PKG_MISSING, PKG_DAMAGED, PKG_VERSION, PKG_MEMORY } PkgStatus;
PkgStatus map_load(const char *path, HlMap *map);
```

`hl_map.h` declares one struct per section, with `_Static_assert` on every size in the step 1 table. `HlMap` holds a pointer and a count for each section. The arena is one static array of 5 MB.

- [ ] **Step 1: Write the PC tests:** a good package loads with the counts Python wrote; a missing file, a file cut by one byte, version 2 and a 1 KB arena each return their own status; a failed load gives its memory back. Fixtures come from `hlconv` and the synthetic BSP.
- [ ] **Step 2:** Run `python tests/pc/run.py`. Expected: compile failure.
- [ ] **Step 3:** Implement. Check the header, version, section bounds and record sizes before using any pointer.
- [ ] **Step 4:** Run again, then with `HL_VALVE` set, load all 103 packages. Expected: all pass.

### Task 4: Collision and movement

**Files:** Create `src/core/trace.c`, `src/core/move.c`, `tests/pc/test_move.c`, `tests/pc/xash_reference.c`

**Interfaces — Produces:**

```c
void move_init(const HlMap *map);
typedef struct { float origin[3], velocity[3], angles[3]; int hull, on_ground, water_level; } Player;
typedef struct { float forward, side, up; unsigned buttons; } MoveInput;
int  move_spawn(Player *p);                    // at info_player_start; 0 if there is none
void move_player(Player *p, const MoveInput *in, float seconds);
```

- `vendor/halflife/pm_shared/pm_shared.c` is compiled unmodified. `move.c` supplies the callbacks it uses.
- Solid submodels, such as closed doors, stay where the map puts them. A clip head node of -1 means no collision.
- Movement settings are Half-Life's defaults: gravity 800, max speed 320, step 18, accelerate 10, friction 4, stop speed 100.
- `seconds` is divided into steps of at most 0.05.

- [ ] **Step 1: Write the tests**
  - `test_trace_matches_xash`: 20,000 random traces per test map, with standing, crouching and point hulls. Fraction, end position and plane equal those of the unmodified Xash3D functions, bit for bit.
  - `test_falls_and_stands`: after 2 seconds from spawn, the player is on the ground in `c1a0` and `c2a5`.
  - `test_long_frame`: one call of 1.0 s against a wall ends on the same side as twenty of 0.05 s.
  - `test_start_in_wall`: 5 seconds of input from inside solid finishes without a crash.
- [ ] **Step 2:** Run them. Expected: compile failure.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 5: Visible surfaces

**Files:** Create `src/render/world.c`, `tests/pc/test_world.c`

**Interfaces — Produces:**

```c
typedef struct { float x, y, z, inv_w, s, t; } ScreenVert;     // pixels, depth 0..1, texels
typedef void (*FaceSink)(int face, const ScreenVert *v, int count, float nearest);
void world_draw(const HlMap *map, const float origin[3], const float angles[3], float fov, FaceSink sink);
```

- Marks leaves from visibility data only when the camera's leaf changes. In solid or outside the map, it marks all leaves.
- Walks front to back, dropping nodes outside the view and faces pointing away.
- Clips to the near plane at 4 units and to the screen edges. Faces flagged as not drawn are skipped.
- Submodels are drawn at their map position after the world.

- [ ] **Step 1: Write the tests**
  - `test_square`: the synthetic face seen straight on gives four vertices at the hand-computed pixels.
  - `test_behind` and `test_back_face`: the sink is never called.
  - `test_near_clip`: a face crossing the near plane gives finite vertices, all on screen.
  - `test_nothing_missing`: from 50 random open positions per map, every face hit by a grid of 64x48 traces from the camera is among those sent to the sink.
- [ ] **Step 2:** Run them. Expected: compile failure.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 6: Records and surface cache

**Files:** Create `src/render/records.c`, `src/render/surfcache.c`, `tests/pc/test_records.c`, `tests/pc/test_surfcache.c`, `tests/pc/raster.c`

**Interfaces — Produces:**

```c
void rec_begin(uint32_t clear_rgb565);
int  rec_triangle(const ScreenVert v[3], const GpuTexture *tex, uint32_t rgb);  // tex NULL: flat; 0 if full
int  rec_submit(void);
typedef struct { uint32_t base; uint16_t width, height, pitch, s0, t0; uint8_t mip; } GpuTexture;
int  surf_get(const HlMap *map, int face, int mip, GpuTexture *out);   // 0: draw the average color
void surf_begin_frame(uint32_t upload_budget);
void surf_forget_all(void);
```

**Graphics memory:** tile table and lists at `0x280000`, two record buffers after them so one can be filled while the other draws, and the rest for surfaces. Record buffers hold 2,048 textured triangles each (1,310,720 bytes for both).

**Surface cache**

- A baked texel is the texture color times the light, with light interpolated between samples 16 texels apart. All light styles count as fully on in this step.
- Mip choice: the level whose texels are closest to one screen pixel at the surface's nearest point.
- Baked surfaces go in 256x256 RGB565 pages, in rows of equal height. The least recently used page is emptied when space runs out, but never one used in the current or previous frame.
- Upload budget: 96 KB per frame to start. Water, sky and unlit faces use the texture alone.

**Second lighting method, for the comparison:** `HL_VERTEX_LIGHT` draws ordinary repeating textures tinted by the light at each vertex.

- [ ] **Step 1: Write the tests**
  - `test_record_bytes`: for one flat and one textured triangle, all 320 bytes equal those from the draw SDK for the same input.
  - `test_tiles`: each triangle's list holds every tile it covers, checked against `raster.c`.
  - `test_full`: triangle 2,049 returns 0 and leaves memory past the buffer untouched.
  - `test_bake`: a 16x16 white texture under four known light samples gives hand-computed corner and center colors.
  - `test_reuse`: drawing the same view twice uploads nothing the second time.
  - `test_budget`: with a budget of 0, `surf_get` returns 0 and uploads nothing.
  - `test_eviction`: a page used in the previous frame survives when the cache is full.
- [ ] **Step 2:** Run them. Expected: compile failure.
- [ ] **Step 3:** Implement `records.c`, then `surfcache.c`.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 7: The walk program

**Files:** Create `src/main.c`, `src/render/overlay.c`, `tools/tests/test_walk.py`

- **Controls:** WASD and mouse, Space jumps, Ctrl crouches, V flies through walls, L switches lighting method, F1 hides the overlay, N loads the next test map, Escape exits.
- **Overlay:** frames per second, and milliseconds for movement, visibility, baking, triangle setup and waiting for the GPU. Also triangles, triangles dropped, and KB uploaded.
- **Log:** every 5 seconds, one line with map, position and these numbers is added to `/hl/walk.txt`.
- **Loop:** prepare the next frame while the GPU draws the last one, using `NARM_GPU_PRESENT_BEGIN`.

- [ ] **Step 1: Write the tests,** under Unicorn with mocked services:
  - `test_walks`: 30 frames on the synthetic map with W held move the player forward, and the exit code is 0.
  - `test_missing_map`: a message naming the file is drawn, and Escape exits.
  - `test_focus`: after losing and regaining focus, every texture in use is uploaded again.
- [ ] **Step 2:** Run them. Expected: fail, no source.
- [ ] **Step 3:** Implement. Build `data/sd/hl/hl1.narm` and copy the three test packages beside it.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 8: Measure and decide

- [ ] **Step 1:** Capture GPU commands for 10 positions on each test map with both lighting methods, and replay them through the Nano-20K-GPU timing model. Report estimated CPU, upload and GPU time per frame.
- [ ] **Step 2:** Render the same frames to images with the GPU reference model and look at them for holes, wrong textures and seams.
- [ ] **Step 3:** Mark as `HL_HOT` the functions that cost the most, within 200 KB of SRAM, and measure again.
- [ ] **Step 4:** Give Enzo `data/sd/hl` with short instructions: copy to the SD card, run, walk for a few minutes on each map, send back `walk.txt`.
- [ ] **Step 5:** Compare the board's numbers with the estimates, choose the lighting method, and record the go or no-go decision in the design.

## Changes made while building

- **Surface memory:** a 4 MB ring with one block per surface, instead of 256x256 pages. Nothing needs packing, and the oldest surfaces go first.
- **Rows are padded to a power of two.** The GPU rejects a pitch below the declared width.
- **Waiting surfaces** show the shared texture with corner lighting until their baked version is uploaded.
- **Polygons, not triangles:** a surface's texture and depth gradients are computed once. A single triangle still matches the SDK's record byte for byte, except the last rounding of slivers.
- **Overlay:** drawn as sprites in the same pass (`rec_text`), so there is no `overlay.c`.
- **Edge-on surfaces** fall back to their average color when their texture values would leave the GPU's range, which faults it (`test_pc_grazing.py`).
- **Timing samples** of the see, wait and send columns are taken only while the overlay is shown.
- **Own double division:** the compiler library's version contains fixed addresses, which a `.narm` cannot have.

## Estimates before the first board run, 2026-12-23

`tools/bench.py`, seventh frame after arriving at each of ten places per map. The CPU time assumes 1.25 cycles per instruction and ignores PSRAM delays, so the board will probably be slower.

| Map | Baked | Corner |
|---|---|---|
| c1a0 | 14.8 fps | 15.7 fps |
| c2a5 | 17.1 fps | 17.9 fps |
| c5a1 | 15.6 fps | 17.0 fps |

- **Range:** 9.7 to 30 fps. No triangles were dropped.
- **Largest cost:** the GPU, 21 to 67 ms per frame, then uploads, 1 to 39 ms. They cannot overlap, because the GPU takes no uploads while it draws.
- **Baked lighting** was still uploading surfaces in many of these frames. Where it had finished, it matched or beat corner lighting.

## First board run, 2026-12-23

It works, at 30 fps in some areas and about 8 to 12 in others (`data/board/`).

- **Cause of the slow areas:** building the GPU records in PSRAM. The draw step took 40 to 80 ms; a random PSRAM read costs about 150 CPU cycles (10,000 in 3.9 ms).
- **Fix 1:** each frame is kept as compact polygons in on-chip memory (`HL_FAST`) and expanded while it is sent. Tile lists and most new surface texels are on-chip too. In total 302 KB of the 364 KB pool, so other programs should be closed.
- **Fix 2:** world surfaces fully behind nearer ones are skipped (`rec_visible`), tracked in 4x4-pixel cells. `test_pc_hidden.py` compares pictures with and without it.
- **Fix 3:** at most 48 KB of new surfaces per frame, down from 96 KB.

`tools/cachebench.py` models the cache at logged positions. Draw time there falls from 43 to 80 ms (modeled) to 20 to 30 ms. After this the GPU is the limit.

## Second board run, 2026-12-23

`data/board/walk2.txt`, 19 log lines, all with the records in on-chip memory and nothing dropped. The two walks took different paths, so compare ranges, not lines.

| | First run | Second run |
|---|---|---|
| Frame, mean and worst | 56 / 121 ms | 36 / 55 ms |
| Draw, mean and worst | 32 / 81 ms | 13 / 22 ms |
| Send, mean and worst | 10 / 22 ms | 10 / 19 ms |
| Most triangles logged | 1,495 | 876 |

- The CPU's draw step now ends before the GPU does (wait 6 to 26 ms), so it no longer sets the frame time.
- What is left in the slow views is the GPU pass plus sending. The GPU takes no uploads during a pass, so the two add up.
- Many lines sit at 33 to 35 ms: two screen refreshes.

## Not in this step

Doors that move, triggers, monsters, weapons, sound, flickering lights, animated water, level changes and saves.
