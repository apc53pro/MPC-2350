"""Tiny synthetic game files. No Half-Life data is stored in the project."""
import os
import struct
import tempfile
import unittest
from pathlib import Path

VALVE = Path(os.environ["HL_VALVE"]) if os.environ.get("HL_VALVE") else None
needs_game = unittest.skipUnless(VALVE, "HL_VALVE is not set")


class TempCase(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = Path(temp.name)


def miptex(name, width, height, palette=None, fill=1, pixels=True):
    head = struct.pack("<16sII", name.encode(), width, height)
    if not pixels:
        return head + struct.pack("<4I", 0, 0, 0, 0)
    offsets, body, at = [], b"", 40
    for level in range(4):
        size = (width >> level) * (height >> level)
        offsets.append(at + len(body))
        body += bytes([min(fill + level, 255)]) * size
    colors = b"".join(bytes(c) for c in (palette or []))
    return head + struct.pack("<4I", *offsets) + body + struct.pack("<H", 256) + colors.ljust(768, b"\0") + b"\0\0"


def make_wad(path, textures):
    """textures: {name: miptex bytes}"""
    body, table = b"", b""
    for name, data in textures.items():
        table += struct.pack("<iiibbh16s", 12 + len(body), len(data), len(data), 0x43, 0, 0, name.encode())
        body += data
    path.write_bytes(struct.pack("<4sii", b"WAD3", len(textures), 12 + len(body)) + body + table)
    return path


def make_bsp(path, *, version=30, texture="WALL", embedded=False, light=True, entities=(), offset=0.0,
             special=False):
    """One 64x64 square at z=0, a solid leaf and an empty leaf."""
    ents = [{"classname": "worldspawn"}, *entities]
    text = "".join("{\n" + "".join(f'"{k}" "{v}"\n' for k, v in e.items()) + "}\n" for e in ents)
    tex = miptex(texture, 64, 32, fill=5, pixels=embedded)
    lumps = [
        text.encode() + b"\0",
        struct.pack("<4fi", 0, 0, 1, 0, 2),
        struct.pack("<ii", 1, 8) + tex,
        struct.pack("<12f", 0, 0, 0, 64, 0, 0, 64, 64, 0, 0, 64, 0),
        b"\x01",
        struct.pack("<ihh6hHH", 0, -2, -1, 0, 0, 0, 64, 64, 64, 0, 1),
        struct.pack("<8fii", 1, 0, 0, offset, 0, 1, 0, 0, 0, 1 if special else 0),
        struct.pack("<HHiHH4Bi", 0, 0, 0, 4, 0, 0, 255, 255, 255, 0 if light else -1),
        bytes([100, 150, 200]) * 36 if light else b"",
        struct.pack("<ihh", 0, -1, -2),
        struct.pack("<ii6hHH4B", -2, -1, *[0] * 6, 0, 0, 0, 0, 0, 0)
        + struct.pack("<ii6hHH4B", -1, 0, 0, 0, 0, 64, 64, 64, 0, 1, 0, 0, 0, 0),
        struct.pack("<H", 0),
        struct.pack("<10H", 0, 0, 0, 1, 1, 2, 3, 2, 3, 0),
        struct.pack("<4i", 1, 2, -3, 4),
        struct.pack("<9f4iiii", 0, 0, 0, 64, 64, 64, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1),
    ]
    at, table, body = 4 + 15 * 8, b"", b""
    for lump in lumps:
        table += struct.pack("<ii", at + len(body), len(lump))
        body += lump + b"\0" * (-len(lump) % 4)
    path.write_bytes(struct.pack("<i", version) + table + body)
    return path
