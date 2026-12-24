from hlconv.bsp import LUMPS, FormatError, campaign_maps, load_bsp
from tests.fixtures import VALVE, TempCase, make_bsp, needs_game


class BspTest(TempCase):
    def test_square(self):
        b = load_bsp(make_bsp(self.tmp / "a.bsp"))
        self.assertEqual(b.name, "a")
        self.assertEqual(len(b.faces), 1)
        self.assertEqual(b.verts[b.face_verts(0)].tolist(), [[0, 0, 0], [64, 0, 0], [64, 64, 0], [0, 64, 0]])

    def test_entities(self):
        b = load_bsp(make_bsp(self.tmp / "a.bsp", entities=[{"classname": "x", "message": "a {b} c"}]))
        self.assertEqual(b.entities, [{"classname": "worldspawn"}, {"classname": "x", "message": "a {b} c"}])

    def test_bad_version(self):
        with self.assertRaisesRegex(FormatError, "a.bsp"):
            load_bsp(make_bsp(self.tmp / "a.bsp", version=29))

    def test_truncated(self):
        p = make_bsp(self.tmp / "a.bsp")
        data = p.read_bytes()
        for size in (0, 3, 50, len(data) - 40):
            p.write_bytes(data[:size])
            with self.subTest(size=size), self.assertRaisesRegex(FormatError, "a.bsp"):
                load_bsp(p)

    def test_damaged_references(self):
        good = load_bsp(make_bsp(self.tmp / "a.bsp"))
        for lump, field, value in (("nodes", "plane", 9), ("nodes", "children", 5), ("nodes", "children", -9),
                                   ("clipnodes", "plane", 9), ("clipnodes", "children", 7), ("leafs", "num_marks", 9),
                                   ("leafs", "vis_ofs", 99), ("models", "num_faces", 9), ("models", "head_nodes", 9),
                                   ("nodes", "num_faces", 9), ("texinfo", "vecs", float("nan"))):
            path = make_bsp(self.tmp / "b.bsp")
            data = bytearray(path.read_bytes())
            table = getattr(good, lump).copy()
            table[field][-1] = value
            at = int.from_bytes(data[4 + 8 * LUMPS.index(lump):][:4], "little")
            data[at:at + table.nbytes] = table.tobytes()
            path.write_bytes(data)
            with self.subTest(lump=lump, field=field, value=value), self.assertRaises(FormatError):
                load_bsp(path)

    def test_model_without_clip_hull(self):
        path = make_bsp(self.tmp / "a.bsp")
        data = bytearray(path.read_bytes())
        data[-24:-20] = (1).to_bytes(4, "little")      # head node of hull 1; there is one clipnode
        path.write_bytes(data)
        self.assertEqual(load_bsp(path).models["head_nodes"].tolist(), [[0, 1, 0, 0]])

    @needs_game
    def test_all_campaign_maps(self):
        self.assertEqual(len([load_bsp(p) for p in campaign_maps(VALVE)]), 103)
