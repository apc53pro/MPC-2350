"""Estimated frame times of hl1.narm at ten places in each map: python bench.py [map ...]

The CPU is emulated and the GPU is the clocked Nano-20K-GPU model. Memory speed is a guess
(see CPU_CPI), so real numbers come from the board. Pictures go to data/bench.

The GPU's times are 2 to 3 times too long: the model lacks the board's fast row skipping and look-ahead. For real ones,
replay data/bench/*.replay on the hardware's own design with ../../mc10_narm/tools/rtl_replay (27 to 54 ms here were 12
to 23 ms there, in c1a0c on 2026-12-26).
"""
import collections
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from build_hl1 import MAPS, build_walk, copy_card_files
from narm_emu import FIRMWARE, Emu

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "data/bench"
GPU = FIRMWARE.parents[1] / "Tang_Nano_20K_GPU/Nano-20K-GPU"
MSYS = Path("C:/msys64/mingw64/bin")
CPU_HZ, GPU_HZ, LINK = 375e6, 67.5e6, 28000 / 0.0046        # the image of 2026-12-24; the link as in MPC3D's device_bench
CPU_CPI = 1.25
FRAMES, PLACES = 7, 10      # frames at each place; the last one is measured
OBJECTS = ("setup renderer hw_mult18x18 hw_bsram hw_tile_pipeline hw_perspective hw_texture hw_walker2d hw_blit hw_sdram "
           "hw_host_link hw_scanout hw_protocol hw_system_copy hw_system hw_reciprocal hw_fragment_pipeline").split()


NOT_PEOPLE = ("monster_generic", "monster_furniture", "monstermaker", "monster_barnacle")


def build_model():
    """Built from the GPU project's sources: an old model refuses today's records.

    The clocked model has no blending and refuses it. Here it draws such things solid, so their time is a lower limit."""
    exe = OUT / "bench.exe"
    sources = [Path(__file__).with_name("bench.cpp"), FIRMWARE / "nano_gpu.cpp", FIRMWARE / "font.cpp",
               *(GPU / f"reference/src/{o}.cpp" for o in OBJECTS)]
    if not exe.exists() or exe.stat().st_mtime < max(s.stat().st_mtime for s in [*sources, FIRMWARE / "tests/gpu/nano_gpu_test.cpp"]):
        env = dict(os.environ, PATH=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
        run = lambda *args: subprocess.run([str(MSYS / "g++"), *map(str, args)], check=True, env=env)
        with tempfile.TemporaryDirectory(dir=OUT) as folder, ThreadPoolExecutor(6) as pool:
            tiles = GPU / "reference/src/hw_tile_pipeline.cpp"
            text = tiles.read_text(encoding="utf-8")
            refusal = 'throw std::invalid_argument("the C++ block model does not implement blending or added color");'
            assert text.count(refusal) == 1
            (Path(folder) / tiles.name).write_text(text.replace(refusal, "{}"), encoding="utf-8")
            compiled = [Path(folder) / s.name if s == tiles else s for s in sources]
            made = [Path(folder) / f"{s.stem}.o" for s in sources]
            list(pool.map(lambda s, o: run("-std=c++17", "-O2", "-I", FIRMWARE, "-I", GPU / "reference/include", "-c", s, "-o", o), compiled, made))
            run("-static", *made, "-o", exe)
    return exe


def places(package, people=False):
    """Ten spots where the map has characters, path nodes or lights, with a view direction.
    people: in front of characters, looking at them."""
    data = package.read_bytes()
    count, = struct.unpack_from("<I", data, 8)
    entries = {e[0]: e for e in struct.iter_unpack("<4I", data[16:16 + 16 * count])}
    text = data[entries[11][1]:][:entries[11][2]].split(b"\0")[0].decode("latin-1")
    found = []
    for block in text.split("{")[1:]:
        words = block.split("}")[0].split('"')
        keys = dict(zip(words[1::4], words[3::4]))
        if keys.get("classname", "").startswith(("monster_", "info_node", "info_player_start")) and "origin" in keys:
            x, y, z = (float(v) for v in keys["origin"].split())
            if not people:
                found.append((x, y, z))
            elif keys["classname"].startswith("monster_") and keys["classname"] not in NOT_PEOPLE:
                yaw = float(keys.get("angles", "0 0 0").split()[1]) if "angles" in keys else float(keys.get("angle", 0))
                away = 70 + 45 * (len(found) % 3)
                found.append((x + away * math.cos(math.radians(yaw)), y + away * math.sin(math.radians(yaw)), z, (yaw + 180) % 360))
    if people:
        return [found[i * (len(found) - 1) // (PLACES - 1)] for i in range(PLACES)]
    found.sort()
    return [(*found[i * (len(found) - 1) // (PLACES - 1)], i * 97 % 360) for i in range(PLACES)]


def encoded_size(data):
    """Bytes on the link, in the GPU's upload encoding."""
    v = np.abs(np.frombuffer(data, "<i4").astype(np.int64) + (np.frombuffer(data, "<i4") < 0))
    return len(v) // 4 + 13 + int(np.where(v == 0, np.frombuffer(data, "<i4") != 0,
                                           np.where(v < 128, 1, np.where(v < 32768, 2, 4))).sum())


def period(cpu, early, late, gpu, vblank=1000 / 60):
    """Milliseconds between frames: drawing overlaps the CPU and the records' upload, other uploads wait for the pass,
    swaps for the screen."""
    free = pass_end = swap = 0.0
    swaps = []
    for _ in range(120):
        free = max(free + cpu + early, pass_end) + late
        pass_end = max(free, swap) + gpu
        swap = math.ceil(pass_end / vblank - 1e-9) * vblank
        swaps.append(swap)
    return (swaps[-1] - swaps[59]) / 60


def png(path, raw):
    c = np.frombuffer(raw, "<u2").reshape(480, 640).astype(np.uint32)
    rgb = np.stack([(c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31], -1).astype(np.uint8)
    rows = b"".join(b"\0" + r.tobytes() for r in rgb)
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", 640, 480, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def warm_up():
    """One plain box over every tile. The model refuses to start with a textured triangle: its depth memory has not been
    read yet, which on the board is an unused value."""
    record = struct.pack("<3I", 1 << 24, 1 << 14, 640 << 4 | 480 << 20)
    table = struct.pack("<2I", 0x7F2000, 1) * 300
    pass_ = struct.pack("<8I", 0x3153504E, 1, 7, 0, 0xFFFFFF, 0x7F0000, 300, 0)
    uploads = [(0x7F1000, record), (0x7F2000, struct.pack("<I", 0x7F1000 | 3 << 24)), (0x7F3000, pass_),
               *((0x7F0000 + i, table[i:i + 800]) for i in range(0, 2400, 800))]
    return [*((3, struct.pack("<I", a) + d) for a, d in uploads), (4, struct.pack("<I", 0x7F3000)), (7, struct.pack("<2I", 1, 1))]


class Tour(Emu):
    """Puts the player at each place in turn and records what the program sends."""

    def __init__(self, *args, spots, corner, **options):
        super().__init__(*args, frames=1 + FRAMES * (PLACES + 1), **options)
        self.spots, self.corner, self.replay, self.rows = spots, corner, warm_up(), []
        self.sent, self.link, self.late = {}, [], []            # sent: blocks of graphics memory the model already has
        self.touched = set()

    def _do_gpu(self, command, pointer, words):
        first = len(self.commands)
        result = super()._do_gpu(command, pointer, words)
        for c, p in self.commands[first:]:
            if c == 3:
                (self.link if command == 0x10B else self.late).append(encoded_size(p[4:]))
                at, = struct.unpack_from("<I", p)
                self.touched.update(range(at // 944, (at + len(p) - 5) // 944 + 1))
            if c == 4:
                self.last_pass = p
            if c == 7:
                self.frame_done()
        return result

    def frame_done(self):
        # This swap ends the pass sent the frame before; the CPU has since built the next one.
        step, place = (self.frame - 1) % FRAMES, (self.frame - 1) // FRAMES - 1
        if step == FRAMES - 1 and place >= 0:
            self.measure(place)
        if step == 0 and place + 1 < PLACES:
            x, y, z, yaw = self.spots[place + 1]
            self.uc.mem_write(self.address("go_to"), struct.pack("<i4f", 1, x, y, z + 8, yaw))       # flying: stay there
            self.uc.mem_write(self.address("draw_vertex_light"), struct.pack("<I", self.corner))
        self.commands.clear()
        self.link.clear()
        self.late.clear()

    def measure(self, place):
        for block in sorted(self.touched):
            at = max(block * 944, 0x280000)
            new = bytes(self.vram[at:min(block * 944 + 944, 0x800000)])
            if new != self.sent.get(block):
                self.replay.append((3, struct.pack("<I", at) + new))
                self.sent[block] = new
        self.touched.clear()
        address, = struct.unpack("<I", self.last_pass)
        target = len(self.rows) & 1
        self.replay += [(3, struct.pack("<2I", address + 4, target)), (4, self.last_pass),
                        (7, struct.pack("<2I", target, place))]
        self.sent.pop(address // 944, None)     # it holds this target, not the program's
        instructions, functions = self.per_frame[-1]
        stats = struct.unpack("<4I", self.uc.mem_read(self.address("frame_stats"), 16))
        self.rows.append(dict(instructions=instructions, functions=functions, early=sum(self.link), link=sum(self.link + self.late),
                              triangles=stats[0], dropped=stats[1]))


def tour(name, corner, people=False):
    label = f"{name}-{'people' if people else 'corner' if corner else 'baked'}"
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        info = build_walk(root / "hl1.narm")
        (root / "hl/maps").mkdir(parents=True)
        shutil.copy2(ROOT / f"data/maps/{name}.hlp", root / f"hl/maps/{name}.hlp")
        copy_card_files(root / "hl", [name])
        emu = Tour((root / "hl1.narm").read_bytes(), root=root, symbols=info.symbols, spots=places(ROOT / f"data/maps/{name}.hlp", people),
                   corner=corner, values={"first_map": name.encode() + b"\0"})
        emu.run(limit=4_000_000_000)
        (root / "replay").write_bytes(b"".join(struct.pack("<2I", c, len(p)) + p for c, p in emu.replay))
        shutil.copy2(root / "replay", OUT / f"{label}.replay")
        env = dict(os.environ, PATH=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
        result = subprocess.run([str(OUT / "bench.exe"), str(root / "replay"), str(root / "p")], capture_output=True, text=True, env=env)
        if result.returncode:
            raise RuntimeError(f"{label}: GPU model: {result.stderr}")
        for i, (row, line) in enumerate(zip(emu.rows, result.stdout.splitlines()[1:], strict=True)):
            cycles, misses, fragments, refs, candidates, rejected = map(int, line.split())
            row |= dict(cpu=row["instructions"] * CPU_CPI / CPU_HZ * 1e3, link_ms=row["link"] / LINK * 1e3,
                        gpu=cycles / GPU_HZ * 1e3, misses=misses, fragments=fragments, refs=refs,
                        candidates=candidates, rejected=rejected)
            early = row["early"] / LINK * 1e3
            row["ms"] = period(row["cpu"], early, row["link_ms"] - early, row["gpu"])
            png(OUT / f"{label}-{i}.png", (root / f"p{i + 1}.565").read_bytes())
    total = collections.Counter()
    for row in emu.rows:
        total.update(row.pop("functions"))
    return label, emu.rows, total


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--one":
        name, corner = sys.argv[2].split(":")
        label, rows, functions = tour(name, corner == "1", corner == "people")
        print(json.dumps([label, rows, functions.most_common(25)]))
        return
    OUT.mkdir(parents=True, exist_ok=True)
    build_model()
    jobs = [f"{m}:{c}" for m in (sys.argv[1:] or MAPS) for c in (0, 1)]
    one = lambda job: subprocess.run([sys.executable, __file__, "--one", job], capture_output=True, text=True)
    with ThreadPoolExecutor(6) as pool:
        for job, result in zip(jobs, pool.map(one, jobs)):
            if result.returncode:
                print(job, result.stderr[-1500:])
                continue
            label, rows, functions = json.loads(result.stdout)
            print(f"\n{label:<14} cpu ms  link   gpu   frame   fps  triangles dropped misses    refs candidates covered rejected")
            for i, r in enumerate(rows):
                print(f"{i:>14} {r['cpu']:6.1f} {r['link_ms']:5.1f} {r['gpu']:5.1f} {r['ms']:7.1f} {1000 / r['ms']:5.1f} "
                      f"{r['triangles']:>10} {r['dropped']:>7} {r['misses']:>6} "
                      f"{r['refs']:>7} {r['candidates']:>10} {r['fragments']:>7} {r['rejected']:>8}")
            print("  average fps", round(1000 * len(rows) / sum(r["ms"] for r in rows), 1), " instructions by function:",
                  ", ".join(f"{n} {c / len(rows) / 1000:.0f}k" for n, c in functions[:12]))


if __name__ == "__main__":
    main()
