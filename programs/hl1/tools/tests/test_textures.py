from hlconv.bsp import campaign_maps, load_bsp
from hlconv.textures import WadSet, load_textures
from tests.fixtures import VALVE, TempCase, make_bsp, make_wad, miptex, needs_game

RGB = [(255, 0, 0), (0, 255, 0), (0, 0, 255)]


class TextureTest(TempCase):
    def load(self, wad, first_mip=1, **options):
        bsp = load_bsp(make_bsp(self.tmp / "a.bsp", **options))
        return load_textures(bsp, WadSet([make_wad(self.tmp / "w.wad", wad)]), first_mip)

    def test_rgb565(self):
        (t,), warnings = self.load({"WALL": miptex("WALL", 64, 32, RGB)})
        self.assertEqual([int(c) for c in t.palette[:3]], [0xF800, 0x07E0, 0x001F])
        self.assertEqual((len(t.palette), warnings), (256, []))

    def test_first_mip(self):
        (t,), _ = self.load({"WALL": miptex("WALL", 64, 32)})
        self.assertEqual([len(m) for m in t.mips], [512, 128, 32])
        self.assertEqual((t.width, t.height, t.first_mip, t.mips[0][0]), (64, 32, 1, 2))
        (t,), _ = self.load({"WALL": miptex("WALL", 64, 32)}, first_mip=0)
        self.assertEqual([len(m) for m in t.mips], [2048, 512, 128, 32])

    def test_wad_name_case(self):
        (t,), warnings = self.load({"WALL": miptex("WALL", 64, 32)}, texture="wall")
        self.assertEqual((t.name, warnings), ("wall", []))

    def test_embedded_wins(self):
        (t,), _ = self.load({"WALL": miptex("WALL", 64, 32, fill=40)}, embedded=True)
        self.assertEqual(t.mips[0][0], 6)

    def test_masked_index_kept(self):
        (t,), _ = self.load({"{F": miptex("{F", 64, 32, fill=254)}, texture="{F")
        self.assertEqual(t.mips[0][0], 255)

    def test_missing(self):
        (t,), warnings = self.load({})
        self.assertEqual((t.width, t.height), (16, 16))
        self.assertEqual(len(warnings), 1)
        self.assertIn("a:", warnings[0])
        self.assertIn("WALL", warnings[0])

    @needs_game
    def test_real(self):
        wads = WadSet.for_game(VALVE)
        for path in campaign_maps(VALVE):
            self.assertEqual(load_textures(load_bsp(path), wads)[1], [])
