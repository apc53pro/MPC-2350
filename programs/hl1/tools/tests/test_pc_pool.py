import unittest

from tests import pc


class PoolTest(unittest.TestCase):
    def test_pool(self):
        code, output = pc.run(pc.build_test("test_pool", "src/core/pool.c"))
        self.assertEqual((code, output), (0, ""))
