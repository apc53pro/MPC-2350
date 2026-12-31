import unittest

from tests import pc


class RecordTest(unittest.TestCase):
    def check(self, case):
        exe = pc.build_test("test_records", "src/render/records.c", flags=("-Wno-unused",))
        self.assertEqual(pc.run(exe, case), (0, ""))

    def test_record_bytes_match_sdk(self):
        self.check("same-bytes")

    def test_blended_records(self):
        self.check("blended")

    def test_tiles(self):
        self.check("tiles")

    def test_polygon(self):
        self.check("polygon")

    def test_full(self):
        self.check("full")
