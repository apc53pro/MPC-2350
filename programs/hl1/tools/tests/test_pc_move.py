import unittest

from tests import pc

CORE = ("src/core/arena.c", "src/core/assets.c", "src/core/package.c", "src/core/text_scan.c", "src/core/brushes.c", "src/core/trace.c")
MOVE = ("src/core/move.c", "src/core/valve_pm.c", "src/core/valve_math.c")
XASH = [f"-I{pc.ROOT}/vendor/xash3d-fwgs/{d}" for d in
        ("common", "engine", "engine/common", "engine/server", "engine/client", "filesystem", "pm_shared", "public",
         "3rdparty/library_suffix/include")]
VALVE = [f for d in ("pm_shared", "common", "engine", "public", "dlls")
         for f in ("-isystem", f"{pc.ROOT}/vendor/halflife/{d}")]
MAPS = [pc.ROOT / f"data/maps/{m}.hlp" for m in ("c1a0", "c2a5", "c5a1")]


@unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
class MoveTest(unittest.TestCase):
    def test_trace_matches_xash(self):
        exe = pc.build_test("test_trace", *CORE, "tests/pc/xash_reference.c",
                            flags=("-w", "-DENGINE_DLL", "-DXASH_DEDICATED=1", *XASH))
        for path in MAPS:
            with self.subTest(path.name):
                code, output = pc.run(exe, path, 20000)
                self.assertEqual(code, 0, output)

    def move(self, case, maps=MAPS):
        exe = pc.build_test("test_move", *CORE, *MOVE, "tests/pc/static_player.c", flags=VALVE)
        for path in maps:
            with self.subTest(path.name):
                self.assertEqual(pc.run(exe, case, path), (0, ""))

    def test_falls_stands_and_walks(self):
        self.move("stand", MAPS[:2])

    def test_jump(self):
        self.move("jump", MAPS[:2])

    def test_crouch(self):
        self.move("crouch", MAPS[:2])

    def test_long_frame(self):
        self.move("long-frame", MAPS[:2])

    def test_start_in_wall(self):
        self.move("in-wall")

    def test_player_trace(self):
        self.move("trace")

    def test_fly(self):
        self.move("fly", MAPS[:2])
