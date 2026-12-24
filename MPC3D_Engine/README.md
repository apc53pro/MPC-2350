# MPC3D Engine and Editor

A 3D game engine and Windows editor for the MPC-2350. One game source, two
machines, no emulation:

| | MPC-2350 | Windows (preview) |
| --- | --- | --- |
| Compiler | NARMCC `-O3` | MSVC, 32-bit x86 |
| Output | `<project>\build\<game>.narm` | `<project>\build\pc\<game>.exe` |
| Platform layer | `engine/platform_narm.tch` → Nano GPU draw SDK, `narm_*` built-ins | `host/platform_pc.c` + `host/pc_render.c` → Win32, OpenGL 3.3 |

The PC build runs the game's Tiny-C as ordinary native code and draws through
OpenGL. It never emulates the RP2350 or the FPGA GPU.

![The editor with the demo project](docs/editor.png)

## The editor

```powershell
.\build_editor.ps1                    # out\editor\mpc3d_editor.exe (Dear ImGui, MSVC x86)
.\out\editor\mpc3d_editor.exe         # opens projects\demo\demo.mpc3d by default
```

- **Scene view.** The real engine draws the scene at 640×480 through the
  same renderer as the PC player, so what you see is what the game draws.
  Right-drag looks; hold right and use WASD/QE to fly (Shift is faster);
  the wheel dollies. Left-click selects; Ctrl+click adds to or removes from
  the selection. Drag the X/Y/Z arrows to move the whole selection (hold
  Ctrl to snap to 0.25). F focuses the selection. The view also shows a
  ground grid, the player start marker, the triangle count and the device
  GPU estimate, with the scene's fog and sky gradient.
- **Scene objects.** Add (any mesh asset), Duplicate (Ctrl+D), Delete, Copy
  (Ctrl+C) and Paste (Ctrl+V): all act on the whole selection, and paste
  works across scenes. Click "Scene settings" for the sky, sky gradient,
  fog, lighting, player start, field of view, controller, move speed and
  FPS display.
- **Scenes.** A project holds up to 16 scenes (levels, menus). The selector
  above the object list and the Scene menu switch, add, rename and delete
  them. Textures, meshes, terrains and scripts are shared. A script switches
  scenes with `game_load_scene("name")`; the game starts in the first.
- **Prefabs.** Objects > Save selection as prefab writes the selected
  objects to `prefabs\<name>.prefab`; Objects > Insert prefab adds copies in
  front of the camera, in any scene.
- **Terrain.** Objects > Add terrain generates hills (size, cells, height,
  seed, texture). The terrain is split into chunk objects of 32 x 32 cells,
  so each is culled on its own, with mesh colliders and smooth shading.
  View > Sculpt terrain (T) turns the left mouse into a brush (raise, lower,
  smooth, flatten; radius and strength in the inspector). The heights are
  saved in `terrains\<name>.hmap`. Sculpting is not in the undo history.
- **Inspector.** Name, visibility, position, rotation (yaw, pitch and roll in
  degrees), scale, mesh, texture, tint, texture tiling, lighting, smooth
  shading, back-face culling, "Draw as" (mesh, or a billboard of the
  texture), "Template" (spawned by scripts), a built-in behaviour (spin,
  bob, particle emitter, camera key) or a script.
- **Assets.**
  - Textures: built-ins, or images imported through Windows Imaging
    Component (PNG, BMP, JPG, GIF, TIFF). Images are converted to RGB565,
    and pixels with alpha below 128 become transparent (color key).
  - Meshes: built-ins (cube, plane, sphere, cylinder, pyramid, and for level
    building ramp, stairs, arch) or Wavefront OBJ.
  - Imported files are copied into the project.
- **Scripts.** "New script…" creates `scripts\<name>.tc` with optional
  `<name>_start`, `<name>_update` and `<name>_draw` functions and opens it
  in VS Code (or Notepad). The editor connects whichever functions the file
  defines. Scripts are Tiny-C and can use all the platform services below.
  See `projects/demo/scripts/ball.tc` (keys, mouse, files, sound, HUD) and
  `orbit.tc`.
- **Mouse look.** A Scene settings option: the player turns with the mouse,
  and the pointer is hidden.
- **Collision.** See [Collision](#collision) below:
  - **Inspector:** each object's collider (shape, solid or trigger, fit or
    manual size, decomposition settings).
  - **Scene settings:** the player's body.
  - **Scene view:** wireframes of the selected object's collider (all of them
    via View > All colliders), and the player's capsule at its start.
- **Play (F5).** Generates `build\<game>.tc`, builds it with MSVC, copies
  the project's `data\` folder to `build\pc\data`, and runs the game on the
  PC. It then also builds it with NARMCC, so if the source won't compile
  for the device, the log says so right away. The game's saves go to the
  copy, not the project.
- **Deploy (F7).** Builds `build\<game>.narm` and packages
  `build\sd\<game>\`: the `.narm` plus the data files. Copy that folder to
  the root of the SD card.
- **Device budget tab.** Objects, textures and memory against the
  runtime's limits, plus warnings: a mesh over 2048 vertices isn't drawn,
  and tiling needs a power-of-two texture size.
- **Undo/redo (Ctrl+Z/Ctrl+Y) and save (Ctrl+S).** Closing with unsaved
  changes asks first.

Command-line options for scripts and tests:

```powershell
mpc3d_editor.exe project.mpc3d --build both        # pc | narm | both, no window
mpc3d_editor.exe --create my_game                  # projects\my_game\my_game.mpc3d
mpc3d_editor.exe --decompose-test                  # convex decomposition self-test
mpc3d_editor.exe --edit-test DIR                   # scenes, terrain sculpting, copy/paste, prefabs, save/reload
mpc3d_editor.exe project.mpc3d --camera 5,3,3,-35,22 --select arch --screenshot ui.bmp   # x,y,z,yaw,pitch
mpc3d_editor.exe project.mpc3d --screenshot ui.bmp --frames 8 --select crate --pick-test
```

### Projects

```text
projects/<name>/<name>.mpc3d   assets, then each scene's settings and objects (text, diff-friendly)
projects/<name>/prefabs/       saved object groups (<name>.prefab)
projects/<name>/terrains/      terrain heights (<name>.hmap)
projects/<name>/scripts/       Tiny-C scripts
projects/<name>/data/          files the game reads at run time (WAV sounds, levels, ...)
projects/<name>/textures/      imported images (built into the game)
projects/<name>/meshes/        imported OBJ files (built into the game)
projects/<name>/build/         generated <name>.tc and <name>.narm; pc\ (exe + data copy);
                               sd\<name>\ (the folder for the SD card)
```

## Platform services for games and scripts

Scripts call only `pf_*`, `eng_*` and `game_*` functions. Each `pf_*` call
has a device version (`platform_narm.tch`, on the firmware service) and a
native Windows version that follows the firmware's documented behaviour. A
script therefore works the same in the preview and on the MPC-2350.
`engine/platform.tch` has the exact contracts.

| Area | Calls | Notes |
| --- | --- | --- |
| Keys | `pf_key_down`, `pf_key_pressed`, `pf_key_released`, `pf_next_char` | HID key codes (`PF_KEY_*`, whole keyboard). Pressed/released are edges since the previous frame. Typed text from the firmware's key-event queue. |
| Mouse | `pf_mouse(&m)`, `pf_mouse_relative`, `pf_mouse_cursor` | Position in 640×480 screen pixels, buttons, pressed/released, dx/dy, wheel. Relative mode is for mouse look. |
| Files | `pf_file_read`, `pf_file_write`, `pf_file_size`, `pf_file_exists`, `pf_file_create`, `pf_file_delete`, `pf_dir_make` | Names are relative to the game's data folder: on the device the folder the `.narm` was launched from, on the PC `build\pc\data`. `..` and absolute names are refused. The firmware's error codes. No seeking past the end (as on SD). |
| Sound | `pf_audio_play_wav`, `pf_audio_play_pcm`, `pf_audio_stop`, `pf_audio_pause`, `pf_audio_playing`, `pf_audio_volume` | One voice, as the firmware gives each program: a new sound replaces the current one. WAV is 8/16/24/32-bit PCM. On the device, WAVs play from SD only. |
| Other | `pf_random`, `eng_random_range`, `eng_random_int`, `pf_millis`, `pf_micros` | With `--fixed-step` the PC uses a fixed random seed. |
| HUD | `pf_rect`, `pf_sprite`, `eng_draw_number` | Only in `<name>_draw`. `pf_sprite` draws image texels 1:1 (one GPU record). |

Unused services cost nothing: at `-O3` NARMCC drops them, and the `.narm`
asks the firmware only for the services the game uses.

`games/platform_test` checks the services' edge cases: bad names, missing
files, append versus a gap, no truncation, delete, subfolders, random, audio
arguments and key edges. It shows one box per check (20 boxes) and returns
the failure count:

```powershell
.\build_pc.ps1 -Game platform_test; .\build_narm.ps1 -Game platform_test
.\out\platform_test.exe --data $env:TEMP\pt --frames 20 --fixed-step --hold 05:3:5   # exit code 0 = all pass
```

On the MPC-2350, run `platform_test.narm` from an SD folder and press and
release B to run the key check.

## Texture memory (VRAM)

The Nano GPU has about 5 MB (5167 KB) for textures, from `PF_VRAM_BASE` to
`PF_VRAM_END`. `engine/texcache.tch` decides which textures are in it and
where. It is plain Tiny-C, so the PC preview makes exactly the device's
decisions.

- **Create:** `eng_texture_create(pixels, w, h)` registers a texture and
  uses no VRAM yet. Keep `pixels` alive: an evicted texture uploads again
  from them.
- **Preload:** `eng_texture_preload_all()` uploads textures in creation
  order while they fit, without evicting. Generated games call it after
  creating their textures, so frame 1 doesn't pay for the uploads.
- **Draw:** each mesh drawn with a texture makes it resident and stamps it
  with the frame and a use sequence number. If it doesn't fit, the least
  recently used texture is evicted.
  - Textures drawn in the current or previous frame are never evicted
    without a GPU wait, because frames are pipelined and the GPU may still
    read them.
  - If only such textures remain, the cache sends the frame's draws, waits
    once for the GPU (a stall), and continues.
- **Placement:** a buddy allocator over power-of-two blocks. Textures are
  padded to power-of-two sides, so a 100×100 texture takes 32 KB.
- **Failure:** a texture that can't be placed at all (only on a GPU fault)
  draws its mesh in its flat color instead of making it disappear.
- **Visibility:**
  - The game HUD shows VRAM in use (KB), and the KB uploaded in a frame in
    red.
  - The editor's scene view shows use, evictions and GPU waits.
  - The Device budget tab compares the scene's padded texture total with
    the capacity.

`games/texcache_test` checks preload, LRU eviction with the two-frame
protection, a frame that needs more than VRAM holds (exactly one wait, no
misses), and buddy merging. All 10 checks pass on the PC:

```powershell
.\build_pc.ps1 -Game texcache_test; .\out\texcache_test.exe --frames 150 --fixed-step   # exit code 0 = all pass
```

## Collision

`engine/collide.tch` holds the geometry and `engine/game.tch` the objects,
player, queries and triggers. Both are plain Tiny-C, so collision behaves
the same on the PC and the MPC-2350. The editor prepares the expensive data
on the PC (hulls, convex decomposition, mesh grids) and writes it into the
generated game.

| Collider | Use | Moves? |
| --- | --- | --- |
| Box (rotates with the object) | crates, doors, platforms | yes |
| Sphere | balls, pickups | yes |
| Capsule (along the object's y) | characters, pillars | yes |
| Convex hull (of the mesh, vertex budget) | rocks, props | yes |
| Triangle mesh (the object's mesh, or a simpler collision mesh) | level geometry: floors, ramps, stairs, rooms, terrain; any concave shape | static, or moved by its script (platforms, lifts) |
| Convex decomposition (automatic, from the mesh) | concave objects that must be convex pieces: arches, L shapes, chairs | yes |

Things to know:
- **Concave shapes:**
  - A triangle mesh is exact for any concave geometry.
  - Convex decomposition splits a concave mesh into convex pieces in the
    editor. It voxelizes the mesh (filling closed meshes), then repeatedly
    splits the piece whose hull exceeds its volume the most, until each is
    within the concavity setting or the piece budget runs out.
  - In the Collision section, Resolution, Max pieces, Max vertices / piece
    and Concavity trade accuracy against cost. It shows the piece count and
    how much of the mesh the hulls cover. Results are cached.
- **Two triangle meshes never test each other.** Moving objects use the
  convex shapes.
- **Scale:**
  - Shapes are baked with the object's editor scale.
  - At run time objects move rigidly (position and rotation).
  - Spheres and capsules take the largest scale on their axes.
- **Contacts:**
  - Sphere and capsule contacts use the exact distance between their cores
    (point or segment).
  - Flat shapes (boxes, hulls, triangles) use GJK + EPA.
  - Triangle meshes keep a uniform grid, so a query only tests nearby
    triangles.

**The player** (Scene settings > Player body) is a capsule:
- **Walk:** gravity, ground snapping, a maximum slope, step-up with step
  edges recognized as walkable, Space jumps, and the player rides moving
  objects it stands on.
- **Fly:** slides along everything.
- **"Collide with the scene" off:** a free camera.

**Scripts:**
- `game_move(self, dx, dy, dz)` moves an object with sliding and returns
  `GAME_HIT_GROUND` / `_WALL` / `_CEILING`.
- `game_raycast(...)` returns the object, point, normal and distance.
- `game_overlap(a, b)` and `game_first_overlap(self)`.
- `gamePlayer` (its feet) and `gamePlayerGrounded`.
- Trigger colliders call `<script>_touch(self, other)` and
  `<script>_untouch(self, other)`. The player is `game_find("player")`; see
  `projects/demo/scripts/pad.tc`.

**Self-tests:**
- `games/collision_test`: 20 checks on both machines. They cover contact
  depths and normals, raycasts on every shape, landing, walls at 10 units/s,
  a 30° ramp walked and a 60° ramp refused, a 0.3 step climbed and a 0.6
  step refused, the jump height, riding a moving platform, trigger enter and
  leave, the inside of a concave channel, and `game_move` into a convex
  decomposition's inner corner.
- `mpc3d_editor.exe --decompose-test`: the arch and the stairs decompose
  into convex pieces that cover the solid parts and leave the tunnel and the
  space above the steps empty.

```powershell
.\build_pc.ps1 -Game collision_test; .\out\collision_test.exe --frames 3 --fixed-step   # exit code 0 = all pass
.\out\editor\mpc3d_editor.exe --decompose-test                                         # exit code 0 = all pass
```

The demo is walkable:
- the floor is a triangle mesh;
- crates are boxes;
- the pillar is a capsule;
- the pyramid is a hull;
- the arch is a convex decomposition you can walk through;
- there are a ramp and stairs;
- a trigger pad lights up and plays a sound when you step on it.

A PC test run prints where the player ended (`MPC3D: player feet at ...`),
for scripted walks with `--hold`.

The generated `<name>.tc` includes `engine/game.tch` (objects, built-in
behaviours, collision, player controller, main loop). It defines the used
textures, meshes and collision data as constant arrays, includes the used
scripts, and defines `game_setup()`.

## Performance

The engine does this for every game; nothing in game code needs to change.

- **Hot code in on-chip SRAM.** On the MPC-2350, ordinary code runs from
  PSRAM through a 16 KB cache. The per-frame engine code and its small
  working arrays carry `ENG_HOT` (`__prefer_sram`). That covers the render
  path, the draw SDK (`GD_HOT`), the texture cache lookups, collision and the
  player, and the pf_* calls made every frame. NARMCC prints the result as
  "SRAM preference: text N, data N, bss N"; the demo uses about 90 KB of the
  256 KB pool. Large arrays stay in PSRAM. If the pool runs out, sections fall
  back to PSRAM on their own. Define `ENG_NO_SRAM` to turn it off.
- **Each vertex is transformed and projected once per draw.** Outcodes against
  the near, far and screen-edge planes are computed per vertex. Triangles
  wholly inside the view reuse the cached projections. Only triangles that
  cross a screen edge or the near plane, or whose depth range is too large
  for the GPU, go through 3D clipping and cutting. Clipping visits only the
  planes a vertex is outside of.
- **Clipping to the screen happens in the engine, in 3D**, against the exact
  screen edges, as in `demo_3d_engine9`. The draw SDK therefore never clips
  again: its clipper is compiled by NARMCC's slower emitter, because it uses
  64-bit values. A clipped polygon projects each vertex once, then fans.
- **Depth-range limit by shared depth planes.** The GPU allows a ratio of 64
  between a triangle's depths. A deeper triangle is cut at the depth planes
  `near × 16^k`, which every triangle shares, so a few pieces replace the old
  recursive subdivision. On a single-quad floor seen from 0.3 units up, that
  means 9 records instead of 42.
- **Triangles that cover no pixel center are dropped** before they reach the
  platform, with integer tests on their projected bounds.
- **Off-screen meshes are skipped whole.** Each `EngMesh` gets a bounding
  sphere on its first draw (`bound[]`). It is tested against the view (and
  the far plane) before any vertex work. After changing a mesh's positions at
  run time, set `mesh.bound[3] = -1.0f` so it is recomputed.
- **Object rotations are cached.** `game_rotation()` recomputes sin/cos
  (firmware calls) only when yaw, pitch or roll change. Drawing and collision
  share it.
- **Transposed texture copies.** The Nano GPU's texture cache is direct mapped:
  64 lines of 16 texels along a texture row, 2 KB in all. The GPU rasterizes
  along screen rows. A surface whose texture runs sideways on screen (its v
  axis follows the screen rows, as on many walls and ceilings) needs a new
  texture row at almost every pixel. Rows 16 apart share a cache line, so
  nearly every sample misses and stalls the GPU. Close to such a wall, a
  doorway's sides and ceiling made one demo view about twice as expensive for
  the GPU. For those triangles the engine samples a transposed copy of the
  texture, with u and v swapped, so the texels and the image stay the same.
  The texture cache makes the copy on first need. Its pixels live in a RAM
  pool (`ENG_TRANSPOSE_TEXELS`, default 128K texels = 256 KB; 0 turns the
  copies off), and in VRAM it is an ordinary cached texture.
  `tcStats.transposed` counts the copies. When a game changes a texture's
  pixels or size, it calls `eng_texture_update(image, pixels, w, h)`, which
  also updates the copy.
- **Draw SDK capacity as in `demo_3d_engine9`:** 800 records and 24,576 tile
  references per pass. A frame that overflows them is split into passes, and
  each extra pass stores and reloads depth for the whole screen.
- **Triangle setup without `long long` (draw SDK, 2026-11-24).** NARMCC
  compiles any function that uses `long long` with its basic emitter (no
  register allocation, no inlining). The SDK's per-triangle plane setup did,
  and it was about two thirds of a 3D frame's CPU time. It now keeps its
  64-bit plane values as pairs of 32-bit words (`gd_w_*` in
  `narm_gpu_draw.tch`). The records are bit-for-bit the same: the GPU command
  traces of the demo and the showcase are byte-identical, and 3 million random
  triangles match the old setup (`tools/device_bench/plane_setup_diff.py`).
  CPU per frame: demo 15.3 → 8.9 ms, showcase 26.3 → 14.1 ms (estimates).
- **All-white textures draw untextured.** White × a color is that color, so a
  mesh that uses an all-white texture with a tint or lighting (the editor's
  "white" texture) draws as flat or Gouraud: no texture planes, no texture
  sampling, and flat triangles take 28 bytes instead of 68.
  The pixels are the same (with fog, such meshes get the untextured per-vertex
  fog). In the demo this removed 128 textured records per frame.
- **One-color Gouraud triangles are sent flat** (draw SDK): when the three
  vertex colors give the same plane value, the record uses the flat
  (modulate) shade with the color the GPU would compute, so three color planes
  are neither set up nor sent. The GPU oracle draws the same pixels.
- **Text images.** A string drawn the same way in two consecutive frames
  becomes one sprite (see [Game features](#game-features)), so the FPS and
  profiler HUD costs a few records instead of one per glyph.

### Device frame bench (tools/device_bench)

A measuring tool for engine work, not part of the editor or the player (play
in the editor stays native). It runs a game's real `.narm` under Unicorn
with the firmware services mocked, for a fixed number of frames with scripted
keys, and replays its GPU commands through the Nano-20K-GPU clocked system
model:

```powershell
python tools\device_bench\device_bench.py projects\demo\build\demo.tc --frames 12
python tools\device_bench\device_bench.py projects\showcase\build\showcase.tc --frames 20 --skip 10 --hold 2c:2:3
```

Per frame it prints the Thumb instructions (CPU ms at 375 MHz, an estimate),
the encoded bytes sent to the GPU (ms at the 6.1 MB/s measured on the
board), the GPU clocks of the pass (ms at 58.5 MHz), the hottest functions,
and the resulting frame time at 60 Hz. The table is from the older GPU
(50.4 MHz), which took no uploads while a pass ran: a frame cost GPU + uploads,
rounded up to vertical blanks.

| Scene (estimates) | CPU ms | Upload ms | GPU ms | Frame |
| --- | ---: | ---: | ---: | ---: |
| demo, before 2026-11-24 | 15.3 | 10.8 | 26.3 | 38.7 ms (25.8 FPS) |
| demo, now | 6.4 | 7.9 | 24.8 | 33.3 ms (30 FPS) |
| showcase intro, before | 26.3 | 14.5 | 36.1 | 50.8 ms (19.7 FPS) |
| showcase intro, now | 13.5 | 13.0 | 36.6 | 50.0 ms (20 FPS) |
| showcase gameplay, before | 27.7 | 13.8 | 28.5 | 42.7 ms (23.4 FPS) |
| showcase gameplay, now | 14.9 | 12.0 | 28.0 | 41.5 ms (24.1 FPS) |

Since 2026-12-24 the draw SDK sends compact records (GPU protocol 0.4) and
uploads the next frame while a pass runs. The first frames of the same scenes,
in the simulated GPU at 58.5 MHz (nothing has run on the board yet):

| Scene | Link KB, before → now | Upload ms | GPU ms | CPU ms (estimate) |
| --- | ---: | ---: | ---: | ---: |
| demo | 47 → 27 | 6.3 → 2.3 | 15.6 → 13.2 | 6.4 → 5.5 |
| showcase | 78 → 43 | 10.3 → 3.6 | 23.0 → 21.8 | 13.6 → 8.4 |

The programs need firmware API 1.22 (GPU interface 2.0) and a GPU image with
protocol 0.4.

The CPU column assumes 1.25 clocks per instruction and no PSRAM stalls, so
the device's CPU time is likely higher; halving it matters most there.
Other tools in the folder: `trace_stats.py` (records, kinds, texture switches
per tile), `trace_experiment.py` (what-if edits of a trace, e.g. one texture
for everything or no glyph records), `compare_frames.py` (replays two traces
through the GPU oracle and compares every pixel) and `disasm.py` (one
function of a `.narm`, using the `NARMCC_MAP` file).

### Device GPU estimate (PC preview)

The PC player and the editor's scene view estimate how long the MPC-2350's GPU
would spend on the frame. The estimate is arithmetic over the Nano GPU's
documented timings (`GPU_ARCHITECTURE.md`); nothing is emulated. It covers:
- each record's fetch per tile;
- the setup of each triangle in each tile it touches;
- the samples visited in each row, with the GPU's early row exit;
- texture cache misses, replayed in the GPU's order;
- tile loads and stores;
- sprites (`pf_sprite`, text images) sampling their texture 1:1;
- the texture cache emptied when a record uses a different texture than the
  previous textured record, as the GPU does.

The editor shows it as "device GPU ~N ms" above the scene. The PC player shows
it in its window title and in `--capture` output, followed by a breakdown line.
Use it to compare views and changes; absolute times on the device differ (SDRAM
contention with the display is not modeled).

A PC test run (`MPC3D_HOST`) also prints the profiler's whole-run averages at
exit (`MPC3D: per frame (us): ...`).

### Frame profiler

With the FPS display on (`gameShowFps`), the top left shows one-second
averages in milliseconds, as labeled text. The groups are:
- green: scripts;
- orange: collision, which covers poses, the player and triggers;
- cyan: drawing (engine CPU work, the HUD and script overlays);
- red: frame end, which covers the GPU submit and the wait for the GPU.

Under those come the number of meshes drawn and the number skipped as off
screen. If frame end is the large one, the GPU is the limit (too many pixels or
triangles). Otherwise the cost is the CPU group that stands out.

## Game features

Everything here works the same on the MPC-2350 and in the PC player, and the
editor sets most of it without code. `games/feature_test` shows text,
lighting, fog, sky, billboards and particles in one scene; `games/game_test`
checks the cameras and spawning (14 checks, both machines).

- **Text.** A 5x8 font (ASCII 32-126, with descenders), from
  `tools/font5x7.txt` (packed by `tools/make_font.py` into
  `engine/font5x7.tch`). `eng_draw_text(x, y, text, scale, rgb)`,
  `eng_draw_text_shadow`, `eng_draw_text_centered`, `eng_text_width`.
  Strings without a C library: `eng_text_put`, `eng_text_int` and
  `eng_text_float` chain. A string drawn the same way (text, scale, color,
  shadow) in two consecutive frames, up to scale 3 and 95 characters, is
  rendered once into a texture and then drawn as one sprite (`pf_sprite`):
  one GPU record instead of one per glyph. `ENG_TEXT_TEXELS` (default 64K
  texels, 128 KB of RAM) holds those images; define it as 0 to turn them off.
  Text that changes every frame, and the first frame of any text, draws glyph
  by glyph: on the device each glyph is one cached GPU mask (`pf_mask`; 512
  glyph/scale/color combinations cached, emptied at a frame start when more
  than half full so a frame never evicts) up to scale 3; larger text draws as
  rectangles. The FPS display uses it.
- **Smooth lighting.** Meshes with normals (`EngMesh.normals`) are lit per
  vertex. The editor computes normals (faces within 60 degrees are averaged,
  so hard edges stay hard) and uses them for objects with Smooth shading;
  `eng_mesh_compute_normals` does it for meshes made at run time.
- **Distance fog** (`eng_set_fog(rgb, start, end)`). Untextured surfaces mix
  toward the fog color per vertex, exactly. The GPU can only multiply a
  texture by a color, so textured surfaces use fog copies of their texture
  (levels 25/50/75/100%, made by the texture cache, kept in RAM; the color
  key stays transparent), chosen per triangle: fog changes in steps between
  triangles, not across one. Past the fog end, objects and triangles are
  culled. Make the sky the fog color (the editor does).
- **Sky gradient** (`eng_set_sky(on, horizon, top)`): bands from the horizon
  color up to the top color above the horizon line, merged where the RGB565
  color repeats. It costs GPU time for every sky pixel (a plain clear costs
  none).
- **2D images, billboards, particles.** `eng_draw_image` / `_part` draw a
  texture (or part of one) scaled on screen. `eng_draw_billboard` draws a
  textured quad facing the camera (upright for trees), depth tested and
  fogged. `struct EngParticles` (up to 64 particles; gravity, drag, size and
  color over life) draws as one mesh; use a color-keyed texture for round
  shapes (there is no blending). In the editor: Draw as > Billboard, and the
  Particle emitter behaviour (rate, speed, life, gravity; up to 8 emitters
  at once).
- **Cameras.** `GAME_CONTROLLER_THIRD`: walk physics with the camera behind
  the player at `gameThirdDistance`, pulled in by a raycast when something
  is between, and an avatar object (`gamePlayerAvatar`) turned toward the
  movement. `GAME_CONTROLLER_PATH`: the camera follows camera keys on a
  Catmull-Rom curve (yaw and pitch eased), looping or handing over to
  another controller; in the editor, objects with the Camera key behaviour
  (order, seconds to the next key, "Set from scene view").
- **Spawning.** A template object (editor: Template) is never active itself;
  `game_spawn(template, x, y, z)` copies it (mesh, colliders, script,
  emitter) into a free slot and calls its start function;
  `game_destroy(object)` frees the slot at the end of the frame's update
  (triggers that had it inside get their _untouch). Scripts may spawn and
  destroy while objects update.
- **Scenes.** `game_add_scene(name, setup)` (the editor writes one setup
  function per scene) and `game_load_scene(name)`, applied between frames:
  objects, shapes, emitters and the camera path are replaced; textures stay.

## Layout

```text
engine/platform.tch       the platform interface (pf_*): the only machine-specific API
engine/platform_narm.tch  pf_* on the MPC-2350 (included only under __NARM__)
engine/engine.tch         engine core: camera, meshes, culling, clipping, projection, HUD
engine/game.tch           runtime for editor-made games: objects, colliders, player, triggers, scripts, main loop
engine/collide.tch        collision geometry: shapes, GJK/EPA, core distance, raycasts, mesh grids
host/narm_host.h          forced-include prelude for compiling Tiny-C with MSVC
engine/texcache.tch       VRAM texture cache: buddy placement, preload, LRU eviction, transposed and fog copies
engine/font5x7.tch        the text font (generated by tools/make_font.py from tools/font5x7.txt)
host/pc_render.c          pf_triangle / pf_rect / pf_image_* on OpenGL (player and editor)
host/platform_pc.c        the PC player: window, keyboard, mouse, files, time, presentation
host/pc_audio.c           pf_audio_* on WinMM (one voice, 48 kHz)
editor/                   the editor (C++, Dear ImGui from ..\vendor-libraries\imgui)
games/hello_cube/         the hand-written proof-of-concept game
games/platform_test/      self-test of the platform services (both machines)
games/texcache_test/      self-test of the VRAM texture cache (both machines)
games/collision_test/     self-test of collision, the player and triggers (both machines)
games/game_test/          self-test of the third-person camera, camera paths and spawning (both machines)
games/feature_test/       text, smooth lighting, fog, sky gradient, billboards and particles in one scene
editor/collision_build.*  convex hulls, convex decomposition, mesh grids (editor side)
projects/demo/            the editor's demo project
projects/showcase/        a two-scene showcase game (intro flythrough, third-person gem hunt);
                          source/generate.py makes its textures, meshes, heightmap and scene file
build_editor.ps1          editor -> out\editor\mpc3d_editor.exe
build_pc.ps1              game -> .exe   (-Game name, or -Source/-Output/-Include)
build_narm.ps1            game -> .narm  (-Game name)
tools/device_bench/       device frame bench and GPU trace tools (measuring only; see Performance)
```

`build_narm.ps1` and the editor use `..\Compiler_For_NARM\narmcc.exe` and
`..\MPC-2350_Firmware\sdk`, or `..\sdk` when the engine is inside the firmware
repository. The other scripts find Visual Studio's C++ tools
with `vswhere`.

### The PC player

The PC player takes options for tests and for the editor:

```powershell
.\out\hello_cube.exe --capture frame.bmp --frames 60 --fixed-step --hold 1a:0:59 --title "Hello"
demo.exe --data build\pc\data --mouse 400:300:1:15:45 --hold 2c:25:25 --capture f.bmp --frames 40 --fixed-step
```

- `--fixed-step` advances time 16 ms per frame and fixes the random seed, so
  captures are repeatable.
- `--hold KEY:FROM:TO` holds a HID key (hex) during those frames.
- `--mouse X:Y:BUTTONS:FROM:TO` puts the mouse at a screen position with
  buttons (hex `PF_MOUSE_*` bits) held.
- `--data DIR` sets the data folder.
- The capture line reports how many triangles were queued and rejected.

## Rules for game and script code

Game code calls only `eng_*`, `game_*` and `pf_*` functions, never `narm_*`
or `gpu_draw_*`. That boundary is what lets it run natively on Windows. If a
firmware service you need has no `pf_*` call yet, add one to both platform
layers rather than calling `narm_*` from a script: unguarded, a `narm_*`
call breaks the PC build, and guarded with `#ifdef __NARM__` it never runs
in the preview.

The code must be valid Tiny-C (NARMCC) and valid C (MSVC):

- suffix float literals with `f` (double is a slow software service on the RP2350);
- no struct assignment and no structs passed or returned by value;
- no C library, `va_list` or nested aggregate initializers;
- set pointer fields at run time, not in static initializers;
- function-pointer struct fields need a `typedef` (NARMCC rejects the inline form);
- don't rely on division by zero (ARM returns 0, x86 crashes).

Play builds with both compilers, so NARMCC's restrictions show up while
you're still playtesting.

## How faithful is the preview

The PC platform matches the device where it matters for game logic and the
look of a scene:

- 640×480, positions snapped to Q4 subpixels, D24 depth that is linear in
  screen space, `LESS` test.
- `pf_triangle` applies the draw SDK's own acceptance rules and screen
  clipping (`gpu_draw_triangle_ex`, `gd_tri_clip`, `gd_tri_emit`). It
  returns 0 exactly where the device would drop a triangle, so the
  triangle counter matches.
- RGB565 textures sampled at the nearest texel with clamp/repeat and color
  key; modulate rounds `(t·c+127)/255` and RGB565 expands by bit replication,
  as in the Nano GPU reference; the framebuffer is RGB565.
- Game code compiles for 32-bit x86 with unsigned `char` and IEEE
  float/double without fused multiply-add, so struct layouts and integer
  behavior match NARMCC's.

Not matched: edge pixels and plane rounding (GPU fill rules), and
performance. The PC is much faster. The device GPU estimate (see
Performance) compares views and changes, but only the device shows real frame
times.

The engine core keeps every triangle within the GPU's limits before it
reaches the platform. It clips to the near plane and the screen edges in 3D,
culls against the view frustum, and cuts triangles whose depth ratio exceeds
32 (the GPU accepts up to 64) at shared depth planes.

## Status

- Editor:
  - Builds without warnings.
  - `--edit-test` passes its 24 checks: scenes, terrain creation and
    sculpting (raise, lower, smooth, flatten), group copy/paste, duplicate
    and delete, prefabs, saving and reloading, code generation.
  - Verified headlessly:
    - Generating and building the demo for both targets takes about 5 s.
    - Creating a new project and building it works.
    - PNG (with transparency) and OBJ import work.
    - Picking selects the right object for every object in the demo.
  - Mouse dragging, the gizmo, undo/redo and the Play launch have been built
    but not yet tried interactively.
- PC player: verified by captures (0 rejected triangles in every test view).
  The generated demo's frame matches the editor's view.
- Platform services (PC):
  - `platform_test` passes all 20 checks.
  - The demo's `ball.tc` was checked with injected input: the B count is
    saved and read back on the next run, the click recolors the ball, the
    HUD shows the mouse position, and Space plays `boing.wav`.
  - Not exercised: typed characters (`pf_next_char`) and relative mouse mode
    with a real mouse.
- Platform services (MPC-2350): compile only. Run `platform_test.narm` and
  the demo on the device.
- NARM builds: `hello_cube.narm` (~41 KB) and `demo.narm` (~74 KB) compile.
  **Neither has been run on the MPC-2350 yet.**
