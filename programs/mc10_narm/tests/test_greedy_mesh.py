"""Run greedy terrain and options regression on actual NARM Thumb code."""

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


def run(image, enabled, grass, view):
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import (
        UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
        UC_ARM_REG_R2, UC_ARM_REG_R3,
    )

    def pack(*values):
        return struct.pack("<" + "I" * len(values), *values)

    trace = bytearray()
    heap = bytearray(0x800000)
    record_counts = []
    options = None

    def install(cpu, context):
        cpu.mem_map(0x5000000, 4096)
        cpu.mem_write(0x5000000, pack(enabled, grass, view))
        api, gpu, file = context + 0x100, context + 0x200, context + 0x220
        cpu.mem_write(context + 8, pack(api))
        cpu.mem_write(context + 56, pack(gpu))
        cpu.mem_write(context + 64, pack(file))

        def hook(offset, handler, takes_args=True):
            entry = context + offset
            cpu.mem_write(entry, b"\x70\x47")

            def dispatch(uc, address, size, data):
                command = uc.reg_read(UC_ARM_REG_R1)
                words = uc.reg_read(UC_ARM_REG_R3) if takes_args else 0
                args = struct.unpack("<" + "I" * words, uc.mem_read(uc.reg_read(UC_ARM_REG_R2), words * 4)) if words else ()
                uc.reg_write(UC_ARM_REG_R0, handler(uc, command, args) & 0xffffffff)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

            cpu.hook_add(UC_HOOK_CODE, dispatch, begin=entry, end=entry)
            return entry | 1

        def file_call(uc, command, args):
            nonlocal options
            if command == 1:
                return int(options is not None)
            if command in (2, 3):
                options = b"" if command == 2 else None
                return 1
            if command == 5:
                uc.mem_write(args[2], pack(len(options)))
                return 0
            if command == 6:
                uc.mem_write(args[1], options[args[2]:args[2] + args[3]])
                return args[3]
            if command == 7:
                options = bytes(uc.mem_read(args[1], args[3]))
                return args[3]
            raise AssertionError(("file", command, args))

        def video(uc, command, args):
            if command == 0x100:
                return 1
            if command == 3:
                dest, src, length = args
                payload = uc.mem_read(src, length)
                trace.extend(pack(3, dest, length) + payload)
                heap[dest:dest + length] = payload
            elif command == 4:
                address, = args
                trace.extend(pack(4, address, 0))
                magic, target, _, _, _, table, tiles, _ = struct.unpack_from("<8I", heap, address)
                assert (magic, target, tiles) == (0x3153504e, 1, 300)
                records = set()
                for i in range(tiles):
                    ref, count = struct.unpack_from("<2I", heap, table + i * 8)
                    records.update(struct.unpack_from("<" + "I" * count, heap, ref))
                for ref in records:
                    kind, mode = struct.unpack_from("<2I", heap, ref)
                    assert kind & 255 == 0
                    assert mode & 0x30000 == (0x30000 if enabled else 0)
                    if grass:
                        base, width, height, pitch = struct.unpack_from("<4I", heap, ref + 48)
                        assert 0x700000 <= base < 0x800000
                        assert (width, height, pitch) == (16, 16, 32)
                    elif enabled:
                        assert struct.unpack_from("<4I", heap, ref + 48) == (0x528020, 16, 16, 512)
                record_counts.append(len(records))
            elif command == 6:
                trace.extend(pack(6, args[0], 0))
            elif command == 7:
                trace.extend(pack(0x108, *args))
            else:
                raise AssertionError(("gpu", command, args))
            return 0

        def service(uc, command, args):
            assert command in (1, 2), (command, args)
            return 0

        cpu.mem_write(api + 16, pack(hook(0x1400, service)))
        cpu.mem_write(api + 20, pack(hook(0x1410, lambda *_: 0, False)))
        cpu.mem_write(api + 28, pack(hook(0x1420, lambda *_: 0, False)))
        cpu.mem_write(file + 8, pack(hook(0x1500, file_call)))
        cpu.mem_write(gpu + 8, pack(hook(0x1600, video)))

    status = execute(image, install)
    assert status == 0, (enabled, grass, view, status)
    assert b"greedyMeshing:false\n" in options
    expected = 0 if view == 1 else 2 if enabled else 512 if view == 0 else 256
    assert record_counts == [expected], (enabled, grass, view, record_counts)
    return trace


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--trace-dir", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mc10-greedy-") as temp:
        image = Path(temp) / "greedy.narm"
        subprocess.run([
            str(args.compiler.resolve()), str(PROJECT / "tests/greedy_mesh_fixture.tc"),
            "-I", str(PROJECT), "-O3", "--legacy-float-literals", *FLAGS, "-o", str(image),
        ], check=True)
        for grass, material in enumerate(("stone", "grass")):
            for view, view_name in enumerate(("center", "offscreen", "partial")):
                for enabled, label in enumerate(("off", "on")):
                    trace = run(image, enabled, grass, view)
                    if args.trace_dir:
                        args.trace_dir.mkdir(parents=True, exist_ok=True)
                        (args.trace_dir / f"greedy-{material}-{view_name}-{label}.bin").write_bytes(trace)
    print("Greedy terrain PASS: menu and persistence, cache rebuild in both modes, "
          "material, light and biome tint boundaries, repeated UVs, 512 -> 2 GPU triangles.")
    print("Greedy culling PASS: offscreen faces skipped before queuing and tint upload, "
          "partially visible faces retained, profiler counts GPU-submitted terrain faces.")


if __name__ == "__main__":
    main()
