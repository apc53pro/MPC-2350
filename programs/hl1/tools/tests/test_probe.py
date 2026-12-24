from pathlib import Path

from build_narm import build
from narm_emu import Emu
from tests.fixtures import TempCase

SRC = Path(__file__).resolve().parents[2] / "src"


class ProbeTest(TempCase):
    def run_probe(self):
        out = self.tmp / "probe.narm"
        build([SRC / "probe.c", SRC / "platform/plat_narm.c", SRC / "render/text.c"], out, name="hlprobe")
        emu = Emu(out.read_bytes(), root=self.tmp, keys={0x29: [(2, 99)]})
        self.assertEqual(emu.run(), 0)
        return (self.tmp / "hl/probe.txt").read_text().splitlines()

    def test_probe(self):
        (self.tmp / "hl/maps").mkdir(parents=True)
        (self.tmp / "hl/maps/c1a0.hlp").write_bytes(bytes(300_000))
        lines = self.run_probe()
        self.assertEqual(len(lines), 7)
        for line in lines:
            self.assertRegex(line, r"^.+: \d+ us, worst \d+$")

    def test_no_map(self):
        (self.tmp / "hl").mkdir()
        lines = self.run_probe()
        self.assertEqual([line.endswith(": failed") for line in lines], [True] * 3 + [False] * 4)
