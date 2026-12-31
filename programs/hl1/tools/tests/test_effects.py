"""Sprites and decals as the converter makes them, and the light, marks and flashes of shots in the running game."""
import struct
import unittest

import numpy as np

from hlconv.musicconv import TRACKS
from hlconv.spriteconv import build_decals, convert_sprite, four_bits, read_sprite, sixteen


def sprite(frames, palette, form=1, kind=2):
    """A sprite file. frames: arrays of palette numbers."""
    h, w = frames[0].shape
    head = b"IDSP" + struct.pack("<iiifiiifi", 2, kind, form, 1.0, w, h, len(frames), 0.0, 0) + struct.pack("<h", 256)
    body = b"".join(struct.pack("<5i", 0, -w // 2, h // 2, w, h) + f.astype(np.uint8).tobytes() for f in frames)
    return head + np.asarray(palette, np.uint8).tobytes() + body


GRAYS = np.repeat(np.arange(256)[:, None], 3, axis=1)


class SpriteTest(unittest.TestCase):
    def test_brightness_becomes_cover(self):
        picture = np.zeros((4, 8), int)
        picture[1, 2], picture[2, 5] = 255, 128
        data = sprite([picture], GRAYS)
        self.assertEqual(read_sprite(data)[3][0][2].tolist(), picture.tolist())
        out = convert_sprite(data)
        magic, kind, adds, frames, step, w, h, left, top = struct.unpack_from("<4s8h", out)
        self.assertEqual((magic, kind, adds, frames, step, w, h, left, top), (b"HLSP", 2, 1, 1, 1, 8, 4, -4, 2))
        table = [struct.unpack_from("<2H", out, 20 + 4 * i) for i in range(16)]
        texels = [b >> 4 * k & 15 for b in out[84:] for k in range(2)]
        self.assertEqual(len(texels), 32)
        covers = [table[t][1] for t in texels]
        self.assertEqual({i: c for i, c in enumerate(covers) if c}, {10: 255, 21: 128})
        self.assertEqual({table[t][0] for t in texels if table[t][1]}, {0xFFFF})        # the color itself is not dimmed

    def test_forms(self):
        """Whether its brightness, its numbers or nothing says how much a color covers."""
        picture = np.full((4, 4), 128)
        for form, stored in ((0, 0), (1, 1), (2, 2), (3, 0)):
            self.assertEqual(struct.unpack_from("<h", convert_sprite(sprite([picture], GRAYS, form)), 6)[0], stored)

    def test_long_animations_keep_16_frames_or_fewer(self):
        out = convert_sprite(sprite([np.full((2, 2), 200 + i) for i in range(40)], GRAYS))
        _, _, _, frames, step, w, h, *_ = struct.unpack_from("<4s8h", out)
        self.assertEqual((frames, step), (40, 3))
        self.assertEqual(len(out), 84 + 14 * w * h // 2)

    def test_nothing_visible(self):
        colors, covers, place = sixteen(GRAYS, np.zeros(256, int), np.ones(256))
        self.assertEqual((covers.any(), place.any()), (False, False))

    def test_four_bits(self):
        self.assertEqual(four_bits(np.array([[1, 2, 3, 15]])), bytes((0x21, 0xF3)))


class DecalTest(unittest.TestCase):
    def test_only_named_ones(self):
        def picture(name, level):
            data = struct.pack("<16s6I", name, 16, 16, 40, 296, 360, 376) + bytes([level]) * 256 + bytes(64 + 16 + 4)
            return data + struct.pack("<H", 256) + bytes(765) + bytes((255, 0, 0)) + bytes(2)
        pictures = [(b"{SHOT1", picture(b"{SHOT1", 255)), (b"{OTHER", picture(b"{OTHER", 9))]
        wad, table = bytearray(12), b""
        for name, data in pictures:
            table += struct.pack("<iiibbh16s", len(wad), len(data), len(data), 0x43, 0, 0, name)
            wad += data
        struct.pack_into("<4s2i", wad, 0, b"WAD3", 2, len(wad))
        out = build_decals(bytes(wad) + table, {"{shot1"})
        self.assertEqual(struct.unpack_from("<4sI16s4HI", out), (b"HLDC", 1, b"{shot1".ljust(16, b"\0"), 16, 16, 0xF800, 0, 36))
        self.assertEqual(out[36:], b"\xff" * 128)


class MusicListTest(unittest.TestCase):
    def test_numbers(self):
        self.assertEqual((min(TRACKS), max(TRACKS), len(set(TRACKS.values()))), (2, 28, 27))
