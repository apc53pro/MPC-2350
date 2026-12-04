# Super Mario Bros. (1985) for NARM, revision 2

Copy `SuperMarioBros-v2.narm` to the MPC‑2350’s SD card or internal storage and launch it as a foreground NARM application. The build targets the RP2350 Cortex‑M33 and requires NARM API 1.20 (audio interface 2.0) with the Tang Nano 20K GPU interface, depth discard, and asynchronous present support. The executable includes the game data from the supplied World ROM and starts directly.

## Controls

| NES control | Player 1 | Player 2 |
| --- | --- | --- |
| Directions | Arrow keys | I, J, K, L |
| A / Jump | Z or Space | S |
| B / Run and fire | X | A |
| Select | Tab | E |
| Start | Enter | R |

Press **Tab** at the title screen to choose one or two players. Press **Enter** to start or pause. Press **Esc** to return to the launcher.

## Rebuild

You need Python 3.9 or later, Arm GNU Toolchain (built with GCC 13.3), and `Compiler_For_NARM/tools/narm_image.py` from the MPC‑2350 firmware project. Run this from the extracted source directory. Both inputs can be ZIP archives or the corresponding extracted files.

```powershell
python -B build.py --rom 'Super Mario Bros. (World).zip' --asm '4048722-59e88c0028a58c6d7b9156749230ccac647bc7d4.zip' --toolchain 'PATH_TO_ARM_GNU_BIN' --image-tool 'PATH_TO_NARM_IMAGE_PY' --output SuperMarioBros-v2.narm
```

`translate.py` checks the assembly listing against the 32 KiB cartridge program, discovers branches, calls and inline jump tables, and generates C control flow at build time. GCC turns the result into position-independent Thumb‑2 code. The program uses the supplied cartridge graphics, level data, and sound tables. The 6502 instructions are translated ahead of time.

The Nano GPU composites the sprites, scrolling playfield, and fixed HUD at 2× in a 640 × 480 output. Textures stay resident in VRAM. The game omits transparent background runs, sends only changed draw data, and leaves the current frame on screen when the scene is unchanged. Uploads are sliced so they yield time to the game and audio producer.

The audio adapter synthesizes the two pulse channels, triangle, and noise into 48 kHz mono PCM. It writes them into a 16 KiB ring that one looping voice of the program's own voice table plays in place (audio interface 2.0), and nudges the game's frame period to keep 40–95 ms of samples ahead of the mixer. The port models SMB’s video and sound at the game-frame level, so raster and audio timing can differ from an NES. [NESdev APU reference](https://www.nesdev.org/wiki/APU_registers)

The image passed the firmware image tool’s CRC check. A Cortex‑M33 harness with modeled NARM and GPU services tested two-player turn switching, pause and resume, and entry into all 32 levels. Six sampled title and gameplay frames matched the first build pixel for pixel. In the same 650-tick script, the revised build sent about 80% fewer upload bytes. Physical hardware timing and complete level playthroughs remain unverified.

Original game by Nintendo. The supplied `SMBDIS.ASM` disassembly is by doppelganger.
