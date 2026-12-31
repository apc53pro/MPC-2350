# Half-Life for the MPC-2350

A single-player port built from Valve's published game code and parts of Xash3D. It needs your own copy of Half-Life.

**Status:** the maps, Valve's game code, characters, sound, display, weapons, menus, saved games and travel through the campaign. Maps, characters and sound ran on the board; [the rest](docs/step5-progress.md) works in the emulator and waits for a board run.

| Folder | Contents |
|---|---|
| `docs/` | [Design](docs/2026-12-23-hl1-port-design.md) and [step 1 plan](docs/2026-12-23-step1-converter-plan.md) |
| `src/` | The program: `core/` map, collision and movement; `engine/` the engine side of Valve's game code; `render/` drawing; `sound/` sounds and speech; `platform/` everything board-specific |
| `tools/hlconv/` | PC converter and memory report |
| `tools/` | `build_hl1.py` builds the programs, `bench.py` estimates frame times, `start_maps.py` starts every map and plays a moment in it, `cachebench.py` shows where the CPU waits for PSRAM, `narm_emu.py` runs a `.narm` on the PC, `make_font.py` copies the firmware font |
| `tools/tests/`, `tests/pc/` | Tests, and the C programs they build |
| `vendor/` | Third-party source, unmodified. Git-ignored. |
| `data/` | Converted game data and `report.md`. Git-ignored: never commit or share it. |

## Convert the maps

Needs Python 3.14 with numpy. Run from `tools`:

```powershell
python -m hlconv --valve "C:/Program Files (x86)/Steam/steamapps/common/Half-Life/valve"
```

This writes `data/maps/*.hlp`, the models `data/models/*` (`.hls` tables for the game code, `.hlm` shapes and animations, `.tex` textures) and `data/report.md`. `--models-only` writes just the models. Options: `--map c1a0` for one map, `--first-mip 0` for full-size textures. The exit code is 1 if a map fails and 2 for bad arguments.

## Build and run on the board

Needs the Arm GCC from the Arduino RP2040 core, and `ffmpeg` on the path for the music. Set `HL_VALVE` to your `valve` folder and run from `tools`, after converting:

```powershell
python build_hl1.py
```

1. Copy the folder `data/sd/hl` to the root of the SD card. The card then has `/hl/hl1.narm`, `/hl/maps/` (`.hlp` maps, `.hla` models and sprites that few maps need, path graphs), `/hl/models/` (textures only), `/hl/speech.bin` and `/hl/music/` (without it the game is the same, but has no music). The speech file belongs to this build of the program: always copy both, or long speech stays silent.
2. Run `probe.narm`. It measures SD and memory speed and writes `/hl/probe.txt`.
3. Run `hl1.narm`. While its numbers are shown (F1), it adds a line to `/hl/walk.txt` every 5 seconds.

The program writes to `/hl`: `save0.sav` to `save6.sav` (automatic, quick, and five of your own), `now-<map>.sav` (maps as you left them in the current game) and `options.dat`.

`hl1.narm` contains the models that ten or more maps use, weapons, animations, most sounds, the display's pictures and text files, 7.4 MB with the code. The firmware builds that block in PSRAM before writing it, so it must stay under 7.8 MB (the build checks this; past it the firmware reports error -17). It is most of the flash for programs, so the firmware may remove other installed programs, which it installs again when they are launched. The firmware installs them in flash at the first launch, and the program reads them there. That makes `hl1.narm` game data too: **do not share it**. Maps and textures stay on the card, because they are copied to PSRAM and graphics memory anyway.

| Key | Action |
|---|---|
| W A S D, mouse | Walk and look |
| E | Use: buttons, chargers, trains, people |
| Space, Ctrl | Jump and crouch; up and down when flying |
| Shift | Walk slowly |
| Mouse buttons | Fire, second fire |
| 1 to 5, wheel | Choose a weapon; the left button takes it |
| Q | Last weapon |
| R | Reload |
| F | Flashlight |
| F6, F7 | Quick save, quick load |
| Escape | Menu |
| F1 | Show the numbers. Then V flies through walls and L switches the lighting |

## Run the tests

```powershell
python -m unittest discover -s tests -t .
```

The tests in `tests/pc` need MSYS2 GCC in `C:/msys64/mingw64`. Tests that use real maps are skipped until the maps are converted. `python bench.py` needs the Nano-20K-GPU checkout with its model built.

Set `HL_VALVE` to the `valve` folder to include the tests on the real maps.

## Third-party source

| Folder | Repository | Commit |
|---|---|---|
| `vendor/halflife` | https://github.com/ValveSoftware/halflife | `b1b5cf5892918535619b2937bb927e46cb097ba1` |
| `vendor/xash3d-fwgs` | https://github.com/FWGS/xash3d-fwgs | `833df889073b25503f912d85bd030256873f96da` |

`vendor/xash3d-fwgs/3rdparty/library_suffix` is a git submodule and must be fetched too. The design's licensing section covers what may be shared.

Files whose header names Xash3D are adapted from it and are under the GNU General Public License, version 3 or later: see [COPYING](COPYING).
