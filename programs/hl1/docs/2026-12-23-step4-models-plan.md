# Step 4, part 1: character and item models

**Goal:** people, monsters and items are drawn as animated models in place of colored boxes. Weapons in the hand, the HUD and sound are the next parts of step 4.

**Measured first:** `scientist` 740 triangles, 22 bones, 128 sequences of at most 5 KB. A textured triangle is 320 bytes on the link, a flat one that the GPU sets up itself is 64. The board uploads 64 KB in 5.2 ms and needs 12 ms for any small read from the card.

**Files:** `/hl/models/<name>.hlm`, written by `python -m hlconv --models-only` from the user's own copy, next to the `.hls` tables the game code reads.

1. Head, loaded once: bones, controllers, sequence list, body parts, and three detail levels (at most 360, 160 and 70 triangles for a whole character). A vertex keeps its one bone, so simplifying only merges corners into existing ones.
2. Animations in Valve's packed form, one block per sequence, read when a sequence starts.
3. One combined texture, 16-bit, at most 256x128, and a half-size copy.

**On the board:** `render/studio.c` (files, cache, pose) and `render/draw.c`.

- Memory: a 640 KB cache that drops what was used longest ago, and 1 MB of graphics memory taken from the surface cache (4 MB to 3 MB).
- Detail follows the height on screen. The farthest level is flat-colored.
- Position and animation move smoothly between the game's steps of 0.1 s.
- Light: the lightmap of the floor below, plus shading by the direction of each corner.
- A model that is not on the card, or not loaded yet, is still drawn as a box.

**Tests:** converter output on made-up and real models; pose compared with Valve's formulas; emulator run on real maps; pictures from the GPU model; frame cost.

**Changed while building:** models and animations are read from flash, not from a PSRAM cache, and the files are `render/figure.c/.h`. See `step4-progress.md`.
