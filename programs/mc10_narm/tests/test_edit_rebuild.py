"""Incremental edit rebuilds must equal full rebuilds (NARM Thumb code)."""

import argparse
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
    parser.add_argument("--bench", action="store_true")
    parser.add_argument("--map", type=str)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mc10-edit-") as temp:
        image = Path(temp) / "edit.narm"
        subprocess.run([
            str(args.compiler.resolve()), str(PROJECT / "tests/edit_rebuild_fixture.tc"),
            "-I", str(PROJECT), "-O3", "--legacy-float-literals", *FLAGS, "-o", str(image),
        ], check=True)
        if args.bench:
            for greedy in (1, 0):
                status, out, phases, blocks = run(image, 0, 7919, greedy)
                if args.map:
                    import bisect, collections
                    funcs = []
                    for line in open(args.map):
                        sec, off, name = line.split()
                        if sec == 'text': funcs.append((0x100000 + int(off, 16), name))
                        elif sec == 'fast': funcs.append((0x20000000 + int(off, 16), name))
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
                      f"{est.get(2,0):.2f} M ({out[6]} ranges kept); full rebuild {est.get(3,0):.2f} M "
                      f"+ recapture of all groups {est.get(4,0):.2f} M instructions (estimated)")
            return
        for greedy in (1, 0):
            for seed in range(1, args.seeds + 1):
                status, out = run(image, args.trials, seed * 7919, greedy)
                label = f"greedy {'on' if greedy else 'off'} seed {seed}"
                if status != 0:
                    raise SystemExit(f"FAIL {label}: status {status}, trial {out[8]}, field {out[9]}, "
                                     f"incremental {out[10]:#x} full {out[11]:#x}")
                print(f"PASS {label}: {out[4]} incremental rebuilds, {out[5]} block changes, "
                      f"{out[6]} geometry ranges kept, arena end {out[7]}")
                assert out[4] > 0, "no rebuild was incremental"


if __name__ == "__main__":
    main()
