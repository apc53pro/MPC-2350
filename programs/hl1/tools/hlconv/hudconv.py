"""The pictures of the display (digits, icons, weapons, crosshairs) in one sheet. src/engine/hud.c draws them.

hud.bin: "HLHD", count, width, height; then for each picture: name (20 bytes), x, y, width, height in the sheet, how far
its left and top edges were cropped, color (0 the display's orange, 1 red, 2 white, 3 the menu's glow, 4 gray), zero (8 int16); then the sheet, 4 bits
a pixel, low half of a byte first. 0 is not drawn.
"""
import re
import struct
from pathlib import Path

import numpy as np

WIDTH = 512
ORANGE, RED, WHITE = range(3)
PLAIN = re.compile(r"number_\d|cross|suit_\w+|flash_\w+|dmg_\w+|train_\w+|item_\w+|bucket\d|title_\w+|divider")


def sprite(path):
    """A sprite's first frame as brightness, 0 to 255."""
    data = path.read_bytes()
    if data[:4] != b"IDSP" or struct.unpack_from("<i", data, 4)[0] != 2:
        raise ValueError(f"{path.name} is not a sprite")
    colors = np.frombuffer(data, np.uint8, 768, 42).reshape(-1, 3).max(axis=1).copy()
    if struct.unpack_from("<i", data, 12)[0] == 3:
        colors[255] = 0                         # the transparent one
    width, height = struct.unpack_from("<2i", data, 42 + 768 + 12)
    return colors[np.frombuffer(data, np.uint8, width * height, 42 + 768 + 20)].reshape(height, width)


def entries(path):
    """{name: (sprite, x, y, width, height)} for a screen 640 wide."""
    out = {}
    for line in path.read_text("latin-1").splitlines():
        p = line.split("//")[0].split()
        if len(p) == 7 and p[1] == "640":
            out.setdefault(p[0], (p[2], *map(int, p[3:])))
    return out


def pictures(sprites):
    """[(name, color, brightness array)]"""
    sprites, sheets, out = Path(sprites), {}, []

    def add(name, color, entry):
        file, x, y, w, h = entry
        if file not in sheets:
            sheets[file] = sprite(sprites / f"{file}.spr")
        out.append((name, color, sheets[file][y:y + h, x:x + w]))
    for name, entry in entries(sprites / "hud.txt").items():
        if PLAIN.fullmatch(name):
            add(name, WHITE if name.startswith("title") else ORANGE, entry)
            if name.startswith("number") or name == "cross":
                add("red_" + name, RED, entry)
    for path in sorted(sprites.glob("weapon_*.txt")):
        short = path.stem.lower().removeprefix("weapon_")
        for key, letter in (("weapon_s", "w_"), ("weapon", "u_"), ("ammo", "a_"), ("ammo2", "b_"), ("crosshair", "c_")):
            entry = entries(path).get(key)
            if entry and short != "question":
                add(letter + short, ORANGE, entry)
    return out


def build_hud(sprites, others=()):
    """others: more pictures, as (name, color, brightness)."""
    cut = []
    for name, color, image in [*pictures(sprites), *others]:
        levels = np.round(image / 17).astype(np.uint8)
        if name != "pointer":
            levels[levels < (5 if name.startswith(("w_", "u_")) else 1 if color > 2 else 2)] = 0  # faint stripes need real blending
        rows, columns = np.nonzero(levels.any(axis=1))[0], np.nonzero(levels.any(axis=0))[0]
        top, left = (rows[0], columns[0]) if len(rows) else (0, 0)
        part = levels[top:rows[-1] + 1, left:columns[-1] + 1] if len(rows) else levels[:1, :1]
        cut.append((name, color, left, top, part))
    x = y = shelf = 0
    places, seen = {}, {}
    for name, color, _, _, part in sorted(cut, key=lambda c: (-c[4].shape[0], -c[4].shape[1])):
        key = (color, part.shape, part.tobytes())
        if key in seen:                         # several weapons share pictures
            places[name] = seen[key]
            continue
        h, w = part.shape
        if x + w > WIDTH:
            x, y, shelf = 0, y + shelf, 0
        places[name] = seen[key] = x, y
        shelf = max(shelf, h)
        x += w
    sheet = np.zeros((y + shelf, WIDTH), np.uint8)
    head = bytearray(struct.pack("<4s3I", b"HLHD", len(cut), WIDTH, len(sheet)))
    for name, color, left, top, part in sorted(cut):
        (px, py), (h, w) = places[name], part.shape
        sheet[py:py + h, px:px + w] = part
        if len(name) > 19:
            raise ValueError(name)
        head += struct.pack("<20s8h", name.encode(), px, py, w, h, left, top, color, 0)
    return bytes(head) + (sheet[:, ::2] | sheet[:, 1::2] << 4).tobytes()
