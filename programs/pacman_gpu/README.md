# PACMAN GPU

Launch `PACMAN-GPU.narm` as a foreground program on MPC-2350 firmware with NARM API 1.19 and the Tang Nano 20K GPU image that supports depth discard. Press **T** for autopilot, **Space** to start manually, and the arrow keys or **WASD** to steer.

The GPU draws the original 2× arcade art in the scrolling viewport and HUD. It keeps the maze, sprite variants, text strips, digit atlas, and pellet records resident in VRAM. The program uploads those assets at startup and reloads them when it regains ownership of the shared GPU heap. Steady-state frames restore dirty regions from the resident maze and send draw records and tile lists. The RP2350 runs the game, autopilot, and audio.

To rebuild with Arm GNU Toolchain 13.3 and the firmware project's image packer, run this from the extracted source directory.

```text
python build_gcc.py --gpu --toolchain PATH_TO_ARM_GNU_BIN --image-tool PATH_TO_NARM_IMAGE_PY
```

`PATH_TO_NARM_IMAGE_PY` is `Compiler_For_NARM/tools/narm_image.py` in the firmware project.
