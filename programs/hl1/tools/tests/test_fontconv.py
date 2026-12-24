"""The game's fonts and menu pictures, from the installed game."""
import struct
import sys
import unittest

import numpy as np

from build_hl1 import INSTALL
from hlconv.fontconv import ENTRIES, FONTS, build_fonts, loading_picture, menu_pictures, words


@unittest.skipUnless(INSTALL.exists() and sys.platform == "win32", "needs the game and Windows")
class FontTest(unittest.TestCase):
    def test_letters(self):
        data = build_fonts(INSTALL)
        magic, count, width, height = struct.unpack_from("<4s3I", data)
        self.assertEqual((magic, count, width), (b"HLFN", len(FONTS), 512))
        table = 16 + count * (4 + 95 * 16)
        self.assertEqual(len(data), table + width // 2 * height)
        packed = np.frombuffer(data, np.uint8, offset=table).reshape(height, -1)
        sheet = np.stack([packed & 15, packed >> 4], -1).reshape(height, width)
        for font in range(count):
            at = 16 + font * (4 + 95 * 16)
            line, = struct.unpack_from("<h", data, at)
            self.assertTrue(10 < line < 32)
            for c in range(95):
                x, y, w, h, left, top, advance, _ = struct.unpack_from("<8h", data, at + 4 + 16 * c)
                self.assertTrue(0 < w <= 32 and 0 < h <= 32 and x + w <= width and y + h <= height and advance > 0)
                self.assertTrue(0 <= top and top + h <= line, (font, chr(32 + c)))
                if c:           # cropped: something at each edge
                    part = sheet[y:y + h, x:x + w] > 0
                    self.assertTrue(part[0].any() and part[-1].any() and part[:, 0].any() and part[:, -1].any(), (font, chr(32 + c)))

    def test_pictures(self):
        names = [name for name, _, _ in menu_pictures(INSTALL)]
        self.assertEqual(len(names), len(set(names)))
        self.assertLessEqual({f"glow_{i}" for i in range(len(ENTRIES))} | {"pointer"}, set(names))
        self.assertEqual(len(loading_picture(INSTALL)), 512 + 64000)

    def test_menu_words(self):
        """The words written in src/menu.c are the game's."""
        from build_hl1 import SRC
        source, text = (SRC / "menu.c").read_text(), words(INSTALL)
        for name in [*("GameMenu_" + e for e in ENTRIES), "NewGame", "Difficulty", "TrainingRoom", "PlayGame", "Cancel", "Easy", "Medium",
                     "Hard", "LoadGameHelp", "SaveGameHelp", "ReverseMouse", "ReverseMouseLabel", "MouseSensitivity", "SoundEffectVolume",
                     "QuitConfirmationText", "ElapsedTime", "SaveGame_NewSavedGame", "MainMenu_Hint_NewGame", "MainMenu_Hint_LoadGame",
                     "MainMenu_Hint_Configuration", "MainMenu_Hint_QuitGame"]:
            self.assertIn(f'"{text["GameUI_" + name]}"', source, name)


if __name__ == "__main__":
    unittest.main()
