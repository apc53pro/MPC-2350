"""Incremental edit rebuilds must equal full rebuilds (NARM Thumb code)."""

import argparse
import multiprocessing.pool
from pathlib import Path
import struct
import subprocess
import tempfile

from player_arm import execute

PROJECT = Path(__file__).resolve().parents[1]
FLAGS = [
    "-DMC10_INTERACTIVE=1", "-DMC10_PLAYER_FOUNDATION=1", "-DMC10_WORLD_SYSTEMS=1",
    "-DMC10_TILE_PROFILE=1", "-DMC10_NANO_GPU=1",
]


def run(image, trials, seed, greedy):
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0

    result = {}

    def install(cpu, context):
        cpu.mem_map(0x5000000, 4096)
        cpu.mem_write(0x5000000, struct.pack("<3I", trials, seed, greedy))
        api = context + 0x100
        cpu.mem_write(context + 8, struct.pack("<I", api))

        def stub(offset):
            entry = context + offset
            cpu.mem_write(entry, b"\x70\x47")

            def dispatch(uc, address, size, data):
                uc.reg_write(UC_ARM_REG_R0, 0)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

            cpu.hook_add(UC_HOOK_CODE, dispatch, begin=entry, end=entry)
            return entry | 1

        for slot, offset in ((16, 0x1400), (20, 0x1410), (28, 0x1420)):
            cpu.mem_write(api + slot, struct.pack("<I", stub(offset)))
        result["cpu"] = cpu

    phases = {}
    blocks = result.setdefault("blocks", {})
    if trials == 0:
        def count(uc, address, size, data):
            ph = struct.unpack("<I", uc.mem_read(0x500000c, 4))[0]
            if ph:
                phases[ph] = phases.get(ph, 0) + size
                if ph == 2:
                    blocks[address] = blocks.get(address, 0) + size
        result["hook"] = count
    status = execute(image, lambda cpu, context: (install(cpu, context),
                     cpu.hook_add(1 << 3, result["hook"]) if "hook" in result else None),
                     budget=20000000000)
    result["phases"] = phases
    out = struct.unpack("<12I", result["cpu"].mem_read(0x5000000, 48))
    if trials == 0:
        return status, out, result["phases"], blocks
    return status, out


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--trials", type=int, default=8)
    parser.add_argument("--seeds", type=int, default=2)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--groups", type=int, help="size of the group arena; a small one runs out of room")
    parser.add_argument("--bench", action="store_true")
    parser.add_argument("--map", type=str)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mc10-edit-") as temp:
        image = Path(temp) / "edit.narm"
        subprocess.run([
            str(args.compiler.resolve()), str(PROJECT / "tests/edit_rebuild_fixture.tc"),
            "-I", str(PROJECT), "-O3", "--legacy-float-literals", *FLAGS,
            *([f"-DMC_RENDER_CACHE_GROUPS={args.groups}"] if args.groups else []), "-o", str(image),
        ], check=True)
        if args.bench:
            for greedy in (1, 0):
                status, out, phases, blocks = run(image, 0, 7919, greedy)
                if args.map:
                    import bisect, collections
                    import narm_image  # on the path via player_arm
                    img = narm_image.NarmImage(Path(image).read_bytes())
                    place = narm_image.harness_placement(img)
                    funcs = []
                    for line in open(args.map):
                        sec, off, name = line.split()
                        kind = narm_image.MAP_SECTIONS[sec]
                        if kind in narm_image.CODE_SECTIONS: funcs.append((place[kind] + int(off, 16), name))
                    funcs.sort(); starts = [f[0] for f in funcs]
                    fn = collections.Counter()
                    for a, c in blocks.items():
                        i = bisect.bisect_right(starts, a) - 1
                        fn[funcs[i][1] if i >= 0 else '?'] += c
                    for name, c in fn.most_common(14): print(f"   {c/2.4/1e6:7.2f} M  {name}")
                assert status == 0 and out[4] == 1, (status, out)
                # Thumb code bytes executed / ~2.4 bytes per instruction.
                est = {k: v / 2.4 / 1e6 for k, v in phases.items()}
                print(f"greedy {'on' if greedy else 'off'}: edit {est.get(1,0):.2f} M, incremental rebuild+recapture "
                      f"{est.get(2,0):.2f} M; full rebuild {est.get(3,0):.2f} M "
                      f"+ recapture of all groups {est.get(4,0):.2f} M instructions (estimated)")
            return
        def check(case):
            greedy, seed = case
            status, out = run(image, args.trials, seed * 7919, greedy)
            label = f"greedy {'on' if greedy else 'off'} seed {seed}"
            if status != 0:
                return False, (f"FAIL {label}: status {status}, trial {out[8]}, field {out[9]}, "
                               f"incremental {out[10]:#x} full {out[11]:#x}")
            return out[4] > 0 and (args.trials < 2 or out[6] > 0), (
                f"PASS {label}: {out[4]} incremental rebuilds, {out[5]} block changes, "
                f"{out[6]} window moves, arena end {out[7]}")

        cases = [(greedy, seed) for greedy in (1, 0) for seed in range(1, args.seeds + 1)]
        with multiprocessing.pool.ThreadPool(args.jobs) as pool:
            results = pool.map(check, cases, 1)
        for ok, text in results:
            print(text)
        if not all(ok for ok, _ in results):
            raise SystemExit(1)


if __name__ == "__main__":
    main()
