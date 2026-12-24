import struct

from hlconv.assets import STREAM_BYTES, map_assets
from hlconv.bsp import load_bsp
from hlconv.sdkscan import ALWAYS, Needs
from tests.fixtures import TempCase, make_bsp


def wav(frames, rate=11025, channels=1, bits=8):
    block = channels * bits // 8
    data = bytes(frames * block)
    fmt = struct.pack("<HHIIHH", 1, channels, rate, rate * block, block, bits)
    body = b"WAVEfmt " + struct.pack("<I", 16) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def mdl(textures=(), extra=0):
    head = bytearray(244)
    struct.pack_into("<4si", head, 0, b"IDST", 10)
    struct.pack_into("<3i", head, 180, len(textures), 244, 244 + 80 * len(textures))
    at, table, data = 244 + 80 * len(textures), b"", b""
    for w, h in textures:
        table += struct.pack("<64s4i", b"t", 0, w, h, at + len(data))
        data += bytes(w * h + 768)
    return bytes(head) + table + data + bytes(extra)


class AssetTest(TempCase):
    def run_map(self, files, needs, entities=()):
        for name, data in files.items():
            path = self.tmp / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        bsp = load_bsp(make_bsp(self.tmp / "a.bsp", entities=entities))
        return map_assets(bsp, {ALWAYS: Needs(set(), set()), **needs}, self.tmp)

    def test_wav(self):
        a = self.run_map({"sound/a.wav": wav(11025), "sound/long.wav": wav(33075)},
                         {ALWAYS: Needs(set(), {"sound/a.wav", "sound/long.wav"})})
        self.assertEqual((a.sound_bytes, a.streamed), (22050 + STREAM_BYTES, {"sound/long.wav"}))
        self.assertEqual(STREAM_BYTES, 4 * 32 * 1024)

    def test_shared_once(self):
        a = self.run_map({"models/z.mdl": mdl(extra=100)}, {"z": Needs({"models/z.mdl"}, set())},
                         [{"classname": "z"}, {"classname": "z"}])
        self.assertEqual(a.model_bytes, 344)

    def test_half_size_textures(self):
        a = self.run_map({"models/z.mdl": mdl([(64, 32)])}, {ALWAYS: Needs({"models/z.mdl"}, set())})
        self.assertEqual(a.model_bytes, 244 + 80 + 32 * 16 + 768)

    def test_texture_and_sequence_files(self):
        a = self.run_map({"models/x.mdl": mdl(), "models/xt.mdl": mdl([(16, 16)]), "models/x01.mdl": bytes(500)},
                         {ALWAYS: Needs({"models/x.mdl"}, set())})
        self.assertEqual((a.model_bytes, a.anim_bytes), (244 + 244 + 80 + 64 + 768 + 500, 500))

    def test_entity_keys(self):
        a = self.run_map({"sprites/g.spr": bytes(70), "sound/m/n.wav": wav(10)}, {},
                         [{"classname": "q", "model": "sprites/G.spr"}, {"classname": "q", "message": "m/n.wav"},
                          {"classname": "q", "model": "*3", "message": "!HG_1"}])
        self.assertEqual((a.sprite_bytes, a.sound_bytes, a.missing), (70, 20, set()))

    def test_paths_stay_in_the_install(self):
        a = self.run_map({"models/b.mdl": mdl()}, {},
                         [{"classname": "q", "model": "/models/b.mdl"}, {"classname": "q", "model": "../../x.mdl"}])
        self.assertEqual((a.model_bytes, a.missing), (244, {"../../x.mdl"}))

    def test_spawned_entities(self):
        a = self.run_map({"models/m.mdl": mdl(), "models/n.mdl": mdl(extra=6)},
                         {"m": Needs({"models/m.mdl"}, set()), "spawnobject:2": Needs({"models/n.mdl"}, set())},
                         [{"classname": "monstermaker", "monstertype": "m"},
                          {"classname": "func_breakable", "spawnobject": "2"}])
        self.assertEqual(a.model_bytes, 244 + 250)

    def test_stereo_wav(self):
        a = self.run_map({"sound/s.wav": wav(100, channels=2)}, {ALWAYS: Needs(set(), {"sound/s.wav"})})
        self.assertEqual(a.sound_bytes, 400)

    def test_missing(self):
        a = self.run_map({"sound/bad.wav": b"RIFF"}, {ALWAYS: Needs({"models/no.mdl"}, {"sound/bad.wav"})})
        self.assertEqual(a.missing, {"models/no.mdl", "sound/bad.wav"})
