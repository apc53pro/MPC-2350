# Half-Life on the MPC-2350: design

Status: **approved by Enzo on 2026-12-23.** No port code exists yet.

Labels used below: **measured** (compiled or read from the source on 2026-12-23), **estimate** (not measured), **my call** (chosen by Claude, open to correction).

## Goal

Run single-player Half-Life as a NARM program on the MPC-2350, using Valve's published game code and the parts of Xash3D it depends on. The player supplies the game data from their own copy of Half-Life.

**Decided by Enzo**

- Trimmed port, not a straight Xash3D build.
- A renderer written for this game. No MPC3D code.

**Goals**

- Valve's entity, weapon, monster and scripting code runs with as few changes as possible.
- Original maps, converted on a PC, with level transitions and saves.
- One ordinary NARM program on the shared GPU image.

**Non-goals**

- Multiplayer, mods, the software and OpenGL renderers, VGUI, demos, the server browser.
- Exact visual parity.
- Bundling, recreating or redistributing Half-Life's maps, models, textures, sounds or text.

**This has failed if** it needs a special FPGA image, or only runs on hand-made test maps.

## Approaches considered

| Approach | Trade-off | Result |
|---|---|---|
| Trimmed port with a dedicated renderer | More new code, but memory and GPU traffic are designed for this machine | **Chosen** |
| Straight Xash3D port | Closest to upstream. Its loaders and renderers assume much more RAM. | Rejected |
| Trimmed port on MPC3D | Less new code, but a general-purpose object renderer does not use BSP visibility or baked light | Rejected by Enzo |

## What the hardware gives us

| Resource | Limit | Consequence |
|---|---|---|
| PSRAM for programs | 8,128 KB | Everything mutable, plus map data, must fit |
| Fast SRAM | 364 KB pool | Renderer inner loops, collision traces, small hot tables |
| Flash program store | about 11 MB, 4 MB of code per program | Code fits |
| GPU heap | 5.5 MB (`0x280000..0x7FFFFF`) | Records, tile lists and all textures |
| GPU link | 6.1 MB/s, measured earlier on the board | About 400 KB per frame at 15 FPS, minus whatever the GPU pass blocks |
| Output | 640x480, RGB565, nearest sampling | No filtering |
| GPU shading | One texture, times a color or vertex colors | **No blending**, so no lightmap pass and no real translucency. Blending came on 2026-12-24 and is used since 2026-12-25 (`step5-progress.md`) |

The GPU accepted no uploads while a pass was running, so upload time and render time added up. Since protocol 0.4 most uploads overlap drawing (`step5-progress.md`).

## Structure

```
 PC                                   MPC-2350
 Half-Life install                    /hl/*.hlp on SD
   -> hlconv ------ packages ------>    |
                                      loader + resource manager
 Valve game code (C++) <--> engine core (entities, physics, traces, saves)
                                        |                |
                                    renderer          sound
                                        |                |
                                  raw GPU commands   firmware mixer
```

### 1. Game code

- `hlsdk/dlls` and `pm_shared`, compiled with GCC as C++ without exceptions or RTTI. **Measured:** 101 of 104 files compile almost unchanged for the Cortex-M33. They hold about 626 KB of code and constants.
- Client-side code is limited to the HUD, view bobbing, weapon events and effects, rewritten small. There is no network client: the renderer reads entity state directly.
- Save files look functions up by name, so the build generates a static name table in place of DLL exports.

### 2. Engine core

- Adapted from Xash3D: entity management, physics, BSP traces, player movement glue, visibility, studio model animation and save/restore.
- Removed: networking, delta encoding, the console UI, the zlib and archive code, and runtime image and sound decoders.
- **Measured:** 49 of 62 shared and server files compile, with 285 KB of text. Their static RAM is 1.6 MB, mostly in four tables: server state 619 KB, player movement 325 KB, known models 201 KB, command buffers 66 KB. These are resized or removed.
- Entity limit: 900 to start (my call). Each entity record is 804 bytes, plus the game's private data.

### 3. Build tool

- Pac-Man already proves that GCC can produce NARM programs. Its script rejects pointers stored in initialized data, and C++ virtual tables need them.
- A new packer turns those pointers into NARM relocations and places the affected tables in PSRAM. **Measured:** about 23,000 pointers, under the loader's 65,536 limit.
- Virtual tables are 86 KB before duplicate removal.
- Large buffers are static arenas, because the loader caps a program's heap at 2 MB. No firmware change is expected for this.

### 4. Converter, `hlconv` (PC)

- Reads the user's installed game and writes one package per map, plus shared packages for models and sounds.
- **Maps:** welded vertices, small fixed-size surface records, clip hulls, visibility, entity text. The renderer-only 324 bytes per surface in Xash are dropped.
- **Textures:** 8-bit with a palette, starting at the half-size mip level. Full size is an option for each texture.
- **Models:** unused data removed, animations split so they load on demand, and a flat-shaded far version.
- **Sounds:** converted to 16-bit PCM, which the firmware mixer requires. Long speech is kept separate for streaming.
- Prints a memory report for each map and fails when a map exceeds its budget.

### 5. Renderer

It walks the BSP and writes GPU records itself, using neither MPC3D nor the general draw SDK.

**World**

1. Find the camera's leaf and mark visible surfaces. Redo this only when the leaf changes.
2. Walk the tree front to back, rejecting nodes outside the view.
3. Clip, project and triangulate each surface, then place its triangles into GPU tiles.
4. Sort by texture page where depth testing allows it, since each texture switch empties the GPU's 2 KB texture cache.

**Light: a baked surface cache**

- The GPU cannot multiply a texture by a lightmap. The CPU therefore combines them once per surface, as Quake's software renderer did, and keeps the result in VRAM.
- Baked surfaces are packed into shared pages, so neighboring surfaces share a texture.
- Each surface is baked at a detail level chosen by distance and rotated to suit the GPU cache.
- Flickering lights, muzzle flashes and switched lights rebake only the affected surfaces.
- New bakes have a byte limit per frame. A surface that misses it is drawn in its average lit color until its turn comes, so turning a corner may show brief flat patches.
- Alternative kept in reserve: ordinary repeating textures with light at the vertices. It uploads less, but loses shadow detail and needs more triangles. Milestone 2 measures both.

**Everything else**

- **Models:** textured with vertex light when near. Far away they use flat triangles of 28 bytes; a textured triangle with vertex light takes 80, and two that share an edge take 88.
- **Glass, water and glows:** checkerboard transparency through the color key. Replaced by real blending on 2026-12-25.
- **HUD, sprites, decals:** GPU sprites and small textured polygons.
- **Sky:** a low-resolution box.

### 6. Sound and files

- The firmware mixes up to 48 voices with pitch and per-side volume, which covers Half-Life's needs without a software mixer.
- Short effects stay in PSRAM. Speech streams from SD through small looping buffers.
- Every firmware file read reopens the file. Streaming therefore uses large reads. If that stutters, an open-file service would be a separate firmware proposal.

## Memory budget

Estimates until real maps are converted.

| Use | KB |
|---|---:|
| Map geometry, collision, visibility | 2,200 |
| Map textures (source for baking) | 750 |
| Lightmaps | 500 |
| Models and animation | 1,500 |
| Sounds | 900 |
| Entities and game data | 900 |
| Engine state, virtual tables, stack | 500 |
| Renderer staging | 350 |
| **Total** | **7,600** |
| Free of 8,128 | 528 |

**Measured on 2026-12-23** over the 103 campaign maps, using the planned record sizes and half-size textures:

- Geometry, textures and lightmaps together: median 1,392 KB, largest 2,368 KB (`c5a1`). The budget above allows 3,450 KB, so no map needs splitting for its map data.
- Entities placed in a map: at most 719. More are created during play.
- Triangles in the potentially visible set, before rejecting what is off screen: median 1,479 for a typical map, 5,317 at worst among the sampled positions.
- Models are large for their budget: `hgrunt` 178 KB, `scientist` 170 KB, `barney` 126 KB, plus their separate texture files (about 100 KB or more each).

**Step 1 result (2026-12-23, `data/report.md`).** All 103 maps converted, and map data fits everywhere: median 1,396 KB, largest 2,369 KB. Models and sounds do **not** fit if everything a map can use is loaded at once, as the original game does:

| KB | Smallest map | Median | Largest | Budget |
|---|---:|---:|---:|---:|
| Models | 1,975 | 3,061 | 4,282 | 1,500 with sprites |
| Sprites | 332 | 408 | 1,361 | |
| Sounds, 16-bit | 3,435 | 4,904 | 6,426 | 900 |
| Total with map data | 6,144 | 9,931 | 12,932 | |

On 91 maps the total is above all 8,128 KB of program memory, before counting entities or the engine. Sounds played by model animations are not included, about 100 KB on a typical map.

About 1,890 KB of models and 2,620 KB of sounds are the same on every map: all weapons, the player and shared effects. **Decided by Enzo on 2026-12-23:** load on demand from SD into fixed-size caches. Not tested yet.

- **Sounds:** a cache that drops the least recently used, with 22 kHz effects reduced to 11 kHz.
- **Models:** only the held weapon's view model stays loaded, and monsters load by map area with animations fetched separately.
- **Cost:** the first use of a sound or animation may be late. SD read time must be measured on the board in step 2.

Other programs must be closed while it runs. If a map does not fit, the order of cuts is: textures, sounds, animations, then splitting the map.

## Milestones

Each one ends with something to run, and a decision.

1. **Converter and map report.** Convert every map and print its real memory use. *Decision:* which maps fit, and whether any need splitting. Needs no board.
2. **Walk one map.** Renderer, collision and player movement, with no game code. Compare both lighting methods. *Decision:* continue if the board holds about 15 FPS in typical rooms. Below about 8 FPS, stop and rethink.
3. **Game code runs.** The C++ packer, doors, buttons, triggers and scripted scenes.
4. **Combat.** Weapons, monsters, models, HUD and sound.
5. **Campaign.** Level transitions, saves, streaming, then map-by-map fixes.

The 15 and 8 FPS thresholds are my call. No frame rate has been measured or modeled for this renderer.

## Testing

- Converter: each package is read back and compared with its source map.
- Engine core: also built natively for the PC, where traces and movement are compared with the original Xash3D functions on the same maps.
- NARM build: run under the existing Unicorn tools before it goes on the board.
- Frame rate, SD speed and sound: only the board can settle these, so Enzo runs those builds.

## Risks

| Risk | How we find out | Fallback |
|---|---|---|
| Large maps exceed PSRAM | Milestone 1 | Smaller textures, then split maps |
| Surface uploads cause stutter | Milestone 2 | Coarser bakes or vertex lighting |
| Game code is slow from flash and PSRAM | Milestone 3 | Move hot functions to SRAM, think less often for distant monsters |
| Several monsters on screen overload the link | Milestone 4 | Earlier switch to far models |

## Licensing

- Half-Life's data stays on the user's machine and SD card. The project contains only code and the converter.
- Valve's SDK license allows free distribution only, for modified Valve games running on the Half-Life engine. Xash3D's engine files are GPL version 3 or later. Whether a combined binary may be distributed is unresolved, so builds stay private until that is checked.

## Still needed

- Nothing for milestone 1: Half-Life is installed in this PC's Steam library. Milestone 2 needs Enzo to run builds on the board.

## Left to the builder

Package layout, exact record formats, cache page sizes, the arena allocator, file names and the order of work within a milestone.
