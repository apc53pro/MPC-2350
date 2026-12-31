"""Sprites (explosions, flashes, beams) and decals (bullet marks, blood, signs) in 16 levels, read in place by the board.

Each color of a sprite has a cover, 0 to 255: how much of it there is. For pictures that the original adds to the screen
this is the brightness, and the color is stored at full brightness. src/render/sprite.c makes textures of them.
"""
import re
import struct

import numpy as np

from .bsp import FormatError
from .textures import rgb565

NORMAL, ADDED, ALPHA, HOLES = range(4)
MAX_FRAMES = 16         # longer animations keep every second or third frame


def read_sprite(data):
    """(orientation, format, palette, [(left, top, indices)])"""
    if data[:4] != b"IDSP" or struct.unpack_from("<i", data, 4)[0] != 2:
        raise FormatError("not a sprite")
    kind, form = struct.unpack_from("<2i", data, 8)
    count, = struct.unpack_from("<i", data, 28)
    palette = np.frombuffer(data, np.uint8, 768, 42).reshape(-1, 3).astype(int)
    frames, at = [], 42 + 768
    for _ in range(count):
        group, left, top, w, h = struct.unpack_from("<5i", data, at)
        if group:
            raise FormatError("grouped frames")
        frames.append((left, top, np.frombuffer(data, np.uint8, w * h, at + 20).reshape(h, w)))
        at += 20 + w * h
    return kind, form, palette, frames


def adds(palette, frames):
    """If a picture without holes has a black background: only ever shown added."""
    return all(palette[f[2][0, 0]].max() < 16 for f in frames)


def colors_of(palette, form, frames):
    """For each of the 256 entries: (color at full brightness, cover)."""
    level = palette.max(axis=1)
    if form == NORMAL and adds(palette, frames):
        form = ADDED
    if form == ADDED:
        full = palette * 255 // np.maximum(level, 1)[:, None]
        return full, level.copy()
    if form == ALPHA:                           # one color, which the game replaces
        return np.repeat(palette[255:256], 256, axis=0), np.arange(256)
    cover = np.full(256, 255)
    if form == HOLES:
        cover[255] = 0
    return palette, cover


def sixteen(color, cover, uses):
    """16 (color, cover) that stand for 256 used so often, and the one for each. The first covers nothing."""
    points = np.column_stack([color * cover[:, None] / 255, cover * 1.5])
    seen = np.nonzero((uses > 0) & (cover >= 6))[0]
    place = np.zeros(256, int)
    if not len(seen):
        return np.zeros((16, 3), int), np.zeros(16, int), place
    weight = np.sqrt(uses[seen])
    centers = points[seen[np.linspace(0, len(seen) - 1, min(15, len(seen))).astype(int)][np.argsort(cover[seen[np.linspace(0, len(seen) - 1, min(15, len(seen))).astype(int)]])]]
    for _ in range(12):
        near = ((points[seen][:, None] - centers[None]) ** 2).sum(axis=2).argmin(axis=1)
        for i in range(len(centers)):
            if (near == i).any():
                centers[i] = np.average(points[seen][near == i], axis=0, weights=weight[near == i])
    out, covers = np.zeros((16, 3), int), np.zeros(16, int)
    for i in range(len(centers)):
        part = near == i
        if part.any():
            much = weight[part] * cover[seen][part]
            out[i + 1] = np.average(color[seen][part], axis=0, weights=much)
            covers[i + 1] = np.average(cover[seen][part], weights=weight[part])
    place[seen] = near + 1
    return out, covers, place


def four_bits(index):
    index = index.astype(np.uint8)
    return (index[:, ::2] | index[:, 1::2] << 4).tobytes()


def convert_sprite(data):
    """"HLSP", orientation, form (0 whole or with holes, 1 light to add, 2 one color with a cover at each point), frames, frames stored for each `step`,
    width, height, left, top (int16; left and top from its middle), then 16 of color and cover (uint16), then the frames."""
    kind, form, palette, frames = read_sprite(data)
    left, top = min(f[0] for f in frames), max(f[1] for f in frames)
    width = max(f[0] - left + f[2].shape[1] for f in frames)
    height = max(top - f[1] + f[2].shape[0] for f in frames)
    width += width % 2
    color, cover = colors_of(palette, form, frames)
    step = -(-len(frames) // MAX_FRAMES)
    kept = frames[::step]
    sheets = []
    for l, t, picture in kept:
        sheet = np.full((height, width), -1)
        sheet[top - t:top - t + picture.shape[0], l - left:l - left + picture.shape[1]] = picture
        sheets.append(sheet)
    uses = np.bincount(np.concatenate([s[s >= 0] for s in sheets]), minlength=256)
    colors, covers, place = sixteen(color, cover, uses)
    stored = 2 if form == ALPHA else int(form == ADDED or (form == NORMAL and adds(palette, frames)))
    head = struct.pack("<4s8h", b"HLSP", kind, stored, len(frames), step, width, height, left, top)
    table = b"".join(struct.pack("<2H", rgb565(tuple(int(v) for v in c)), int(k)) for c, k in zip(colors, covers))
    return head + table + b"".join(four_bits(np.where(s < 0, 0, place[np.maximum(s, 0)])) for s in sheets)


def used_decals(world_source, maps):
    """The names in the game's list and in the maps."""
    names = {n.lower() for n in re.findall(r'"(\{[^"]+)"', world_source)}
    return names | {e.get("texture", "").lower() for m in maps for e in m.entities if e.get("classname") == "infodecal"} - {""}


def build_decals(wad, names):
    """decals.bin, as src/render/decals.c reads it."""
    count, table = struct.unpack_from("<2i", wad, 4)
    found = {}
    for i in range(count):
        at, *_, name = struct.unpack_from("<iiibbh16s", wad, table + 32 * i)
        name = name.split(b"\0")[0].decode("latin-1").lower()
        if name not in names:
            continue
        w, h, first, _, _, last = struct.unpack_from("<6I", wad, at + 16)
        colors = at + last + (w >> 3) * (h >> 3) + 2
        cover = np.frombuffer(wad, np.uint8, w * h, at + first).reshape(h, w)
        found[name] = w, h, rgb565(tuple(wad[colors + 765:colors + 768])), four_bits((cover.astype(int) + 8) // 17)
    if len(found) > 255:
        raise FormatError("too many decals")        # their numbers are sent as bytes
    out, texels = bytearray(b"HLDC" + struct.pack("<I", len(found))), bytearray()
    for name, (w, h, color, data) in sorted(found.items()):
        out += struct.pack("<16s4HI", name.encode("latin-1"), w, h, color, 0, 8 + 28 * len(found) + len(texels))
        texels += data
    return bytes(out + texels)
