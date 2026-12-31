# Step 3 progress (2026-12-23)

Plan tasks 1 to 8 are written and pass their tests in the emulator. Task 9: measured (game code 2.3 to 3.1 ms per frame in `cachebench.py`, target 10), reviewed, built for the SD card. Only the board run is open.

- `tools/tests/test_game.py` runs the real program on real maps: spawning, triggers, doors, buttons, walking, a scripted scene.
- Animation tables: `python -m hlconv --valve ... --models-only` writes `data/models/*.hls`.
- Not done: sounds, sprites, real models, texture animation and switched button textures, flickering lights (their average brightness is used), level changes (an exit shows the next map's name).
- A fade switched at half strength, because the GPU could not blend. Gradual since 2026-12-25 (`step5-progress.md`).
