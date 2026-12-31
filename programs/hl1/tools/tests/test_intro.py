"""Valve's film before the menu."""
import shutil
import struct
import subprocess
import unittest

import numpy as np

import picture
from build_hl1 import INSTALL, copy_intro
from hlconv.introconv import CROP
from tests import pc
from tests.fixtures import TempCase
from tests.test_game import Game
from tests.test_play import ENTER, PlayCase

FILM = INSTALL / "media/valve.webm"


@unittest.skipUnless(FILM.exists(), "no Half-Life")
class FilmTest(TempCase):
    def test_pictures(self):
        """Every frame is close to that of the game's own file."""
        copy_intro(self.tmp)
        path = self.tmp / "media/valve.hlv"
        data = path.read_bytes()
        magic, wide, high, rate, frames, size = struct.unpack_from("<4s4HI", data)
        self.assertEqual((magic, wide, high, rate, frames, size), (b"HLV1", CROP[0], CROP[1], 15, 150, len(data) - 16))
        self.assertLess(len(data), 1_400_000)
        exe = pc.build_test("test_cinepak", "src/core/cinepak.c")
        self.assertEqual(pc.run(exe, path, self.tmp / "out.raw"), (0, ""))
        ours = np.fromfile(self.tmp / "out.raw", np.uint16).reshape(frames, high, wide)

        film = subprocess.run(["ffmpeg", "-v", "error", "-i", str(FILM), "-vf", "crop={}:{}:{}:{}".format(*CROP), "-pix_fmt", "rgb24",
                               "-f", "rawvideo", "-"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, check=True).stdout
        film = np.frombuffer(film, np.uint8).reshape(-1, high, wide, 3)
        self.assertEqual(len(film), frames)
        shown = np.stack([(ours >> 11) * 255 // 31, (ours >> 5 & 63) * 255 // 63, (ours & 31) * 255 // 31], -1).astype(int)
        self.assertLess(np.sqrt(np.mean((shown - film) ** 2, axis=(1, 2, 3))).max(), 6)


@unittest.skipUnless(FILM.exists(), "no Half-Life")
class IntroTest(PlayCase):
    def start(self, frames, **options):
        class Card(picture.Shots, Game):
            looks = (70,)

            def __init__(self, *a, **k):
                copy_intro(k["root"] / "hl")
                super().__init__(*a, **k)
        return self.play([], kind=Card, frames=frames, frame_us=100000, **options)          # the film shows ten pictures a second

    def test_shown_and_heard(self):
        seen = {}
        game = self.start(75, script={70: lambda g: seen.update(track=self.whole(g, "music"), open=self.whole(g, "menu"))})
        self.assertEqual((seen["track"], seen["open"]), (1, 0))
        self.assertGreater(np.abs(np.concatenate(game.heard)).max(), 500)
        shown, (wide, high, x, y) = picture.rgb(game.pictures()[70]).max(-1), CROP
        self.assertGreater(shown[y:y + high, x:x + wide].mean(), 30)
        shown[y:y + high, x:x + wide] = 0
        self.assertEqual(shown.max(), 0)

    def test_a_key_ends_it(self):
        game = self.start(40, keys={ENTER: [(20, 21)]})
        self.assertEqual((self.whole(game, "music"), self.whole(game, "menu")), (0, 1))

    def test_key_of_the_command_line(self):
        """Enter is still down from starting the program: that does not end it."""
        game = self.start(40, keys={ENTER: [(0, 12)]})
        self.assertEqual(self.whole(game, "menu"), 0)

    def test_no_film(self):
        game = self.play([], frames=12)
        self.assertEqual(self.whole(game, "menu"), 1)
