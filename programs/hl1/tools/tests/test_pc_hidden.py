import unittest
from concurrent.futures import ThreadPoolExecutor

from tests import pc
from tests.test_pc_move import CORE, MAPS


@unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
class HiddenTest(unittest.TestCase):
    def test_picture_is_the_same(self):
        exe = pc.build_test("test_hidden", *CORE, *(f"src/render/{n}.c" for n in ("world", "records", "surfcache", "decals", "draw", "figure", "sprite")))
        with ThreadPoolExecutor(3) as pool:
            for path, result in zip(MAPS, pool.map(lambda m: pc.run(exe, m, 200), MAPS)):
                with self.subTest(path.name):
                    self.assertEqual(result, (0, ""))
