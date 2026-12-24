import numpy as np

from hlconv import mapconv as mc
from hlconv.bsp import MODEL, FormatError, campaign_maps, load_bsp
from hlconv.textures import WadSet, load_textures
from tests.fixtures import VALVE, TempCase, make_bsp, make_wad, miptex, needs_game


class MapTest(TempCase):
    def convert(self, texture="WALL", **options):
        bsp = load_bsp(make_bsp(self.tmp / "a.bsp", texture=texture, **options))
        wad = make_wad(self.tmp / "w.wad", {texture: miptex(texture, 64, 32, [(255, 255, 255)] * 256)})
        return bsp, mc.convert_map(bsp, load_textures(bsp, WadSet([wad]))[0])

    def face(self, sections):
        return np.frombuffer(sections[mc.FACES][1], mc.FACE)[0]

    def test_record_sizes(self):
        self.assertEqual((mc.FACE.itemsize, mc.TEXTURE.itemsize), (32, 32))

    def test_square_face(self):
        bsp, s = self.convert()
        f = self.face(s)
        self.assertEqual((f["light_w"], f["light_h"], f["nverts"], f["light_ofs"], f["flags"]), (5, 5, 4, 0, 0))
        self.assertEqual(np.frombuffer(s[mc.FACE_VERTS][1], "<u2").tolist(), bsp.face_verts(0).tolist())
        self.assertEqual(s[mc.LIGHT][0], 36)
        self.assertEqual(int(f["average_rgb565"]), (100 >> 3) << 11 | (150 >> 2) << 5 | 200 >> 3)

    def test_negative_light_min(self):
        _, s = self.convert(offset=-24.0)
        f = self.face(s)
        self.assertEqual((f["light_min"].tolist(), f["light_w"]), ([-2, 0], 6))

    def test_no_light(self):
        for options in ({"light": False}, {"special": True}):
            with self.subTest(options):
                self.assertEqual(self.face(self.convert(**options)[1])["light_ofs"], 0xFFFFFFFF)

    def test_model_without_clip_hull(self):
        bsp = load_bsp(make_bsp(self.tmp / "a.bsp"))
        bsp.models = bsp.models.copy()
        bsp.models["head_nodes"] = [[0, len(bsp.clipnodes), 0, 0]]      # one past the end
        s = mc.convert_map(bsp, load_textures(bsp, WadSet([]))[0])
        self.assertEqual(np.frombuffer(s[mc.SUBMODELS][1], MODEL)["head_nodes"].tolist(), [[0, -1, 0, 0]])

    def test_light_past_end(self):
        with self.assertRaises(FormatError):
            bsp = load_bsp(make_bsp(self.tmp / "b.bsp"))
            bsp.light = bsp.light[:30]
            mc.convert_map(bsp, load_textures(bsp, WadSet([]))[0])

    def test_flags(self):
        for name, flag in (("sky", 1), ("!water", 2), ("WATER3", 2), ("*lava", 2), ("laser1", 2), ("aaatrigger", 4), ("CLIP", 4), ("{fence", 8)):
            with self.subTest(name):
                self.assertEqual(self.face(self.convert(texture=name)[1])["flags"], flag)

    def test_texture_section(self):
        _, s = self.convert()
        t = np.frombuffer(s[mc.TEXTURES][1], mc.TEXTURE)[0]
        self.assertEqual((t["name"], t["width"], t["height"], t["first_mip"], t["mip_count"]),
                         (b"WALL", 64, 32, 1, 3))
        data = s[mc.TEXTURE_DATA][1]
        self.assertEqual(data[t["data_ofs"]:t["data_ofs"] + 512], b"\x02" * 512)
        self.assertEqual(data[t["palette_ofs"]:t["palette_ofs"] + 2], b"\xff\xff")

    @needs_game
    def test_real_matches_source(self):
        wads = WadSet.for_game(VALVE)
        for path in campaign_maps(VALVE):
            bsp = load_bsp(path)
            s = mc.convert_map(bsp, load_textures(bsp, wads)[0])
            faces = np.frombuffer(s[mc.FACES][1], mc.FACE)
            index = np.frombuffer(s[mc.FACE_VERTS][1], "<u2")
            with self.subTest(path.stem):
                for i, f in enumerate(faces):
                    first = int(f["first_vert"])
                    if index[first:first + int(f["nverts"])].tolist() != bsp.face_verts(i).tolist():
                        self.fail(f"face {i} vertices differ")
                for name in ("plane", "side", "texinfo", "styles"):
                    self.assertTrue((faces[name] == bsp.faces[name]).all(), name)
                self.assertEqual(s[mc.VERTS][1], bsp.verts.tobytes())
                lit = faces[faces["light_ofs"] != 0xFFFFFFFF]
                used = (lit["styles"] != 255).sum(1)
                size = lit["light_w"].astype(int) * lit["light_h"] * used
                starts = lit["light_ofs"].astype(np.int64)
                self.assertLessEqual(int((starts + size).max()), s[mc.LIGHT][0])
                # Lightmaps are packed back to back, so a wrong size would overlap the next one.
                order = np.argsort(starts, kind="stable")
                self.assertTrue((starts[order][:-1] + size[order][:-1] <= starts[order][1:]).all(), "overlap")
