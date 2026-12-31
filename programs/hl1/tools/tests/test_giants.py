"""How much detail a model gets follows its size on the screen, not only its distance."""
import unittest

import numpy as np

import picture
from tests import test_game
from tests.test_game import GameCase


class Shot(picture.Shots, test_game.Game):
    looks = (10,)


class GiantTest(GameCase):
    def test_nihilanth_has_its_texture(self):
        """The last boss fills the screen from 580 units away, where a person is 40 pixels tall and drawn without a texture."""
        plain, test_game.Game = test_game.Game, Shot
        try:
            game = self.start("c4a3", frames=12, frame_us=60000, script={3: lambda g: g.put_player((436, -376, 60), 139, fly=True)})
        finally:
            test_game.Game = plain
        head = game.pictures()[10][100:220, 180:300]
        self.assertGreater(len(np.unique(head)), 20, "its head has one color for each triangle")


if __name__ == "__main__":
    unittest.main()
