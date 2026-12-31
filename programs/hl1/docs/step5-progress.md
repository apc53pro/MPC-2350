# Step 5: display, weapons, menus and the campaign

State on 2026-12-23. Checked in the emulator only.

## How it works

- **Data.** Models that ten or more maps use, and all weapons in hand, are in flash. The others are in `maps/<map>.hla` and go to PSRAM with the map.
- **Travel** (`src/engine/save.c`). Leaving a map writes it to `/hl/now-<map>.sav`. Entering one restores its file, or starts it new, then brings the player and what came along from the old map, placed relative to the landmark both share.
- **Saved games.** A slot is the game's global state and all `now-` files in one. The marker that makes it valid is written last, so a save that was cut off is not used. Methods that entities call later are saved as a hash of their name, so saves survive a new build.
- **Display** (`src/engine/hud.c`). Pictures are cut from the game's sprites on the PC and go to graphics memory when first shown.
- **Weapons in hand** (`src/engine/events.c`). Sounds, movements and view kicks that the PC game keeps on the player's side.
- **Letters and pictures** (`src/render/sheet.c`, `tools/hlconv/fontconv.py`). The game's scheme names Windows fonts (Trebuchet MS, Tahoma) with their sizes; Windows draws them on the PC during the build, as it does for the game. Messages use the font in `gfx.wad`. A letter goes to graphics memory once, in white; the GPU gives it its color and strength. Only the long texts in dialogs keep letters mixed with the dialog's color, because blended text needs two records a letter.
- **Menu** (`src/menu.c`). Entries, words, dialog layouts and colors follow `GameMenu.res`, the dialogs' `.res` files, `TrackerScheme.res` and `gameui_english.txt`. The loading picture is the one in `cached.wad`. Chapters after the first ones start with all weapons, as the player would have found some.

How the menu differs from the PC game: a Chapters button in the New Game dialog (in the place of Uplink's), one Options page instead of tabs, a difficulty box that steps through its values instead of dropping down, no time stamps in the lists of saved games (the program reads no clock). The movement of the large letters behind the main menu, the glow, the entries' places and how much the paused game darkens (120 of 255) are my approximation: the PC game has them in its code, not in its files.

## Effects, light and music (2026-12-24)

- **Flickering and switched lights** (`src/render/surfcache.c`, `surf_tint`). A surface is made with the brightest level of each light. The level of the moment is a color at each corner when it is drawn, so nothing is sent again.
- **Flashlight, explosions, rockets' light** (`SurfSpot`). At most 12 lights that move. Only the rows they touch are made again, in place, within the frame's upload budget.
- **Bullet marks, blood, scorches, painted signs** (`src/render/decals.c`). They are mixed into the surface's texels, so they cost nothing to draw. At most 1,024 on a map and 24 on a face; saved with the game.
- **Explosions, flashes, glows, beams, sparks** (`src/engine/effects.c`, `src/render/sprite.c`). Blended by the GPU, see below. Near sprites are enlarged 2 or 4 times with smooth texels.
- **Music** (`src/sound/sound.c`, `tools/hlconv/musicconv.py`). The game's 27 tracks as `/hl/music/NN.adp`, 22,050 Hz stereo, 4 bits a sample. Read from the card 7 KB at a time, into a ring that lasts 1.5 seconds. The options have its volume.

Cost in the emulator (CPU only, estimated at 375 MHz): a turning flashlight adds about 5 ms a frame; a grenade at arm's length takes 31 ms in its first frame and about 20 ms while it lasts, against 10 ms without it.

Simpler than in the PC game: there are fewer particles; sparks and trails are straight lines; lights that move ignore the rotation of doors; the flash of a weapon lights models, not walls; shiny ("chrome") metal has one color instead of a moving reflection.

## Uploads while the GPU draws (2026-12-24)

GPU protocol 0.4 takes marked uploads during a pass. The program promises that the pass does not read that memory.

- **Marked:** the frame's lists and records (two copies, used in turn), new walls and sprites, new model textures.
- **Not marked, sent last:** walls changed in place (flashlight, new bullet marks), walls that overwrite one the frame before showed (`in_use_until` in `src/render/surfcache.c`), letters and pictures of the display. They wait for the GPU, and the CPU waits with them.
- **Check:** `tools/narm_emu.py` stops at a marked upload that overwrites anything the pass being drawn reads, texture rows included.

Emulator, walking and turning: waiting uploads fell from 4.6 to 0.0 ms a frame in c1a0 and from 7.0 to 0.1 ms in c2a5. With the flashlight on while turning (c1a2), 5.9 ms still wait. Estimated gain: 0 to 4 frames per second. Not timed on the board.

## Real transparency (2026-12-25)

The GPU's effects word (feature bit 0x200) replaces the dot patterns, checkerboards and hard switches. **The program needs the GPU image that has it.** Strengths and their changes over time come from Valve's `cl_dll` and from Xash3D's effects.

| What | How it mixes |
|---|---|
| Explosions, flashes, glows, beams, sparks, tracers, holograms, light-format sprites | added |
| Smoke, steam, spit, blood | by the opacity of each pixel: the scene is darkened with a picture of what the sprite leaves, then its color is added (two draws) |
| Glass, water, force fields, fading bodies and models | by one opacity, 0 to 16 sixteenths |
| Display, messages, menu pictures | added; dim numbers brighten when they change, pickups fade out, pain marks and damage icons pulse as in the PC game |
| Menu entries over the game | by the opacity of each pixel, as for smoke |
| Screen fades | black in 256 steps by darkening; other colors in 16 steps |

- **Order.** Solid things first, then see-through brushes, models and sprites from far to near (`draw_mixed` in `src/render/draw.c`), then the fade, then the display.
- **Room.** Letters now take 64 KB of graphics memory instead of 128, the display's pictures 320 KB instead of 224, lit surfaces 32 KB less than before.
- **Pictures for tests.** `tools/picture.py` draws finished frames with the GPU project's reference renderer. `test_pc_blend`, `test_pc_display`, `test_see_through` and `test_display` compare them with the original's formulas.

Different from the PC game: six flare sprites (`xflare3`) that a map asks to show solid are added instead, because they would be black boxes; holograms do not jitter; opacity has 16 steps; see-through things are sorted whole, so two that cross can mix in the wrong order.

Not timed on the board. A layer over the whole screen costs the GPU about 5 ms, so expect that during a fade and more inside a near explosion or smoke.

## Doors and lifts stopped short (2026-12-25)

Found on the board: the cart in c1a0e could not be pushed all the way. An engine must make every moving brush's box one unit larger on each side when it loads the map, and Valve's door code subtracts those two units again. `models_new_map` did not, so every door and lift whose way follows from its size went 2 units too little. The cart's lift stopped 1 unit below the floor, and the cart hit the floor's edge at x = 1377. Now it reaches x = 1651, where the map's own shape stops it, and sets off the accident. Tests: `test_cart_into_the_beam`, `test_moving_parts_are_a_unit_larger`.

Saved games keep the end position of each door and lift, so one made in a map before this fix still has the short way there.

## Hits on parts of the body (2026-12-26)

`src/engine/body.c`, after Xash3D. Shots and blows now meet the boxes around a model's bones in its pose of the moment, and tell the game which part was hit. Before, every hit counted for the whole body, which made the Nihilanth impossible to kill: he can only be hurt through his open head. Models whose file asks for it (Nihilanth, tentacles, Apache, Osprey) are also walked into and shot by those boxes instead of one large one. The player keeps the plain box. Tests: `tests/test_body.py`, with both bosses.

The boxes come from the `.hls` tables, so **every `maps/*.hla` on the card must match the program**.

## Models that fell apart (2026-12-26)

- **Too few triangles.** The converter cut every model to 360, 160 and 70 triangles whatever its shape. The loader in c0a0c kept 49% of its surface at the first level. `KEEP` in `drawmodel.py` now ends the cutting before more than 10, 22 and 40% is gone.
- **Giants without a texture.** The detail followed only the distance, as if everything were as large as a person. The Nihilanth was a gray lump of a few triangles. Now the size of the model counts (`smallest_pose` in `models.c`). Test: `test_giants.py`.
- **Dead bodies in Xen.** `monster_hevsuit_dead` wears the player's model, which was left out because nothing else shows it. It appeared as a yellow plate. Eight maps now have it in their `.hla`.

## Speed (2026-12-26)

The user's prints 18 and 19 (c1a0c) and the walk log showed 62 to 75 ms a frame. The processor set the pace, not the GPU.

| Place in c1a0c | Before | After |
|---|---:|---:|
| Print 18 | 39.8 ms | 25.0 ms |
| Print 19 | 43.3 ms | 23.1 ms |
| Room full of models and glass | 61.1 ms | 35.3 ms |
| The heaviest walls of the log | 52.1 ms | 31.7 ms |

Milliseconds of the CPU model (`cachebench.py`'s memory costs), which is about 70% of what the board needs. **Not timed on the board.**

- **The world ran twice in slow frames.** Every frame longer than 50 ms did two steps of game logic, which made it slower still. This is why it got much worse after the accident. Now it is one step for each frame of up to 100 ms; only the player moves in steps of 50 ms.
- **Hidden surfaces** (`rec_visible`): spans of a row instead of 64 cells for each tile, about a third of the time. The picture is the same (`test_pc_hidden`).
- **Kept in fast memory:** the nodes and faces used last (`world_node`, `world_kept` in `world.c`), and which nodes, leaves and faces are visible as single bits.
  Fast memory now holds 355,000 of its 372,736 bytes, code included. If another program takes the rest, the firmware puts this in slow memory without a word, so close other programs.
- **Not worked on any more:** models, sprites and beams outside the view.
- **Less repeated work:** the list of things that doors can push, entity names compared by place, settings looked up once, silence written once into the sound rings, near sprites enlarged over several frames.

The GPU needs 11 to 23 ms for the frames of a tour of c1a0c, by a replay on its own design at 67.5 MHz, so the processor is still the limit there. `bench.py`'s own GPU times are 2 to 3 times too long, see its first lines.

## All maps started (2026-12-26)

`tools/start_maps.py` starts each of the 103 maps, puts the player before two of its characters and looks for models that are missing. All of them start and run. It found the two bugs with giants and dead bodies above. This is not a play-through: scripts late in a map were not reached.

## Not done

Moving textures, things attached to characters, room echo.

## 2026-12-26: slow places in c1a2, and Valve's film

Causes found at the two places the user photographed (14 to 15 frames a second on the board):

- Lights that switch at random made ~48 KB of walls again in every frame. `light_levels` now keeps a style's brightest level for 10 s.
- Every trace looked at all ~516 entities. `link.c` now keeps bitmaps of 256-unit strips; `UTIL_EntitiesInBox`, pushers, `physics_frame` and `scene_update` skip things at rest or out of view.
- World water checks are kept by point; tree nodes for traces are kept in fast memory (`trace_kept`).
- Faces are stored smaller (`world_kept`), so a whole view fits. `rec_lists` went from 48 to 16 KB.
- Making a surface costs 49 instructions a texel instead of 69, with the same result bit for bit (16,179 surfaces of three maps).

Emulator model, not the board, for a settled view in c1a2: 45.9 -> 33.1 ms and 41.5 -> 33.3 ms a frame.

Film: `tools/hlconv/introconv.py` makes `/hl/media/valve.hlv` (Cinepak, 336x256) and `/hl/music/01.adp`; `src/intro.c` plays them before the menu. Any key ends it.

Fast memory: 371,208 of 372,736 bytes used. Going over falls to slow memory without a message.
Tests: `tests.test_busy`, `tests.test_intro`. Parts out of view are left out of the drawing list; the place of a turned part that is not solid holds it at any angle (`SV_LinkEdict`).
Results: all 108 test groups pass; 103 of 103 maps start in the emulator. Not yet run on the board.
