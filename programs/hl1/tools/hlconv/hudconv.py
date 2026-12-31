"""The pictures of the display (digits, icons, weapons, crosshairs) in one sheet. src/engine/hud.c draws them.

hud.bin: "HLHD", count, width, height; then for each picture: name (20 bytes), x, y, width, height in the sheet, how far
its left and top edges were cropped (6 int16); then the sheet, 4 bits a pixel, low half of a byte first. The program adds
them to the scene as light, in the color it needs.
"""
import re
import struct
from pathlib import Path

import numpy as np

WIDTH = 512
PLAIN = re.compile(r"number_\d|cross|suit_\w+|flash_\w+|dmg_\w+|train_\w+|item_\w+|bucket\d|title_\w+|divider|selection")


def sprite(path, frame=0):
    """One of a sprite's frames as brightness, 0 to 255."""
    data = path.read_bytes()
    if data[:4] != b"IDSP" or struct.unpack_from("<i", data, 4)[0] != 2:
        raise ValueError(f"{path.name} is not a sprite")
    colors = np.frombuffer(data, np.uint8, 768, 42).reshape(-1, 3).max(axis=1).copy()
    if struct.unpack_from("<i", data, 12)[0] == 3:
        colors[255] = 0                         # the transparent one
    at = 42 + 768
    while True:
        width, height = struct.unpack_from("<2i", data, at + 12)
        if not frame:
            return colors[np.frombuffer(data, np.uint8, width * height, at + 20)].reshape(height, width)
        at, frame = at + 20 + width * height, frame - 1


def entries(path):
    """{name: (sprite, x, y, width, height)} for a screen 640 wide."""
    out = {}
    for line in path.read_text("latin-1").splitlines():
        p = line.split("//")[0].split()
        if len(p) == 7 and p[1] == "640":
            out.setdefault(p[0], (p[2], *map(int, p[3:])))
    return out


def pictures(sprites):
    """[(name, brightness array)]"""
    sprites, sheets, out = Path(sprites), {}, []

    def add(name, entry):
        file, x, y, w, h = entry
        if file not in sheets:
            sheets[file] = sprite(sprites / f"{file}.spr")
        out.append((name, sheets[file][y:y + h, x:x + w]))
    for name, entry in entries(sprites / "hud.txt").items():
        if PLAIN.fullmatch(name):
            add(name, entry)
    for path in sorted(sprites.glob("weapon_*.txt")):
        short = path.stem.lower().removeprefix("weapon_")
        for key, letter in (("weapon_s", "w_"), ("weapon", "u_"), ("ammo", "a_"), ("ammo2", "b_"), ("crosshair", "c_")):
            entry = entries(path).get(key)
            if entry and short != "question":
                add(letter + short, entry)
    for i in range(4):                          # where harm comes from: ahead, right, behind, left
        image = sprite(sprites / "640_pain.spr", i)
        out.append((f"pain_{i}", image.T if i & 1 else image))      # lying down they fit one row
    return out


def build_hud(sprites, others=()):
    """others: more pictures, as (name, brightness)."""
    cut = []
    for name, image in [*pictures(sprites), *others]:
        levels = np.round(image / 17).astype(np.uint8)
        rows, columns = np.nonzero(levels.any(axis=1))[0], np.nonzero(levels.any(axis=0))[0]
        top, left = (rows[0], columns[0]) if len(rows) else (0, 0)
        part = levels[top:rows[-1] + 1, left:columns[-1] + 1] if len(rows) else levels[:1, :1]
        cut.append((name, left, top, part))
    x = y = shelf = 0
    places, seen = {}, {}
    for name, _, _, part in sorted(cut, key=lambda c: (-c[3].shape[0], -c[3].shape[1])):
        key = (part.shape, part.tobytes())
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
    for name, left, top, part in sorted(cut, key=lambda c: c[0]):
        (px, py), (h, w) = places[name], part.shape
        sheet[py:py + h, px:px + w] = part
        if len(name) > 19:
            raise ValueError(name)
        head += struct.pack("<20s6h", name.encode(), px, py, w, h, left, top)
    return bytes(head) + (sheet[:, ::2] | sheet[:, 1::2] << 4).tobytes()
