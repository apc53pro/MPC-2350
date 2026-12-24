import unittest
from concurrent.futures import ThreadPoolExecutor

from tests import pc
from tests.test_pc_move import CORE, MAPS


@unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
class GrazingTest(unittest.TestCase):
    def test_edge_on_surfaces_stay_in_gpu_range(self):
        exe = pc.build_test("test_grazing", *CORE, *(f"src/render/{n}.c" for n in ("world", "records", "surfcache", "decals", "draw", "figure", "sprite")))
        with ThreadPoolExecutor(3) as pool:
            for path, result in zip(MAPS, pool.map(lambda m: pc.run(exe, m, 4000), MAPS)):
                with self.subTest(path.name):
                    self.assertEqual(result, (0, ""))
