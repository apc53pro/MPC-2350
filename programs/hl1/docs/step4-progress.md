# Step 4 progress (2026-12-23)

Part 1, characters and items as animated models, is written and tested in the emulator. No board run yet.

- `src/render/figure.c` poses and draws them; `src/engine/scene.c` moves them smoothly between the game's ten steps a second and lights them from the floor below.
- The plan put models in a PSRAM cache, loaded from SD. The user asked for flash instead: `tools/hlconv/pack.py` builds the pack, `src/core/assets.c` finds files in it. Only textures come from the card, one per frame, into 1 MB of graphics memory.
- The dam crash (c2a5): `char` is unsigned on ARM, so Valve's packed route tables were misread, and the CRC functions the tables rely on were empty. Fixed; `RouteTest` covers it.
- `python bench.py --one c1a0:people` draws pictures in front of characters.

## Part 2: sound

Written and tested in the emulator. No board run yet.

- `tools/hlconv/soundscan.py` picks the sounds the maps can reach: named by the game code, the maps, the models' animations, and the words of sentences. `soundconv.py` packs them to 4 bits a sample, at most 11 kHz.
- `src/sound/sound.c` unpacks them into a ring of 4,096 samples for each of 24 voices. The firmware mixes on core 1; core 0 only unpacks, 3,500 to 99,000 instructions a frame in the emulator.
- Words of a sentence can have their own pitch, length and loudness, which is applied while unpacking.
- Mouths move with speech. Steps follow the floor's material. Explosions and ricochets have their sounds.
- `tools/tests/test_sound.py` runs the ARM build against a copy of the firmware's mixer and compares what is heard with the packed files.

Flash: 4.3 MB of models and text, 2.3 MB of sounds (`FLASH_SOUNDS` in `build_hl1.py`), 0.7 MB of code. The first sound build had 4.2 MB of sounds and did not start on the board (error -17): the firmware builds the whole flash block in its 8.3 MB PSRAM arena before installing it. `check_room` in `build_narm.py` now refuses such a build. Loops come first, then effects, then short words; 7.2 MB of longer speech and 32 long effects is in `speech.bin` on the card, read 8 KB at a time, at most once a frame. The first read of a line costs that frame about 15 ms, going by the card speeds in `probe.txt`.

Not done: room echo, music, weapon sounds of the player (they come with the weapons).

## Still open in step 4

Weapons in hand and shooting effects, health display, sprites, texture animation and switched button textures, flickering lights, level changes.
