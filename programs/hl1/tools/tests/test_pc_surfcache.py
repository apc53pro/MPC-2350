import unittest

from tests import pc
from tests.test_pc_move import CORE, MAPS


@unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
class SurfaceCacheTest(unittest.TestCase):
    def check(self, case, maps=MAPS):
        exe = pc.build_test("test_surfcache", *CORE, "src/render/surfcache.c", "src/render/decals.c", "src/render/records.c")
        for path in maps:
            with self.subTest(path.name):
                self.assertEqual(pc.run(exe, case, path), (0, ""))

    def test_bake(self):
        self.check("bake", MAPS[:1])

    def test_gpu_rules(self):
        self.check("rules")

    def test_reuse(self):
        self.check("reuse")

    def test_light_switch(self):
        self.check("light")

    def test_changes_in_place(self):
        self.check("changes")

    def test_flicker(self):
        self.check("flicker")

    def test_budget(self):
        self.check("budget")

    def test_overlap(self):
        self.check("overlap")

    def test_eviction(self):
        self.check("eviction")
