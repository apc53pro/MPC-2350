"""The display, the fades and the menu in front of the running game, in finished pictures."""
import struct

import numpy as np

import picture
from tests.test_game import Game, Thing
from tests.test_play import ESCAPE, OFFICE, PlayCase, also

DAMAGE = 128 + 10          # in hud.c
DIGITS, CROSS, FLOOR = np.s_[446:466, 50:106], np.s_[442:470, 14:42], np.s_[100:300, 200:440]


class Look(picture.Shots, Game):
    def __init__(self, *args, looks=(), **options):
        super().__init__(*args, **options)
        self.looks = set(looks)

    def seen(self):
        return {n: picture.rgb(p) for n, p in self.pictures().items()}


class DisplayTest(PlayCase):
    def test_strengths(self):
        """Dim, brighter when a number changes, bright red when it is low. Marks show where harm comes from."""
        health = lambda v: lambda g: Thing(g, 1).put("health", struct.pack("<f", v))

        def harm(game):
            game.uc.mem_write(game.address("attack"), struct.pack("<4f", 1, 0.6, 0, 0))
        game = self.play(["c1a2"], kind=Look, frames=62, keys=OFFICE, looks=(29, 32, 48, 53, 56), script={30: health(60), 51: health(10), 54: harm})
        seen = game.seen()
        digits = {n: s[DIGITS] for n, s in seen.items()}
        dim, bright, later = (seen[n][CROSS][..., 1].mean() for n in (29, 32, 48))
        self.assertGreater(bright, dim + 15)
        self.assertTrue(dim < later < bright, (dim, later, bright))
        low = digits[53].reshape(-1, 3)
        r, g, b = low[low[:, 0].argmax()]
        self.assertGreater(r, 230)
        self.assertLess(g, 140)
        more = (seen[56] - seen[53])[..., 0]
        self.assertGreater(more[96:136, 256:376].max(), 80)         # ahead
        self.assertGreater(more[176:296, 416:456].max(), 40)        # right
        self.assertLess(more[336:376, 256:376].max(), 80)           # not behind

    def test_harm(self):
        """The message with its place sets the marks, and they fade within a second."""
        game = self.play(["c1a0"], "c1a0", frames=6)
        x, y, z = Thing(game, 1).vector("origin")
        at = game.address("game_log")

        def hurt(dx, dy):
            game.uc.mem_write(at, struct.pack("<2Bi3h", 0, 5, 0, int((x + dx) * 8), int((y + dy) * 8), int(z * 8)))
            game.call("hud_message", DAMAGE, at, 12)
            return game.floats("attack", 4)
        near = hurt(10, 0)
        self.assertEqual(near, (1, 1, 1, 1))
        game.uc.mem_write(game.address("attack"), bytes(16))
        sides = hurt(300, 0)
        self.assertGreater(max(sides), 0.7)
        self.assertEqual(min(sides), 0)

    def test_fade_is_gradual(self):
        """The ride starts black for 3 seconds and clears in 2."""
        image = self.play(["c0a0"], "c0a0", kind=Look, frames=56, frame_us=100000, looks=range(30, 56, 3)).seen()
        light = [image[n].mean() for n in sorted(image)]
        self.assertLess(light[0], 1)
        between = [v for v in light if 0.1 * light[-1] < v < 0.9 * light[-1]]
        self.assertGreaterEqual(len(between), 3, light)
        self.assertEqual(between, sorted(between))

    def test_menu_dims_the_game(self):
        """The game goes on being seen behind the menu, darker, and through the edges of its text."""
        seen = self.play(["c1a0"], "c1a0", kind=Look, frames=18, keys={ESCAPE: [(10, 10)]}, looks=(8, 16)).seen()
        before, after = seen[8][FLOOR].astype(float), seen[16][FLOOR].astype(float)
        self.assertGreater(before.mean(), 20)
        self.assertTrue(0.4 < after.mean() / before.mean() < 0.7, after.mean() / before.mean())
