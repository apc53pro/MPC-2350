"""The display, texts and screen fades over a known background, compared with the original's formulas."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

import picture
from build_hl1 import INSTALL
from hlconv.fontconv import FONTS, build_fonts, menu_pictures
from hlconv.hudconv import build_hud
from hlconv.pack import build_pack
from tests import pc

ORANGE, LEFT, RIGHT = np.array([255, 160, 0]), np.array([60, 120, 90]), np.array([200, 180, 220])


def unpack(data, at, width):
    packed = np.frombuffer(data, np.uint8, offset=at).reshape(-1, width // 2)
    return np.stack([packed & 15, packed >> 4], -1).reshape(-1, width) * 17


def read_pictures(data):
    """{name: brightness from its uncropped corner on}"""
    _, count, width, _ = struct.unpack_from("<4s3I", data)
    sheet, out = unpack(data, 16 + 32 * count, width), {}
    for i in range(count):
        name, x, y, w, h, left, top = struct.unpack_from("<20s6h", data, 16 + 32 * i)
        out[name.rstrip(b"\0").decode()] = np.pad(sheet[y:y + h, x:x + w], ((top, 0), (left, 0)))
    return out


def write(data, font, text):
    """How much of each pixel a line of text covers."""
    sheet, at, pen = unpack(data, 16 + len(FONTS) * (4 + 95 * 16), 512), 16 + font * (4 + 95 * 16) + 4, 0
    out = np.zeros((40, 200), int)
    for c in text:
        x, y, w, h, left, top, advance, _ = struct.unpack_from("<8h", data, at + 16 * (ord(c) - 32))
        if c != " ":
            out[top:top + h, pen + left:pen + left + w] += sheet[y:y + h, x:x + w]
        pen += advance
    return out.clip(0, 255)


@unittest.skipUnless(INSTALL.exists() and sys.platform == "win32", "needs the game and Windows")
class DisplayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = pc.build_test("test_display", "src/core/assets.c", "src/core/arena.c", "src/render/sheet.c", "src/render/records.c")
        hud, fonts = build_hud(INSTALL / "sprites", menu_pictures(INSTALL)), build_fonts(INSTALL)
        cls.pictures, cls.fonts = read_pictures(hud), fonts
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "pack").write_bytes(build_pack({"hud.bin": hud, "fonts.bin": fonts}))
            code, text = pc.run(exe, Path(folder) / "pack", Path(folder) / "shot")
            if code:
                raise AssertionError(text)
            cls.shots = [picture.rgb(p) for p in picture.draw_files([Path(folder) / f"shot{i}" for i in range(8)])]

    def like(self, shot, x, y, expected):
        h, w = expected.shape[:2]
        off = np.abs(self.shots[shot][y:y + h, x:x + w] - np.clip(expected, 0, 255))
        self.assertLess(off.max(), 14)              # what 5 bits a color and 16 strengths allow
        self.assertLess(off.mean(), 6)

    def added(self, shot, x, y, brightness, color, behind):
        self.assertGreater((brightness > 0).sum(), 30)
        self.like(shot, x, y, behind + brightness[..., None] * color / 255)

    def test_pictures_add_light(self):
        cross = self.pictures["cross"]
        self.added(0, 100, 100, cross, ORANGE, LEFT)
        self.added(0, 400, 100, cross, ORANGE * 100 / 255, RIGHT)
        self.added(0, 200, 100, self.pictures["number_5"], ORANGE, LEFT)

    def test_parts(self):
        suit, light = self.pictures["suit_full"].copy(), self.pictures["flash_full"].copy()
        suit[:25], light[:, :12] = 0, 0
        self.added(0, 100, 200, suit, ORANGE, LEFT)
        self.added(0, 200, 200, light, ORANGE, LEFT)

    def test_turned(self):
        """Kept with rows for columns."""
        pain = self.pictures["pain_1"].T
        self.assertGreater(pain.shape[0], pain.shape[1])
        self.added(0, 416, 176, pain, np.array([250, 0, 0]), RIGHT)

    def test_solid(self):
        pointer = self.pictures["pointer"]
        self.like(0, 500, 100, np.where(pointer[..., None] > 0, pointer[..., None], RIGHT))

    def test_box(self):
        self.like(0, 20, 20, np.broadcast_to(LEFT + ORANGE * 128 / 255, (30, 40, 3)))
        self.like(0, 61, 20, np.broadcast_to(LEFT, (30, 40, 3)))

    def test_faint_parts_are_kept(self):
        self.assertTrue(((self.pictures["w_9mmar"] > 0) & (self.pictures["w_9mmar"] < 80)).any())

    def test_text_covers(self):
        """Its edges let through what is behind, whatever that is."""
        cover = write(self.fonts, 0, "New game")[..., None] / 255
        for x, y, behind in ((40, 100, LEFT), (400, 100, RIGHT), (40, 300, LEFT)):
            self.like(1, x, y, cover * [238, 174, 0] + (1 - cover) * behind)

    def test_text_adds_light(self):
        letters = write(self.fonts, 4, "OFFICE")
        for x, behind in ((40, LEFT), (400, RIGHT)):
            self.added(1, x, 200, letters, np.array([100, 200, 50]), behind)

    def test_screen(self):
        for x, behind in ((0, LEFT), (320, RIGHT)):
            half = lambda color: np.broadcast_to(color, (480, 320, 3))
            self.like(2, x, 0, half(behind * 155 / 255))
            self.like(3, x, 0, half((behind + [32, 64, 192]) / 2))
            self.like(4, x, 0, half([255, 255, 255]))
            self.like(5, x, 0, half(behind * [128, 64, 255] / 255))
            self.like(6, x, 0, half(behind * 204 / 255))
            self.like(7, x, 0, half(behind))


if __name__ == "__main__":
    unittest.main()
