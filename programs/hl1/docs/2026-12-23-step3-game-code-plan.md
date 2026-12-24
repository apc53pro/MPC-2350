# Step 3: Game Code Runs, Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Valve's own game code runs every entity in the map on the MPC-2350: doors, buttons, lifts, trains, triggers, breakables, chargers and scripted scenes.

**Architecture:** All of Valve's `dlls/` folder is linked into `hl1.narm`. A small engine layer in `src/engine/` gives it entities, collision, physics and time. Physics and monster stepping are adapted from Xash3D; the rest is written for this program. The renderer draws brushes from live entities instead of the map's text.

**Tech Stack:** As in step 2, plus C++ (no exceptions, no RTTI).

**Spec:** `docs/2026-12-23-hl1-port-design.md`, milestone 3

## What was measured first (2026-12-23)

A trial build with this project's compiler flags, not kept:

| | |
|---|---|
| Valve source files that compile unmodified, and link | 103 of 103 used |
| Code and constants | 601 KB in flash (limit 4 MB) |
| Initialized data, including 263 virtual tables | 140 KB |
| Variables | 75 KB |
| Pointers the loader must adjust | about 23,400 (limit 65,536) |
| One entity record, plus the game's data for it | 804 bytes, plus 100 to 1,900 |
| Monster sequence data without meshes or animation | 33 KB for the largest, `scientist` |

Entities for the fullest map (719 placed) should need about 1 MB. With the largest map (2,369 KB) that fits the present 5 MB arena. CPU time is **not** known: game code reads entity data in PSRAM, where a random read costs about 150 cycles. Measuring it is the point of this step.

## In this step

- Everything in the goal, for the player on foot, with **E** as the use key.
- Scripted scenes run with their real timing. **Monsters appear as plain colored boxes** with the right size, position and direction.
- On-screen messages as text. Screen fades as a color.

## Not in this step

- Monster models, weapons, HUD and sound (step 4). Sound calls are accepted and ignored.
- Level changes and saves (step 5). At a level exit the program names the next map. **N** still switches maps.

## Global Constraints

- Everything in `docs/2026-12-23-step2-walk-plan.md`, "Global Constraints", still holds.
- `vendor/` stays unmodified. Differences are handled with compiler flags or files in `src/`.
- Adapted Xash3D files keep their GPL header and say what changed.
- Game tests run the real ARM build in the emulator. Valve's code stores pointers in 32-bit integers, so a 64-bit PC build would not be valid.
- Target: game code takes at most 10 ms per frame on average on `c1a0`. Above 25 ms, stop and rethink.

## Test maps

`c1a0` (47 scripted sequences, doors, buttons, a charger), `c2a5` (breakables, water, pushables), `c5a1` (597 entities, 50 trains), and new: `c0a0` (the tram ride) and `c1a0d` (19 buttons, 13 doors).

## Review Focus

1. **An entity class or model is missing:** skip that entity, count it, keep loading. (Task 3)
2. **Entities or memory run out during play:** creation fails cleanly as Valve's code expects; no overrun. (Task 3)
3. **An entity is removed while others touch, think or stand on it:** no use of freed records. (Tasks 4 and 5)
4. **A door closes on the player, or a lift carries them:** blocked or carried, never stuck or dropped through. (Task 5)
5. **A long frame, such as an SD read:** game time advances in steps of at most 50 ms. (Task 6)

## File Structure

| Path | Responsibility |
|---|---|
| `tools/build_narm.py` | Constructors, entity name table, game library build with cached objects |
| `src/platform/runtime.c`, `format.c` | C library functions the game uses |
| `src/engine/server.h` | Shared engine state and the names Xash3D code expects |
| `src/engine/edict.c` | Entity records, strings, key values, spawning |
| `src/engine/callbacks.c` | The function table Valve's code calls |
| `src/engine/link.c` | Which entities are where; moves and point tests against them |
| `src/engine/physics.c`, `monster_move.c` | From Xash3D `sv_phys.c` and `sv_move.c` |
| `src/engine/client.c` | The player: input, `PM_Move`, touch, use |
| `src/engine/models.c` | Brush models and monster sequence data |
| `src/render/world.c`, `draw.c` | Moving and turning brushes, light styles, boxes |
| `tools/hlconv/modelinfo.py` | Monster sequence data and node graphs, as `.hls` packages |

---

### Task 1: Link the game

**Interfaces:** Produces `build(..., library=...)`, the generated table `game_classes[] = {name, function}`, and `run_constructors(void)`.

- [ ] Test `test_build_narm.py`: a C++ program with a global constructor, a virtual call and a table of function pointers prints the right values in the emulator.
- [ ] Test: the full game links, `game_classes` has one entry for every `LINK_ENTITY_TO_CLASS`, and no fixed address remains in code.
- [ ] Extend the packer. Cache compiled objects by content, so a rebuild takes seconds.

### Task 2: C library functions

**Interfaces:** Produces the functions the trial link listed as missing, including `vsnprintf`, `sscanf`, `strtok`, `strstr`, `atof`, `pow`, `fmod`. File functions fail as "not found".

- [ ] Test `test_runtime.c`: results equal the PC's C library for the formats that occur in `dlls/`.
- [ ] Implement.

### Task 3: Entities and spawning

**Interfaces:** Produces `game_load(const HlMap *)`, `edict_alloc`, `edict_free`, `edict_num(i)`, `edict_count`, and `game_stats{entities, skipped, private_bytes}`.

- [ ] Test `test_game.py`: every converted map spawns without a fault; entities skipped are listed by class and explained.
- [ ] Test: allocation beyond the limit returns NULL, and a freed record is not reused for 0.5 seconds.
- [ ] Implement. Game data comes from a pool above the map in the arena.

### Task 4: Collision with entities

**Interfaces:** Produces `SV_LinkEdict`, `SV_UnlinkEdict`, `SV_Move`, `SV_MoveNoEnts`, `SV_PointContents`, with the Xash3D signatures.

- [ ] Test: with every entity in its starting place, results equal step 2's `trace_move` for 10,000 random moves on each map.
- [ ] Test: moves against a door turned by 45 degrees equal moves against the same door rotated by hand.
- [ ] Implement, with the entity bounds used for rejection kept in fast memory.

### Task 5: Physics

**Interfaces:** Produces `physics_frame(float seconds)`.

- [ ] Test on `c1a0`: a door's `Use` moves it to its open position and back within Valve's stated times.
- [ ] Test on `c0a0`: the tram follows its track for 60 seconds and carries the player.
- [ ] Test: a door closing on the player reverses or stops, and the player is not inside a solid.
- [ ] Adapt `sv_phys.c` and `sv_move.c`.

### Task 6: The player

**Interfaces:** Consumes `PM_Move` through `move.c`. Produces `client_spawn(void)`, `client_frame(const MoveInput *, float seconds)`.

- [ ] Test on `c1a0d`: walk to a button, press E, and its target door opens.
- [ ] Test: walking into a `trigger_once` fires it exactly once.
- [ ] Test: step 2's walking path on each map ends in the same place.
- [ ] Implement. The player's list of solid objects now comes from live entities.

### Task 7: Drawing live entities

**Interfaces:** `brushes[]` is filled each frame from entities and gains `angles`, `render_mode`, `render_amount`, `frame`. Produces `draw_box(origin, mins, maxs, yaw, color)`.

- [ ] Test `test_world.c`: a turned brush projects to the same points as its corners rotated by hand.
- [ ] Test: a light switched by a button rebakes only the surfaces that use its style.
- [ ] Test: the hidden-surface test still finds no differences with brushes moved.
- [ ] Implement. Look at benchmark pictures of an open door, the tram and a scientist box.

### Task 8: Scripted scenes

**Interfaces:** Produces `/hl/models/<name>.hls` (sequences, events, sizes, bones, attachments) and `/hl/graphs/<map>.nod`, both made from the user's own install.

- [ ] Test `test_modelinfo.py`: each package read back equals the source model's tables.
- [ ] Test on `c1a0`: a triggered `scripted_sequence` moves its scientist to the mark, plays the named sequence for its real length and fires its target.
- [ ] Implement.

### Task 9: Measure and hand over

- [ ] Extend the overlay and log with `game` ms, `trace` ms, entities and thinks per frame.
- [ ] Model PSRAM stalls of the game code with `cachebench.py`. Move the hottest functions and data to SRAM.
- [ ] Run the full test suite in parallel groups and an independent review. Fix what it finds.
- [ ] Build for the SD card. Enzo runs it on the board, and the result decides step 4.

## Risks

| Risk | Sign | Fallback |
|---|---|---|
| Entity data in PSRAM makes game code slow | Over 25 ms per frame | Keep the most-used fields in SRAM; think less often far from the player |
| Fast memory is short: 302 of 364 KB used now | Build does not fit | Shrink the polygon pool or the bake buffer |
| Loading spawns hundreds of entities from flash code | Load takes over 10 s | Cache class lookups |
