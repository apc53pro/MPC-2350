# Step 5: display, weapons, menus and the campaign

State on 2026-12-23. Checked in the emulator only.

## How it works

- **Data.** Models that ten or more maps use, and all weapons in hand, are in flash. The others are in `maps/<map>.hla` and go to PSRAM with the map.
- **Travel** (`src/engine/save.c`). Leaving a map writes it to `/hl/now-<map>.sav`. Entering one restores its file, or starts it new, then brings the player and what came along from the old map, placed relative to the landmark both share.
- **Saved games.** A slot is the game's global state and all `now-` files in one. The marker that makes it valid is written last, so a save that was cut off is not used. Methods that entities call later are saved as a hash of their name, so saves survive a new build.
- **Display** (`src/engine/hud.c`). Pictures are cut from the game's sprites on the PC and go to graphics memory when first shown.
- **Weapons in hand** (`src/engine/events.c`). Sounds, movements and view kicks that the PC game keeps on the player's side.
- **Letters and pictures** (`src/render/sheet.c`, `tools/hlconv/fontconv.py`). The game's scheme names Windows fonts (Trebuchet MS, Tahoma) with their sizes; Windows draws them on the PC during the build, as it does for the game. Messages use the font in `gfx.wad`. The GPU cannot tint or blend, so each letter goes to graphics memory once per color, and fades go in eight steps.
- **Menu** (`src/menu.c`). Entries, words, dialog layouts and colors follow `GameMenu.res`, the dialogs' `.res` files, `TrackerScheme.res` and `gameui_english.txt`. The loading picture is the one in `cached.wad`. Chapters after the first ones start with all weapons, as the player would have found some.

How the menu differs from the PC game: a Chapters button in the New Game dialog (in the place of Uplink's), one Options page instead of tabs, a difficulty box that steps through its values instead of dropping down, no time stamps in the lists of saved games (the program reads no clock). The movement of the large letters behind the main menu, the glow and the entries' places are my approximation: the PC game has them in its code, not in its files.

## Effects, light and music (2026-12-24)

- **Flickering and switched lights** (`src/render/surfcache.c`, `surf_tint`). A surface is made with the brightest level of each light. The level of the moment is a color at each corner when it is drawn, so nothing is sent again.
- **Flashlight, explosions, rockets' light** (`SurfSpot`). At most 12 lights that move. Only the rows they touch are made again, in place, within the frame's upload budget.
- **Bullet marks, blood, scorches, painted signs** (`src/render/decals.c`). They are mixed into the surface's texels, so they cost nothing to draw. At most 1,024 on a map and 24 on a face; saved with the game.
- **Explosions, flashes, glows, beams, sparks** (`src/engine/effects.c`, `src/render/sprite.c`). The GPU cannot blend. Each sprite has 16 colors with a cover; pixels are left out in a 4 x 4 pattern. Near sprites are enlarged 2 or 4 times with smooth texels, which makes that pattern finer.
- **Music** (`src/sound/sound.c`, `tools/hlconv/musicconv.py`). The game's 27 tracks as `/hl/music/NN.adp`, 22,050 Hz stereo, 4 bits a sample. Read from the card 7 KB at a time, into a ring that lasts 1.5 seconds. The options have its volume.

Cost in the emulator (CPU only, estimated at 375 MHz): a turning flashlight adds about 5 ms a frame; a grenade at arm's length takes 31 ms in its first frame and about 20 ms while it lasts, against 10 ms without it.

Simpler than in the PC game: see-through things are patterns of dots; there are fewer particles; sparks and trails are straight lines; lights that move ignore the rotation of doors; the flash of a weapon lights models, not walls; shiny ("chrome") metal has one color instead of a moving reflection.

## Uploads while the GPU draws (2026-12-24)

GPU protocol 0.4 takes marked uploads during a pass. The program promises that the pass does not read that memory.

- **Marked:** the frame's lists and records (two copies, used in turn), new walls and sprites, new model textures.
- **Not marked, sent last:** walls changed in place (flashlight, new bullet marks), walls that overwrite one the frame before showed (`in_use_until` in `src/render/surfcache.c`), letters and pictures of the display. They wait for the GPU, and the CPU waits with them.
- **Check:** `tools/narm_emu.py` stops at a marked upload that overwrites anything the pass being drawn reads, texture rows included.

Emulator, walking and turning: waiting uploads fell from 4.6 to 0.0 ms a frame in c1a0 and from 7.0 to 0.1 ms in c2a5. With the flashlight on while turning (c1a2), 5.9 ms still wait. Estimated gain: 0 to 4 frames per second. Not timed on the board.

## Not done

Moving textures, damage by body part, things attached to characters, room echo.
