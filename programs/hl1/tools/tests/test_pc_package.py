import struct

from hlconv import mapconv as mc
from hlconv.bsp import load_bsp
from hlconv.package import read_package, write_package
from hlconv.textures import WadSet, load_textures
from tests import pc
from tests.fixtures import TempCase, make_bsp, make_wad, miptex

MISSING, DAMAGED, VERSION, MEMORY = 11, 12, 13, 14
CORE = ("src/core/arena.c", "src/core/package.c", "src/core/text_scan.c")


def make_package(folder, **options):
    """The synthetic one-square map as a package."""
    bsp = load_bsp(make_bsp(folder / "a.bsp", **options))
    wad = make_wad(folder / "w.wad", {"WALL": miptex("WALL", 64, 32, [(255, 255, 255)] * 256)})
    write_package(folder / "a.hlp", mc.convert_map(bsp, load_textures(bsp, WadSet([wad]))[0]))
    return folder / "a.hlp"


class PackageLoadTest(TempCase):
    def setUp(self):
        super().setUp()
        self.exe = pc.build_test("test_package", *CORE)
        self.path = make_package(self.tmp)

    def load(self, case="bad", *args):
        code, output = pc.run(self.exe, case, self.path, *args)
        self.assertEqual(output, "")
        return code

    def patch(self, at, value):
        data = bytearray(self.path.read_bytes())
        struct.pack_into("<I", data, at, value)
        self.path.write_bytes(data)

    def test_good(self):
        counts = [count for _, (count, _) in sorted(read_package(self.path).items())]
        self.assertEqual(len(counts), 15)
        self.assertEqual(self.load("good", *counts), 0)

    def test_missing(self):
        self.path.unlink()
        self.assertEqual(self.load(), MISSING)

    def test_truncated(self):
        self.path.write_bytes(self.path.read_bytes()[:-1])
        self.assertEqual(self.load(), DAMAGED)

    def test_empty(self):
        self.path.write_bytes(b"")
        self.assertEqual(self.load(), DAMAGED)

    def test_other_version(self):
        self.patch(4, 2)
        self.assertEqual(self.load(), VERSION)

    def test_section_outside_file(self):
        self.patch(16 + 4, 0x7FFFFFF0)
        self.assertEqual(self.load(), DAMAGED)

    def test_wrong_count(self):
        self.patch(16 + 12, 99)
        self.assertEqual(self.load(), DAMAGED)

    def test_no_memory(self):
        self.assertEqual(self.load("small-arena"), MEMORY)

    def test_converted_maps(self):
        maps = sorted((pc.ROOT / "data/maps").glob("*.hlp"))
        if not maps:
            self.skipTest("no converted maps in data/maps")
        for path in maps:
            with self.subTest(path.name):
                self.assertEqual(pc.run(self.exe, "good", path), (0, ""))
