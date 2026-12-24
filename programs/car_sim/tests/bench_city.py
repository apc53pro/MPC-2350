"""Compare CPU/cache estimates and optional pixel-exact GPU replays of Port Alder.

Run with the same PYTHONPATH as check_psram.py. Use --replay with an existing
replay_frames executable and --out to save the first rendered frame per view.
Use --reference with a previous output directory to check the RGB565 pixels.
"""
import argparse
import os
from pathlib import Path
import struct
import subprocess

import check_psram as perf
from play_car_sim import COMPILER, ROOT

VIEWS = {
    "market": (0, 9), "driving": (0, 1), "bank": (1, 9), "freight": (5, 9),
    "square": (2, 9), "hotel": (3, 9), "garage": (4, 9), "financial": (6, 9),
    "north": (7, 9), "avenue": (8, 1),
}


def run(view, args):
    scene, script = VIEWS[view]
    folder = args.out / view
    folder.mkdir(parents=True, exist_ok=True)
    binary = folder / "scene.narm"
    table = folder / "scene.txt"
    subprocess.run([str(args.compiler), str(ROOT / "programs/car_sim/car_sim.tc"), "-O3", "--preemptive",
                    "-DCS_CITY_START=1", "-DCS_FRAMES=5", "-DCS_WARMUP=4", "-DCS_CAMERA=0",
                    f"-DCS_SCENE={scene}", f"-DCS_SCRIPT={script}", "-I", str(ROOT / "sdk"),
                    "-I", str(args.compiler.parent), "-o", str(binary)], check=True,
                   stdout=subprocess.DEVNULL, env=dict(os.environ, NARMCC_MAP=str(table)))
    symbols = sorted((int(line.split()[1], 16), line.split()[2])
                     for line in table.read_text().splitlines() if line.startswith("data "))
    events, voices, game = perf.record(binary)
    image = perf.narm_image.NarmImage(binary.read_bytes())
    text_bytes = (perf.narm_image.harness_placement(image)[perf.narm_image.RODATA]
                  + image.size(perf.narm_image.RODATA) - perf.narm_image.HARNESS_TEXT)
    frame, wait, code, by = perf.replay(events, voices, text_bytes, symbols)
    assert all(f["passes"] == 1 and not f["again"] for f in game.frames)
    sent = sum(f["bytes"] for f in game.frames[2:-1]) / len(game.frames[2:-1])
    print(f"{view:10s} CPU {frame:5.2f} ms incl. PSRAM {wait:5.2f} ms, {sent:6.0f} bytes",
          flush=True)
    if args.report:
        print(f"    code {code:.2f} " + " ".join(f"{key} {t:.2f}" for t, key in by[:7]))
    if args.replay:
        trace = folder / "scene.gdcmd"
        with trace.open("wb") as target:
            for cmd, data in game.commands:
                target.write(struct.pack("<II", cmd, len(data)))
                target.write(data)
                if cmd == 7:
                    break
        subprocess.run([str(args.replay), str(trace), str(folder)], check=True,
                       stdout=subprocess.DEVNULL)
        pixels = (folder / "frame0.raw").read_bytes()
        assert len(pixels) == 640 * 480 * 2
        if args.reference:
            before = (args.reference / view / "frame0.raw").read_bytes()
            assert pixels == before, f"{view} changed pixels"
            print("    All 307200 pixels match.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=COMPILER)
    parser.add_argument("--out", type=Path, default=ROOT / "build/car_sim/city_bench")
    parser.add_argument("--replay", type=Path)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--report", action="store_true")
    parser.add_argument("--views", nargs="+", choices=VIEWS, default=list(VIEWS)[:4])
    options = parser.parse_args()
    if options.reference and (not options.replay or options.out.resolve() == options.reference.resolve()):
        parser.error("--reference needs --replay and a separate output directory")
    for name in options.views:
        run(name, options)
