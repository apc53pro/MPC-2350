import unittest

from tests import pc
from tests.test_pc_move import CORE, MAPS
from tests.test_pc_package import make_package
from tests.fixtures import TempCase


class WorldTest(TempCase):
    def check(self, case, path):
        exe = pc.build_test("test_world", *CORE, "src/render/world.c")
        self.assertEqual(pc.run(exe, case, path), (0, ""))

    def test_square(self):
        for case in ("square", "behind", "back-face", "near-clip", "turned", "box"):
            with self.subTest(case):
                self.check(case, make_package(self.tmp))

    @unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
    def test_nothing_missing(self):
        for path in MAPS:
            with self.subTest(path.name):
                self.check("nothing-missing", path)
