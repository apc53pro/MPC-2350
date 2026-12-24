"""Where hl1.narm waits for PSRAM, at positions logged on the board: python cachebench.py [log lines, e.g. 3 5 31]

Models the RP2350's 16 KB, 2-way, 8-byte-line cache over PSRAM and flash. Miss costs are fitted to
data/board/probe.txt (10,000 random reads in 3.9 ms), so this is a guide, not a clock.
"""
import collections
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from build_hl1 import MAPS, build_walk, copy_card_files
from narm_emu import DATA, Emu      # also makes unicorn importable
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE

ROOT = Path(__file__).resolve().parents[1]
LOG = ROOT / "data/board/walk.txt"
READ_MISS, WRITE_BACK, FLASH_MISS, CPI, MHZ = 146, 90, 80, 1.25, 375
SETTLE = 6


class CacheEmu(Emu):
    def __init__(self, *args, spot, corner, **options):
        super().__init__(*args, frames=2 + SETTLE, **options)
        self.spot, self.corner, self.on = spot, corner, False
        self.lines = [[-1, -1] for _ in range(1024)]        # most recent first; line << 1 | dirty
        self.by_function, self.by_data = collections.Counter(), collections.Counter()
        self.here, self.fetches = "?", {}
        self.in_game, self.game, self.game_data = False, collections.Counter(), collections.Counter()   # cycles by function

    def _setup(self):
        super()._setup()
        self.data_symbols = sorted((self.loaded.placement[s] + o, n) for n, (s, o) in self.symbols if s == 6)

    def watch(self):
        """Only from here on: with this hook, Unicorn goes wrong in some code that runs while a map loads."""
        self.on, self.start = True, self.instructions
        self.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self._access, begin=self.loaded.placement[6],
                         end=self.loaded.placement[6] + self.image.data_block_bytes)
        self.uc.ctl_flush_tb()

    def _touch(self, line, dirty, cost):
        ways = self.lines[line & 1023]
        for i in (0, 1):
            if ways[i] >> 1 == line:
                entry = ways[i] | dirty
                if i:
                    ways[1] = ways[0]
                ways[0] = entry
                return 0
        if ways[1] >= 0 and ways[1] & 1:
            cost += WRITE_BACK
        ways[1], ways[0] = ways[0], line << 1 | dirty
        return cost

    def _access(self, _uc, kind, address, size, _value, _):
        if not self.on:
            return
        for line in range(address >> 3, (address + size - 1 >> 3) + 1):
            cost = self._touch(line, kind == UC_MEM_WRITE, READ_MISS)
            if cost:
                self.by_function[self.here] += cost
                self.by_data[address >> 6] += cost
                if self.in_game:
                    self.game[self.here] += cost
                    self.game_data[address >> 6] += cost

    def _block(self, uc, address, size, data):
        super()._block(uc, address, size, data)
        self.here = self._blocks[address][1]
        if self.here in ("game_frame", "scene_update"):
            self.in_game = self.here == "game_frame"
        if self.on and self.in_game:
            self.game[self.here] += self._blocks[address][0] * CPI
        if self.on and address < DATA:
            for line in range(address >> 3, (address + size - 1 >> 3) + 1):
                cost = self._touch(line, 0, FLASH_MISS)
                self.by_function[self.here] += cost
                if self.in_game:
                    self.game[self.here] += cost

    def _do_gpu(self, command, pointer, words):
        if command == 0x109 and self.on:                    # the CPU has finished building this frame
            self.on, self.at_present = False, sum(self.by_function.values())
            self.instructions_used = self.instructions - self.start
        result = super()._do_gpu(command, pointer, words)
        if command == 4 and self.frame == 1:
            x, y, z, yaw = self.spot
            self.uc.mem_write(self.address("go_to"), struct.pack("<i4f", 1, x, y, z, yaw))
            self.uc.mem_write(self.address("draw_vertex_light"), struct.pack("<I", self.corner))
        if command == 4 and self.frame == SETTLE:
            self.watch()
        return result

    def data_name(self, address):
        best = "?"
        for start, name in self.data_symbols:
            if start > address:
                break
            best = name
        return best


def one(number):
    words = LOG.read_text().splitlines()[number - 1].split()
    name, spot, light, times = words[0], tuple(map(float, words[1:5])), words[5], list(map(float, words[6:13]))
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        info = build_walk(root / "hl1.narm")
        (root / "hl/maps").mkdir(parents=True)
        shutil.copy2(ROOT / f"data/maps/{name}.hlp", root / f"hl/maps/{name}.hlp")
        copy_card_files(root / "hl", [name])
        emu = CacheEmu((root / "hl1.narm").read_bytes(), root=root, symbols=info.symbols, spot=spot, corner=light == "corner",
                       values={"first_map": name.encode() + b"\0"})
        emu.run(2_000_000_000)
    triangles, = struct.unpack("<I", emu.uc.mem_read(emu.address("frame_stats"), 4))
    named = collections.Counter()
    for block, cost in emu.by_data.items():
        named[emu.data_name(block << 6)] += cost
    in_game = collections.Counter()
    for block, cost in emu.game_data.items():
        in_game[emu.data_name(block << 6)] += cost
    ms = lambda cycles: cycles / MHZ / 1000
    return dict(line=number, map=name, light=light, triangles=triangles, board_triangles=int(words[13]), board_draw=times[2],
                cpu=ms(emu.instructions_used * CPI), stall=ms(emu.at_present),
                game=ms(sum(emu.game.values())), game_functions=[(n, round(ms(c), 2)) for n, c in emu.game.most_common(12)],
                game_data=[(n, round(ms(c), 2)) for n, c in in_game.most_common(8)],
                functions=[(n, round(ms(c), 1)) for n, c in emu.by_function.most_common(9)],
                data=[(n, round(ms(c), 1)) for n, c in named.most_common(12)])


def main():
    if sys.argv[1:2] == ["--one"]:
        print(json.dumps(one(int(sys.argv[2]))))
        return
    lines = sys.argv[1:] or ["3", "5", "8", "14", "30", "32"]
    run = lambda n: subprocess.run([sys.executable, __file__, "--one", n], capture_output=True, text=True)
    with ThreadPoolExecutor(6) as pool:
        for n, result in zip(lines, pool.map(run, lines)):
            if result.returncode:
                print(n, result.stderr[-900:])
                continue
            r = json.loads(result.stdout)
            print(f"line {n} {r['map']} {r['light']}: {r['triangles']} triangles, cpu {r['cpu']:.1f} + memory {r['stall']:.1f} "
                  f"= {r['cpu'] + r['stall']:.1f} ms   (board: {r['board_triangles']} triangles, draw {r['board_draw']} ms)")
            print(f"   game {r['game']:.1f} ms:", ", ".join(f"{a} {b}" for a, b in r["game_functions"]), "| data:",
                  ", ".join(f"{a} {b}" for a, b in r["game_data"]))
            print("   by function:", ", ".join(f"{a} {b}" for a, b in r["functions"]))
            print("   by data:    ", ", ".join(f"{a} {b}" for a, b in r["data"]))


if __name__ == "__main__":
    main()
