from hlconv.bsp import FormatError
from hlconv.package import read_package, write_package
from tests.fixtures import TempCase


class PackageTest(TempCase):
    def test_round_trip(self):
        p = self.tmp / "a.hlp"
        sections = {1: (0, b""), 2: (1, b"x"), 9: (5, b"hello")}
        write_package(p, sections)
        self.assertEqual(read_package(p), sections)
        data = p.read_bytes()
        self.assertEqual(data[:4], b"HLP1")
        for i in range(3):
            self.assertEqual(int.from_bytes(data[16 + 16 * i + 4:16 + 16 * i + 8], "little") % 4, 0)

    def test_failed_write(self):
        p = self.tmp / "a.hlp"
        with self.assertRaises(TypeError):
            write_package(p, {1: (1, b"ok"), 2: (1, None)})
        self.assertEqual(list(self.tmp.iterdir()), [])

    def test_damaged(self):
        p = self.tmp / "a.hlp"
        write_package(p, {1: (4, b"abcd")})
        p.write_bytes(p.read_bytes()[:-1])
        with self.assertRaises(FormatError):
            read_package(p)
