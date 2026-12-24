import contextlib
import io
import subprocess
import sys
from pathlib import Path

from hlconv.cli import main
from hlconv.package import read_package
from hlconv.report import MapSizes, render
from tests.fixtures import TempCase, make_bsp, make_wad, miptex


class CliTest(TempCase):
    def setUp(self):
        super().setUp()
        self.tmp = self.tmp / "Half-Life"
        self.valve, self.out, self.sdk = self.tmp / "valve", self.tmp.parent / "out", self.tmp.parent / "sdk"
        (self.valve / "maps").mkdir(parents=True)
        self.sdk.mkdir()
        (self.sdk / "w.cpp").write_text('void W_Precache(void) { PRECACHE_SOUND("no.wav"); }')
        for wad in ("halflife", "liquids", "xeno", "decals"):
            make_wad(self.valve / f"{wad}.wad", {"WALL": miptex("WALL", 64, 32)})
        self.map = make_bsp(self.valve / "maps/c1a0.bsp")

    def run_cli(self, *extra, out=None):
        self.stderr = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(self.stderr):
            return main(["--valve", str(self.valve), "--sdk", str(self.sdk), "--out", str(out or self.out), *extra])

    def test_one_map(self):
        self.assertEqual(self.run_cli(), 0)
        self.assertEqual(len(read_package(self.out / "maps/c1a0.hlp")), 15)
        report = (self.out / "report.md").read_text()
        self.assertEqual(report.count("| c1a0 |"), 1)
        self.assertIn("sound/no.wav", report)

    def test_as_a_program(self):
        make_bsp(self.valve / "maps/c1a1.bsp")
        run = subprocess.run([sys.executable, "-m", "hlconv", "--valve", self.valve, "--sdk", self.sdk, "--out", self.out],
                             cwd=Path(__file__).resolve().parents[1], capture_output=True, text=True)
        self.assertEqual((run.returncode, run.stderr.strip()), (0, ""))
        self.assertEqual(len(list((self.out / "maps").iterdir())), 2)

    def test_bad_map_continues(self):
        bad = make_bsp(self.valve / "maps/c1a1.bsp")
        bad.write_bytes(bad.read_bytes()[:-40])
        self.assertEqual(self.run_cli(), 1)
        self.assertEqual([p.name for p in (self.out / "maps").iterdir()], ["c1a0.hlp"])
        self.assertIn("c1a1", self.stderr.getvalue())
        self.assertIn("c1a1", (self.out / "report.md").read_text())

    def test_stale_package_removed(self):
        self.run_cli()
        self.map.write_bytes(self.map.read_bytes()[:-40])
        self.assertEqual(self.run_cli(), 1)
        self.assertEqual(list((self.out / "maps").iterdir()), [])

    def test_refuses_install(self):
        for out in (self.valve, self.valve / "new/deep", self.tmp / "valve_hd", self.tmp):
            self.assertEqual(self.run_cli(out=out), 2)
        self.assertEqual(sorted(p.name for p in self.valve.iterdir() if p.is_dir()), ["maps"])

    def test_bad_arguments(self):
        self.assertEqual(self.run_cli("--map", "nope"), 2)
        self.assertFalse(self.out.exists())

    def test_over_budget(self):
        kb = 1024
        text = render([MapSizes("big", 3000 * kb, 400 * kb, 100 * kb, 1600 * kb, 0, 0, 100 * kb),
                       MapSizes("ok", 100 * kb, 0, 0, 0, 0, 0, 0)], [], [])
        self.assertIn("| big | 3,000 | 400 | 100 | 1,600 | 0 | 0 | 100 | 5,200 | map data, models |", text)
        self.assertLess(text.index("| big |"), text.index("| ok |"))
