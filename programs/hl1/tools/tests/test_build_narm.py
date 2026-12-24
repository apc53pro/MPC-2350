import build_hl1
import build_narm
from build_narm import BuildError, build
from narm_emu import Emu
from tests.fixtures import TempCase


class BuildTest(TempCase):
    def compile(self, code, **options):
        source = self.tmp / "p.c"
        source.write_text('#define HL_HOT __attribute__((section(".hot"), noinline))\n' + code)
        self.info = build([source], self.tmp / "p.narm", name="test", **options)
        return (self.tmp / "p.narm").read_bytes()

    def test_pointer_table(self):
        image = self.compile('''
            static int two(void) { return 2; }  static int five(void) { return 5; }
            int (*const calls[])(void) = { two, five };
            const char *const names[] = { "abc", "de", "f" };
            const char *volatile *moving = (const char *volatile *)names;
            volatile int pick = 1;
            int main(void) { return calls[pick]() * 100 + names[pick][1] + moving[2][0]; }''')
        for text, data in ((0x100000, 0x2000000), (0x240000, 0x2A00000)):
            self.assertEqual(Emu(image, text=text, data=data).run(), 500 + ord("e") + ord("f"))

    def test_float(self):
        image = self.compile('volatile float a = 1.5f, b = 4.0f; int main(void) { return (int)(a * b); }')
        self.assertEqual(Emu(image).run(), 6)

    def test_library_calls(self):
        image = self.compile('''struct S { int v[40]; }; struct S a, b; volatile long long n = 1000000000000ll, d = 7;
            int main(void) { a.v[39] = 3; b = a; return (int)(n / d % 1000) + b.v[39]; }''')
        self.assertEqual(Emu(image).run(), 1000000000000 // 7 % 1000 + 3)

    def test_hot_call(self):
        image = self.compile('''int cold(int); HL_HOT int hot(int x) { return cold(x) * 2; }
            __attribute__((noinline)) int cold(int x) { return x + 1; }
            int main(void) { return hot(20); }''')
        self.assertGreater(self.info.sram, 0)
        self.assertEqual(Emu(image).run(), 42)

    def test_too_big_to_install(self):
        """The firmware builds the flash block in its PSRAM arena, so a pack over that size gives its error -17."""
        header = (build_narm.FIRMWARE / "native_runtime.h").read_text("utf-8")
        self.assertIn("NARM_PSRAM_ARENA_BYTES = 8u * 1024u * 1024u - 64u * 1024u;", header)
        self.assertEqual(build_narm.ARENA_BYTES, 8 * 1024 * 1024 - 64 * 1024)
        build_narm.check_room(build_narm.INSTALL_BYTES, build_narm.INSTALL_BYTES)
        with self.assertRaisesRegex(BuildError, "flash block"):
            build_narm.check_room(9_310_016, 0)         # the build of 2026-12-23 that did not start
        with self.assertRaisesRegex(BuildError, "memory"):
            build_narm.check_room(0, build_narm.INSTALL_BYTES + 1)

    def test_direct_hot_branch(self):
        with self.assertRaisesRegex(BuildError, "hot"):
            self.compile('''HL_HOT int hot(void) { return 1; }
                int main(void) { int r; __asm__("bl hot\\n mov %0, r0" : "=r"(r) :: "r0", "lr"); return r; }''')

    def test_large_bss(self):
        image = self.compile("char big[7 << 20]; int main(void) { big[sizeof big - 1] = 9; return big[sizeof big - 1]; }")
        self.assertGreaterEqual(self.info.bss, 7 << 20)
        self.assertEqual(Emu(image).run(), 9)

    def test_symbols(self):
        image = self.compile("int answer = 41; int main(void) { return ++answer; }")
        emu = Emu(image, symbols=self.info.symbols)
        emu.run()
        self.assertEqual(int.from_bytes(emu.uc.mem_read(emu.address("answer"), 4), "little"), 42)

    def test_cpp(self):
        source = self.tmp / "p.cpp"
        source.write_text("""
            struct Shape { int n; Shape(int v) : n(v) {} virtual int area() { return n; } };
            struct Square : Shape { Square(int v) : Shape(v) {} int area() override { return n * n; } };
            Square seven(7); Shape three(3);
            Shape *volatile shapes[] = { &seven, &three };
            struct Member { int (Shape::*call)(); } table[] = { { &Shape::area } };
            extern "C" void run_constructors(void);
            int main() { run_constructors(); return shapes[0]->area() * 10 + (shapes[1]->*table[0].call)(); }""")
        info = build([source], self.tmp / "p.narm", name="test")
        self.assertEqual(Emu((self.tmp / "p.narm").read_bytes(), symbols=info.symbols).run(), 493)

    def test_game_classes(self):
        """Every class Valve's sources declare is in the table, except those switched off with #if."""
        names = build_hl1.GAME.class_names()
        self.assertGreater(len(names), 240)
        info = build_hl1.build_walk(self.tmp / "hl1.narm")
        missing = [n for n in names if n not in info.symbols]
        self.assertEqual(missing, ["my_monster", "trip_beam"])        # inside #if 0 and #if _DEBUG
        self.assertLess(info.relocations, 65536)
