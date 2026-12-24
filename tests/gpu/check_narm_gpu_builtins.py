"""Compile every GPU builtin and check its firmware call on emulated Thumb."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_SP)

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "Compiler_For_NARM" / "tools"))
import narm_image  # noqa: E402


def check(image):
    text, data, context, stack = 0x100000, 0x200000, 0x300000, 0x400000
    api, submit, stop = context + 0x100, context + 0x200, context + 0x204
    gpu_heap = 0x280000

    def u32(offset):
        return struct.unpack_from("<I", image, offset)[0]

    def align(value, alignment):
        return (value + alignment - 1) & -alignment

    parsed = narm_image.NarmImage(image)
    major, minor, caps = parsed.api_major, parsed.api_minor, parsed.capabilities_low
    assert (major, minor, caps & 64) == (1, 22, 64)
    assert (0x500, 2) in parsed.imports
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    for address in (text, data, context, stack):
        cpu.mem_map(address, 0x10000)
    def put(address, value):
        cpu.mem_write(address, struct.pack("<I", value))
    loaded = narm_image.load_unicorn(cpu, parsed, text=text, data=data)
    put(context + 56, api)
    put(api + 8, submit | 1)
    cpu.mem_write(submit, b"\x70\x47")
    for register, value in ((UC_ARM_REG_R9, data), (UC_ARM_REG_R10, context),
                            (UC_ARM_REG_SP, stack + 0xf000), (UC_ARM_REG_LR, stop | 1)):
        cpu.reg_write(register, value)

    commands = [1, 2, 3, 4, 5, 6, 7, 8, 0x100, 0x101, 0x102, 0x10B, *range(0x104, 0x109), 7]
    commands.insert(-2, 0x107)  # First readiness check reports busy.
    observed = []

    def hook(uc, _address, _size, _data):
        ctx, cmd, pointer, count = [uc.reg_read(r) for r in
                                  (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
        assert ctx == context
        args = struct.unpack(f"<{count}I", uc.mem_read(pointer, count*4)) if count else ()
        if not observed:
            assert cmd == 1 and len(args) == 1 and data <= args[0] < data + 0x10000
        buf = observed[0][1][0] if observed else args[0]
        expected = {
            1: (buf,), 2: (buf,), 3: (gpu_heap, buf, 24), 4: (gpu_heap,),
            5: (0, 0, 1, 0xfffffff3, 0, 0, 0, 0, 7, 0, 0, 0, 0, 0),
            6: (21,), 7: (1, 24) if len(observed) == len(commands) - 1 else (1, 22),
            8: (0, 32, buf), 0x100: (),
            0x101: (buf, 1, 7, 0x1234, 0xffffff, gpu_heap + 32),
            0x102: (buf, gpu_heap + 2432, 5), 0x104: (buf,),
            0x10B: (gpu_heap, buf, 32),
            0x105: (), 0x106: (), 0x107: (), 0x108: (0, 23),
        }
        assert args == expected[cmd], (hex(cmd), args)
        uc.reg_write(UC_ARM_REG_R0, int(cmd == 0x108 or
                                       (cmd == 0x107 and (0x107, ()) in observed)))
        observed.append((cmd, args))

    cpu.hook_add(UC_HOOK_CODE, hook, begin=submit, end=submit)
    cpu.emu_start(loaded.entry, stop, count=1_000_000)
    assert cpu.reg_read(UC_ARM_REG_PC) == stop
    assert cpu.reg_read(UC_ARM_REG_R0) == 0
    assert [cmd for cmd, _ in observed] == commands


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    compiler = args.compiler.resolve()
    build = root / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as temp:
        binary = Path(temp) / "builtins.narm"
        for optimization in range(4):
            subprocess.run([str(compiler), str(root / "tests/gpu/narm_gpu_builtins.tc"),
                            "-I", str(compiler.parent), "-I", str(root / "sdk"),
                            f"-O{optimization}", "-o", str(binary)], check=True)
            check(binary.read_bytes())
    print("PASS NARMCC GPU built-ins and firmware arguments at -O0 through -O3")
