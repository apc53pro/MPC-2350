import unittest

from tests import pc


class RuntimeTest(unittest.TestCase):
    def test_library_functions(self):
        exe = pc.build_test("test_runtime", "src/platform/divide.c", flags=("-fno-builtin",))
        self.assertEqual(pc.run(exe), (0, ""))

    def test_text_functions(self):
        exe = pc.build_test("test_format", "tests/pc/format_renamed.c", flags=("-fno-builtin", "-w", "-D__USE_MINGW_ANSI_STDIO=1"))
        self.assertEqual(pc.run(exe), (0, ""))
