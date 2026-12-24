"""How long DRIVE LAB's frames wait for PSRAM, and a ceiling on it.

Runs car_sim.tc as Thumb code under Unicorn (check_car_sim's machine, sound
on), records every PSRAM access of the measured frames, including the
firmware's reads of the data it uploads, and replays them through a model of
the RP2350 XIP cache: 16 KB, 2 ways, 8-byte lines, write-back, one QSPI bus
at 375 MHz / 4 (a line read 132 cycles, a dirty line written back 108).
The mixer on Core 1 reads its voices through the same cache and bus.

The result is a model, not a board time: compare builds with it.

  python programs/car_sim/tests/check_psram.py [--max-ms 0.5] [--report]

Requires unicorn (build/mmbasic-gpu/python on PYTHONPATH).
"""
import argparse
import array
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "programs/car_sim"))
import check_car_sim  # noqa: E402
from player_arm import execute, narm_image  # noqa: E402
from unicorn import UC_HOOK_BLOCK, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE  # noqa: E402

TEXT, ARENA, ARENA_END = 0x100000, 0x2000000, 0x2800000   # player_arm's addresses
BOARD_TEXT = 0x11001000                                    # where the firmware loads the text
READ_CYCLES, WRITE_BACK_CYCLES = 30 * 4 + 12, 24 * 4 + 12
MIX_FRAMES, MIX_PERIOD = 128, 1_000_000                    # one mixer block: 2.67 ms
CYCLES_PER_INSTRUCTION = 1.3
FRAME_MARK = 0xFFFFFFFF


def build(compiler, scene, frames, warmup, out, high, script=1):
    name = out / "psram.narm"
    map_file = out / "map.txt"
    map_file.unlink(missing_ok=True)
    defines = [f"-DCS_FRAMES={frames}", f"-DCS_SCENE={scene}", f"-DCS_SCRIPT={script}",
               f"-DCS_WARMUP={warmup}", "-DCS_CAMERA=0"]
    if high:
        defines += ["-DCS_CAR_CAP_PLAYER=2", "-DCS_CAR_CAP_OTHER=2"]
    subprocess.run([str(compiler), str(ROOT / "programs/car_sim/car_sim.tc"), "-O3", "--preemptive", *defines,
                    "-I", str(ROOT / "sdk"), "-I", str(compiler.parent), "-o", str(name)],
                   check=True, stdout=subprocess.DEVNULL, env=dict(os.environ, NARMCC_MAP=str(map_file)))
    symbols = sorted((int(line.split()[1], 16), line.split()[2])
                     for line in map_file.read_text().splitlines() if line.startswith("data "))
    return name, symbols


def record(binary):
    """The PSRAM accesses (time, address, kind/size) of every frame, and the voices."""
    machine = check_car_sim.Machine(False)
    events, clock, cpus = array.array("I"), [0], []

    class Frames(list):
        def append(self, frame):
            list.append(self, frame)
            events.extend((clock[0], 0, FRAME_MARK))

    def setup(cpu, ctx):
        machine.setup(cpu, ctx)
        machine.frames = Frames()
        cpus.append(cpu)

        def block(_uc, address, size, _user):
            clock[0] += size * 10 // 26 + 1
            if TEXT <= address < TEXT + 0x100000:
                events.extend((clock[0], address, size | 0x80000000))

        def access(_uc, kind, address, size, _value, _user):
            events.extend((clock[0], address, size | (0x40000000 if kind == UC_MEM_WRITE else 0)))

        def upload(uc, address, _size, _user):
            # WRITE_HEAP or WRITE_HEAP_DURING_PASS: the firmware reads `length` bytes at `src`.
            from unicorn.arm_const import UC_ARM_REG_R1, UC_ARM_REG_R2
            if uc.reg_read(UC_ARM_REG_R1) not in (3, 0x10B):
                return
            _dest, src, length = struct.unpack("<3I", bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_R2), 12)))
            if ARENA <= src < ARENA_END:
                for a in range(src & ~7, src + length, 8):
                    events.extend((clock[0], a, 4))

        from unicorn import UC_HOOK_CODE
        cpu.hook_add(UC_HOOK_CODE, upload, begin=ctx + 0x1C00, end=ctx + 0x1C00)
        cpu.hook_add(UC_HOOK_BLOCK, block)
        cpu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, access, begin=ARENA, end=ARENA_END - 1)

    assert execute(binary, setup, budget=4_000_000_000) == 0
    voices = []
    for i in range(machine.audio_count):
        raw = bytes(cpus[0].mem_read(machine.audio_table + i * check_car_sim.VOICE_BYTES, 72))
        samples, _frames, _channels, _ls, loop_end = struct.unpack_from("<5I", raw, 0)
        rate, left, right = struct.unpack_from("<3f", raw, 20)
        if struct.unpack_from("<I", raw, 32)[0] and loop_end:
            voices.append([samples, rate, float(loop_end)])
    return events, voices, machine


class Model:
    def __init__(self):
        self.tags = [[-1, -1] for _ in range(1024)]
        self.dirty = [[False, False] for _ in range(1024)]
        self.last = [0] * 1024        # the way used last
        self.bus_free = 0.0

    def access(self, address, write, now):
        """The time the access finishes."""
        line = address >> 3
        s = line & 1023
        tags, dirty = self.tags[s], self.dirty[s]
        for way in (0, 1):
            if tags[way] == line:
                self.last[s] = way
                if write:
                    dirty[way] = True
                return now
        way = 1 - self.last[s]
        t = max(now, self.bus_free)
        if tags[way] >= 0 and dirty[way]:
            t += WRITE_BACK_CYCLES
        t += READ_CYCLES
        tags[way], dirty[way], self.last[s] = line, write, way
        self.bus_free = t
        return t


def replay(events, voices, text_bytes, symbols, mixer=True, skip_frames=2):
    """Per-frame milliseconds waiting for PSRAM and in total, and the wait by variable."""
    model, base = Model(), BOARD_TEXT + ((text_bytes + 31) & ~31)
    voices = [[s, r, e, 0.0] for s, r, e in voices]
    now = 0.0
    clock, wait, start = 0, 0.0, 0.0
    # Core 1, one voice sample at a time, so the two cores share the bus in
    # time order: the time of its next read, and that read's position.
    core1, block, voice, frame = 0.0, 0, 0, 0
    frames, by_symbol, code = [], {}, 0.0
    starts = [s[0] for s in symbols]
    import bisect
    for i in range(0, len(events), 3):
        stamp, address, kind = events[i], events[i + 1], events[i + 2]
        now += (stamp - clock) * CYCLES_PER_INSTRUCTION
        clock = stamp
        while mixer and voices and core1 <= now:
            v = voices[voice]
            core1 = 45 + model.access(base + v[0] - ARENA + 2 * int(v[3]), False, core1)
            v[3] += v[1]
            if v[3] >= v[2]:
                v[3] -= v[2]
            frame += 1
            if frame == MIX_FRAMES:
                frame, voice = 0, voice + 1
                if voice == len(voices):
                    voice, block = 0, block + 1
                    core1 = max(core1, block * MIX_PERIOD)
        if kind == FRAME_MARK:
            frames.append(((now - start) / 375e3, wait / 375e3))
            start, wait = now, 0.0
            continue
        counted = len(frames) >= skip_frames
        if kind & 0x80000000:
            a = BOARD_TEXT + address - TEXT
            for x in range(a & ~7, a + (kind & 0xFFFFFF), 8):
                done = model.access(x, False, now)
                wait += done - now
                code += (done - now) if counted else 0.0
                now = done
        else:
            done = model.access(base + address - ARENA, bool(kind & 0x40000000), now)
            wait += done - now
            if counted and done > now:
                name = symbols[max(0, bisect.bisect_right(starts, address - ARENA) - 1)][1]
                by_symbol[name] = by_symbol.get(name, 0.0) + done - now
            now = done
    measured = frames[skip_frames:-1] or frames[skip_frames:]
    n = len(measured)
    table = sorted(((t / 375e3 / n, name) for name, t in by_symbol.items()), reverse=True)
    return (sum(f[0] for f in measured) / n, sum(f[1] for f in measured) / n, code / 375e3 / n, table)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--max-ms", type=float, default=0.5, help="fail when a scene waits longer per frame")
    parser.add_argument("--report", action="store_true", help="list the variables waited for")
    args = parser.parse_args()
    failed = False
    with tempfile.TemporaryDirectory() as tmp:
        for scene, high, script in ((1, False, 1), (4, False, 1), (4, True, 1), (0, False, 7),
                                    (0, False, 14), (0, False, 16)):
            binary, symbols = build(args.compiler.resolve(), scene, 7, 60, Path(tmp), high, script)
            events, voices, _machine = record(binary)
            # flash block: code then const data (PSRAM until the flash program store exists)
            image = narm_image.NarmImage(binary.read_bytes())
            text_bytes = narm_image.harness_placement(image)[narm_image.RODATA] + \
                image.size(narm_image.RODATA) - narm_image.HARNESS_TEXT
            frame, wait, code, table = replay(events, voices, text_bytes, symbols)
            ok = wait <= args.max_ms
            failed |= not ok
            print(f"{'PASS' if ok else 'FAIL'} scene {scene}{' HIGH cars' if high else ''}"
                  f"{' on foot ' + str(script) if script >= 5 else ''}: "
                  f"{wait:.2f} ms of a {frame:.2f} ms frame waits for PSRAM "
                  f"(limit {args.max_ms:.2f}); code {code:.2f}")
            if args.report:
                for t, name in table[:8]:
                    print(f"    {name:16s} {t:.2f} ms")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
