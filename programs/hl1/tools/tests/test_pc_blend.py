"""See-through sprites, beams and brush models, drawn by the GPU's reference renderer and compared with the original's formulas."""
import tempfile
import unittest
from pathlib import Path

import numpy as np

import picture
from hlconv.pack import build_pack
from hlconv.spriteconv import convert_sprite
from tests import pc
from tests.test_effects import GRAYS, sprite
from tests.test_pc_move import CORE, MAPS

FILES = ("world", "records", "surfcache", "decals", "draw", "figure", "sprite")
WHITE = np.array([255, 255, 255])


def sprites():
    """Three of 16 x 16 pixels, each in one color all over."""
    whole, colors = np.full((16, 16), 7), GRAYS.copy()
    colors[7] = 200, 100, 50
    cover = GRAYS.copy()
    cover[255] = 255, 255, 255                  # the color; the numbers in the picture are how much of it
    return {"sprites/holes.spr": convert_sprite(sprite([whole], colors, form=3)),
            "sprites/alpha.spr": convert_sprite(sprite([np.full((16, 16), 160)], cover, form=2)),
            "sprites/added.spr": convert_sprite(sprite([whole], colors, form=1))}


@unittest.skipUnless(MAPS[0].exists(), "no converted maps in data/maps")
class BlendTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = pc.build_test("test_blend", *CORE, *(f"src/render/{n}.c" for n in FILES))
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "pack").write_bytes(build_pack(sprites()))
            code, text = pc.run(exe, MAPS[0], Path(folder) / "pack", Path(folder) / "shot")
            if code:
                raise AssertionError(text)
            cls.shots = [picture.rgb(p) for p in picture.draw_files([Path(folder) / f"shot{i}" for i in range(15)])]
        cls.place = cls.shots[0]
        cls.sprite = (cls.shots[1] != cls.place).any(-1)
        cls.brush = (cls.shots[9] != cls.place).any(-1)

    def like(self, shot, expected, where):
        """Within what 5 and 6 bits a color allow."""
        self.assertGreater(where.sum(), 1000)
        off = np.abs(self.shots[shot] - np.clip(expected, 0, 255))[where]
        self.assertLess(off.mean(), 5)
        self.assertLess(np.percentile(off, 99), 18)

    def test_nothing_else_changes(self):
        for i in range(2, 8):
            self.assertFalse((self.shots[i] != self.place).any(-1)[~self.sprite].any(), i)

    def test_solid_sprite(self):
        self.like(1, np.broadcast_to([200, 100, 50], self.place.shape), self.sprite)

    def test_sprite_over(self):
        self.like(2, self.place * 0.5 + np.array([200, 100, 50]) * 0.5, self.sprite)

    def test_smoke_covers_by_its_picture(self):
        a = 160 / 255
        self.like(3, self.place * (1 - a) + np.array([0x60, 0x40, 0x20]) * a, self.sprite)
        a *= 100 / 255
        self.like(4, self.place * (1 - a) + WHITE * a, self.sprite)

    def test_added_light(self):
        self.like(5, self.place + np.array([0x60, 0x40, 0x20]) * (160 / 255), self.sprite)
        self.like(6, self.place + np.array([200, 100, 50]), self.sprite)
        self.like(7, self.place + np.array([200, 100, 50]) * np.array([255, 192, 96]) / 255 * (90 / 255), self.sprite)

    def test_beam_fades_along_its_way(self):
        added = (self.shots[8] - self.place).sum(-1).max(axis=0)
        seen = np.nonzero(added)[0]
        self.assertGreater(len(seen), 200)
        near, middle, end = (added[seen[int(len(seen) * f)]] for f in (0.05, 0.5, 0.9))
        self.assertGreater(near, middle * 1.4)
        self.assertGreater(middle, end * 2)

    def test_glass(self):
        full = self.shots[9]
        self.like(10, self.place * 0.5 + full * 0.5, self.brush)
        self.like(11, self.place + full * (100 / 255), self.brush)

    def test_glass_covers_what_is_behind(self):
        light = (self.shots[13] != self.place).any(-1) & self.brush
        self.like(12, self.shots[13] * 0.5 + self.shots[9] * 0.5, light)

    def test_one_color(self):
        self.like(14, self.place * (1 - 80 / 255) + np.array([0xC0, 0x40, 0x20]) * (80 / 255), self.brush)
