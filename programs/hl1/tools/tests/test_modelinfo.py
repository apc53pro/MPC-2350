import os
import struct
import unittest
from pathlib import Path

from hlconv.bsp import FormatError
from hlconv.modelinfo import EVENT, HEADER, SEQUENCE, model_info


def make_model():
    """One sequence with two events, one controller, 2x2 transitions, and a mesh area that must go."""
    data = bytearray(HEADER)
    data[:8] = struct.pack("<4si", b"IDST", 10)
    data[76:88] = struct.pack("<3f", 1, 2, 28)
    data += b"mesh" * 100
    struct.pack_into("<2i", data, 140, 5, 244)          # bones
    struct.pack_into("<2i", data, 148, 1, len(data))
    data += bytes(range(24))
    events = len(data)
    data += b"".join(struct.pack("<3i64s", i, 1000 + i, 0, b"sound") for i in range(2))
    struct.pack_into("<2i", data, 164, 1, len(data))
    sequence = bytearray(SEQUENCE)
    sequence[:5] = b"walk\0"
    struct.pack_into("<f", sequence, 32, 30)
    struct.pack_into("<3i", sequence, 48, 2, events, 31)
    data += sequence
    struct.pack_into("<2i", data, 156, 2, len(data))
    data += struct.pack("<2i6f", 3, 1, *range(6)) * 2       # hit boxes
    struct.pack_into("<2i", data, 236, 2, len(data))
    return bytes(data + b"\1\2\3\4")


def tables(data):
    """What the game code can reach."""
    get = lambda at: struct.unpack_from("<i", data, at)[0]
    out = {"eye": data[76:88]}
    for name, at, size in (("controllers", 148, 24), ("parts", 204, 76), ("attachments", 212, 88), ("boxes", 156, 32)):
        out[name] = data[get(at + 4):][:get(at) * size]
    out["transitions"] = data[get(240):][:get(236) ** 2]
    out["sequences"] = []
    for i in range(get(164)):
        s = data[get(168) + i * SEQUENCE:][:SEQUENCE]
        n, at = struct.unpack_from("<2i", s, 48)
        out["sequences"].append((s[:52], s[56:60], s[68:124], s[128:], data[at:at + n * EVENT] if n else b""))
    return out


class ModelInfoTest(unittest.TestCase):
    def test_tables_survive(self):
        source = make_model()
        info = model_info(source)
        self.assertEqual(tables(info), tables(source))
        self.assertNotIn(b"mesh", info)
        self.assertEqual(struct.unpack_from("<i", info, 140)[0], 0)
        self.assertEqual(struct.unpack_from("<i", info, 72)[0], len(info))

    def test_bad_files(self):
        source = make_model()
        for bad in (b"", b"IDSQ" + source[4:], source[:-300]):
            with self.assertRaises(FormatError):
                model_info(bad)

    @unittest.skipUnless(os.environ.get("HL_VALVE"), "HL_VALVE is not set")
    def test_real(self):
        for path in sorted((Path(os.environ["HL_VALVE"]) / "models").glob("*.mdl")):
            data = path.read_bytes()
            if data[:8] == struct.pack("<4si", b"IDST", 10) and struct.unpack_from("<i", data, 164)[0]:
                with self.subTest(path.name):
                    self.assertEqual(tables(model_info(data)), tables(data))


if __name__ == "__main__":
    unittest.main()
