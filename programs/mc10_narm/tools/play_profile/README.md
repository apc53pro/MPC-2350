# Whole-game frame profiler

## All areas at once: `profile_all.py`

    set PYTHONPATH=<MPC-2350_Firmware>/build/mmbasic-gpu/python
    python profile_all.py --work W [--baseline W0/report.json] [--verify-against W0/game.narm] [--only play,menus]

Builds the current source (with a map). Then it runs `load`, `play`,
`turn`, `stream` (3 chunk crossings), `menus` and `edit` in parallel
emulator processes, each on its own copy of the game files.

It writes `W/report.md` and `report.json` with:
- per-scenario results;
- SD calls by caller (each call is charged `--file-call-ms`, 10 ms by
  default);
- the bytes sent to the GPU;
- fast-SRAM use, flagged when the firmware would put everything in PSRAM;
- the top functions per scenario and across scenarios.

The saves the runs wrote are checked with `check_regions.py`.

- `--baseline` adds the change against an earlier report.
- `--verify-against` byte-compares the GPU command stream of 6 turning
  frames with a reference image (`run_play.py --fixed-clock`).

Digging further:
- `run_play.py --dump-prof P.json` writes the raw per-block profile.
- `annotate.py IMAGE MAP P.json FUNCTION` disassembles a function with its
  counts.
- `spill_share.py IMAGE MAP P.json` measures stack spill traffic.
- `NARMCC_IR_DEBUG=1` makes the compiler list the functions that fall back
  to its naive emitter.

## Single scenarios

Runs a real MC10 NARM image under Unicorn: emulated SD card (game files plus
`MC10/saves`), scripted menu input into *New World*, a modelled clock (3 cycles
per instruction for PSRAM code, 1.3 for SRAM code at 375 MHz) and acknowledged
GPU services. GPU render and bus time are not modelled; uploads, passes and
fences are counted per frame. Reports are estimates, not board timings.

    narmcc mc10_narm.tc ... -o game.narm          # with NARMCC_MAP=game.map
    set PYTHONPATH=<MPC-2350_Firmware>/build/mmbasic-gpu/python
    python run_play.py game.narm game.map --root WORKDIR --fresh --frames 3 --trace t.bin
    #   --f3 (overlay on), --scenario (pause, F3, inventory, turning), --options FILE

Loading and streaming:

    python run_play.py game.narm game.map --root W --fresh --profile-load --out L
    #   time and profile world select -> first gameplay frame (L_load.txt)
    python run_play.py game.narm game.map --root W --fresh --walk 120 --teleport --crossings 4 --dump-cache eq
    #   move the player one chunk per stream (+x, then +x+z), time each stream
    #   freeze (<out>_streamN.txt) and dump the surface cache to eq_N.json

`--walk S` alone holds W instead (the player can stall on terrain; `--jump`
holds space too). Compare dumps of an image built with `-DMC10_FULL_REBUILD=1`
to check the incremental stream rebuild against a full one.

The memory guards follow the firmware's MPU sizes; `NOGUARD=1` turns them off.
Unicorn 2.1 on Windows corrupts host memory on long runs as its translation
cache grows, so the harness flushes it every 8 presents (`NOFLUSH=1` to stop).

`<out>_funcs.txt` lists instructions per function over the measured frames.
A `--trace` file replays through `tools/gpu_frame_bench/replay.cpp`;
`cmpimg.py a.raw b.raw` compares two replayed frames and writes PNGs.
