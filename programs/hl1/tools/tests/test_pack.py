import struct
import unittest

from hlconv.pack import build_pack


def find(pack, name):
    """The same search as src/core/assets.c."""
    count, = struct.unpack_from("<I", pack, 4)
    low, high = 0, count - 1
    while low <= high:
        middle = (low + high) // 2
        text, at, size = struct.unpack_from("<3I", pack, 8 + 12 * middle)
        found = pack[text:pack.index(b"\0", text)].decode()
        if found == name.lower():
            return at, pack[at:at + size]
        low, high = (low, middle - 1) if name.lower() < found else (middle + 1, high)
    return None


class PackTest(unittest.TestCase):
    FILES = {"models/B.hlm": b"12345", "skill.cfg": b"x", "models/a.hls": b"", "titles.txt": b"T" * 9}

    def test_every_file_is_found_aligned_and_ended(self):
        pack = build_pack(self.FILES)
        for name, data in self.FILES.items():
            at, found = find(pack, name.upper())
            self.assertEqual(found, data)
            self.assertEqual(at % 8, 0)
            self.assertEqual(pack[at + len(data)], 0)

    def test_unknown_name(self):
        self.assertIsNone(find(build_pack(self.FILES), "models/c.hlm"))
