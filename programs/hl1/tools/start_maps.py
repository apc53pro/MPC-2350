"""Starts every map in the emulator and plays a moment at three places: python start_maps.py [map ...]

Prints a line for each map: models the program cannot find, figures, triangles and dropped triangles at each place, and what the game code complained
about. Pictures go to data/starts. Returns 1 if a map did not start or run.
"""
import shutil
import struct
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import picture
from bench import png
from build_hl1 import CAMPAIGN, ROOT, copy_card_files
from tests.test_game import Game, middle, program

OUT = ROOT / "data/starts"
LOOKS = (12, 20, 28)            # frames
WORKERS = 9


class Start(picture.Shots, Game):
    looks = LOOKS


def beside(game, number, seen):
    """In front of a monster, or of any entity with a model."""
    things = [t for t in game.things() if t.number > 1 and t.string("model").endswith(".mdl") and t.whole("solid")]
    things = [t for t in things if t.string("classname").startswith("monster")] or things
    if things:
        t = things[(len(things) - 1) * number // 2]
        seen.append(t.string("classname"))
        x, y, z = middle(t)
        game.put_player((x - 90, y, z), 0, fly=True)


def start(name, image, symbols):
    seen, rows = [], []

    def note(game):
        triangles, dropped = struct.unpack("<2I", game.uc.mem_read(game.address("frame_stats"), 8))
        figures, = struct.unpack("<i", game.uc.mem_read(game.address("figure_count"), 4))
        rows.append(f"{figures}/{triangles}/{dropped}")
    script = {LOOKS[0]: note, LOOKS[0] + 1: lambda g: beside(g, 1, seen), LOOKS[1]: note, LOOKS[1] + 1: lambda g: beside(g, 2, seen), LOOKS[2]: note}
    with tempfile.TemporaryDirectory() as folder:
        try:
            (Path(folder) / "hl/maps").mkdir(parents=True)
            shutil.copy2(ROOT / f"data/maps/{name}.hlp", Path(folder) / f"hl/maps/{name}.hlp")
            copy_card_files(Path(folder) / "hl", [name])
            game = Start(image, root=Path(folder), symbols=symbols, frames=LOOKS[2] + 2, frame_us=60000, script=script,
                         values={"first_map": name.encode() + b"\0"})
            game.run(9_000_000_000)
        except Exception as error:                      # any failure is the result
            return name, False, f"{type(error).__name__}: {error}"
        now = game.words("current_map")
        shots = game.pictures()
        sheet = np.zeros((480, 640), "<u2")             # the three at half their size
        for k, i in enumerate(i for i in LOOKS if i in shots):
            sheet[k // 2 * 240:k // 2 * 240 + 240, k % 2 * 320:k % 2 * 320 + 320] = shots[i][::2, ::2]
        png(OUT / f"{name}.png", sheet.tobytes())
        boxes = game.without_figure()
        log = " | ".join(line for line in game.words("game_log").splitlines() if line.strip())
        return name, now == name and len(rows) == len(LOOKS) and not boxes, f"{'NO MODEL: ' + str(boxes) + ' ' if boxes else ''}{' '.join(rows)} {','.join(seen)} {log[:300]}" + ("" if now == name else f" NOW IN {now!r}")


def main():
    names = sys.argv[1:] or CAMPAIGN
    OUT.mkdir(parents=True, exist_ok=True)
    image, symbols = program()
    bad = 0
    with ProcessPoolExecutor(WORKERS) as pool:
        for name, well, text in pool.map(start, names, [image] * len(names), [symbols] * len(names)):
            bad += not well
            print("ok    " if well else "FAILED", name, text, flush=True)
    print(f"{len(names) - bad} of {len(names)} maps")
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
