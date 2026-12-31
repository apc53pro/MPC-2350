# Milestone 7: a playable world

2026-12-28. Checked on the PC and in the board emulator. **Nothing of it has run on the real board**, and neither has anything of milestones 3 to 6.

## Result

The unchanged Minecraft 1.0 loads a world, with its light and fog. The player walks, digs a hole, saves, and goes back to the title. A new start of the VM loads the world with the hole in it.

The program for the board does the same in the emulator, which runs its machine code: load the world, walk with Scroll Lock, dig, save, "Quit Game". The PC build then finds the hole in the world from the emulated card (`game.save`). When no room is left on the card, the log says so, the title comes back, and the world can still be loaded (`game.full`).

## What was built

- **Light:** the game's second texture (`GL_ARB_multitexture`). The CPU looks the light up at each corner and passes it as the corner's color.
- **Fog, lamps and normals**, computed per corner. Fog uses the GPU's added color. Also polygon offset and the dark frame around the picture (vignette).
- **Three settings**, for any program:
  - `-Xclock=1000`: while the program computes, its clock hardly moves. Sleeping still takes as long as asked.
  - `-Xpicture=50`: each finished picture is one twentieth of a second for the program, which is one tick of the game.
  - `-Xlatch`: with Scroll Lock on, a key or mouse button stays down until it is pressed again.
- **`tools/make_world.py`**: the game itself makes a world on the PC and plays it until it has settled. It takes about four minutes.
- **The card folder** has the game's plainest settings (`.minecraft/options.txt`) and a new `minecraft.txt`.
- **`-Xstats`** also says how long squeezing and unpacking pages took, and how many pages each picture read and unpacked.

## What it costs

Counted on the PC with the board's memory. "Loading" does not include the way to the title.

| | Bytecodes | Page reads | Write calls | Pages unpacked |
|---|---:|---:|---:|---:|
| To the title | 703 M | 3,200 | 760 | 288,000 |
| Loading the world | 514 M | 14,000 | 1,860 | 220,000 |
| A picture, first 45 | 32 M | 780 | 40 | 8,900 |
| A picture, next 45 | 16 M | 630 | 28 | 7,800 |

The first pictures cost more because the game is still building the landscape. The plan's table said 19 M bytecodes and 730 page reads a picture, so its estimate holds: **15 to 30 seconds a picture on the board, about 9 to 15 minutes to load, 3 to 4 minutes to save.** These are estimates from milestone 2's measurements. What unpacking a page costs on the board has never been measured.

## A fault that only the board's program had

With `-Xlatch`, the VM would have frozen on the board as soon as a finger left a held key. The board's keyboard code makes up a release for a key that nobody presses, because the firmware can lose releases, and a held key looks just like that. The PC build has no such code. `gl.latch` in the board emulator found it before any board did.

## Enzo's board run

Steps 1 and 2 are still open from milestones 3 to 6. They come first, because they rule out causes for the rest.

1. Copy `build/board/card/java` to the root of the SD card. Delete an old `/java` first, but keep your own files from it, such as `mc.jar`. Start `/java/java.narm`; type `@real`, and in a second run `@screen`, about a minute each.
2. Put your `1.0.jar` at `/java/mc.jar`. Type `@minecraft` and wait until the title appears. That may take many minutes.
3. The world is already made, in `build/world/New World`. (`python tools/make_world.py` makes it if it is missing.) Copy that folder to `/java/.minecraft/saves/` on the card.
4. `@minecraft`, "Singleplayer", click the world, "Play Selected World". Wait 9 to 15 minutes.
5. Move the mouse a little and wait for the next picture. Scroll Lock on, press W once; after some pictures press it again. Look at the ground, press the left button once, and again when the block is gone.
6. Scroll Lock off, Escape, "Save and quit to title", "Quit Game". Start again and load the world.
7. Keep `/java/out.txt` after each run (the next start writes a new one), and note what you saw. Steps 4 to 6 take about an hour or more.

Switch the computer off only after "Quit Game".

`python tools/board_report.py out.txt` sums up a log.

## Only the board can show

- Every time in this document, above all what unpacking a page costs.
- Whether fog and light have the right colors on the real GPU. The emulator uses the GPU project's reference renderer.
- Whether playing at 15 to 30 seconds a picture is bearable. `-Xpicture=100` in `minecraft.txt` gives two ticks a picture.

## Different from a PC

- Light, fog and lamps are computed at corners, so they are not exact inside a large polygon.
- The crosshair stays white instead of inverting what is under it. The glint on enchanted items and the End portal's surface are not right.
- The game's clock falls behind the real one, so the dates of saved worlds are early.
- No sound.
- Making a new world on the board works in principle, but saving it would take hours.

## Tests

| Run | Passed | Failed |
|---|---:|---:|
| Normal | 244 | 0 |
| 24 pages, 2 for new objects, 128 KB store | 236 | 0 |
| 100 pages, 1 MB store | 236 | 0 |
| 64 pages, 256 KB store, pages moved all the time | 236 | 0 |
| The same, and a collection at every step | 235 | 0 |
| Stops at misaligned accesses | 243 | 0 |
| Compiler tests (`javac_tests.py`) | 36 | 0 |
| Board emulator | 172 | 0 |

They are on the final code. In the board's full run 6 of the 172 tests failed because the emulator itself crashed; after its repair these six were run again and pass. The emulator library (Unicorn 2.1.4 on Windows) dies when its cache for translated code fills up; `tools/board_emu.py` now works around that. `game.save` takes 49 minutes on the PC and `game.full` 36.

A save writes the changed chunks over the old ones, so a card with little room is no danger to the world. `game.full` therefore leaves only 200 bytes.
 The settled world and the pictures of the game stay in `build/`.

## The review

One fresh reviewer checked everything against the plan. They found no crash and no endless loop. Four findings are fixed; the first three have tests that failed on the old code:

| Defect | Test |
|---|---|
| Fog was wrong on polygons that are large compared with the fog's range, worst when they pass under the viewer | `gl.Fog` |
| Normals given as shorts or ints were far too bright when drawn from a display list | `gl.Normals` |
| The first `[frames]` line counted everything read since the start | `gl.frames` |
| A broken-off `make_world.py` could leave half a world that counted as finished | none |

One finding stands as it is: if the card is so full that the **swap file** cannot grow, the VM ends, and the save with it. That is the design's rule. The README now says to keep 200 MB free. If only the game's own files cannot be written, the log says so and the VM goes on.

Still open, all small:

- With flat shading, the second texture's light is flat too.
- If all file handles or decompressors are in use while another thread computes, a wait of 20 ms before the next try takes 20 s with `-Xclock=1000`.
- After another program had the screen, held keys are let go at the next picture, not at once.
- `make_world.py` needs the jar on the same drive as the project.

## Memory

PSRAM with the C stack: 6,998 KB of 7,000. Flash: 6.0 MB of 7.4, of it 340 KB of code. On-chip: 236 KB of 256. Playing uses 7.5 KB of the 24 KB C stack.
