"""Compare NARMCC against arm-none-eabi-gcc on the kernels in benchmarks/.

Each kernel is plain C that both compilers accept.  Both binaries execute in
Unicorn (Cortex-M33 Thumb-2); the harness checks that they return the same
value and reports executed instructions, an estimated Cortex-M33 cycle count
and text size.  GCC is only a development oracle: NARMCC never invokes it.

Requires unicorn plus the Arm GNU toolchain (arm-none-eabi-gcc/objdump/objcopy).
"""
from __future__ import annotations

import argparse
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "tools"))
import narm_image  # noqa: E402
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BENCH = ROOT / "benchmarks"
DEFAULT_ARM = Path(r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.3 rel1\bin")

LINKER_SCRIPT = """
ENTRY(main)
SECTIONS {
  . = 0x100000;
  .text : { *(.text*) *(.rodata*) }
  . = 0x2000000;
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
}
"""


def tool(arm_bin: Path, name: str) -> str:
    found = shutil.which("arm-none-eabi-" + name)
    if found:
        return found
    candidate = arm_bin / ("arm-none-eabi-" + name + (".exe" if os.name == "nt" else ""))
    if candidate.exists():
        return str(candidate)
    raise SystemExit(f"arm-none-eabi-{name} not found; pass --arm-bin")


def run(command, **kwargs):
    result = subprocess.run(command, capture_output=True, text=True, **kwargs)
    if result.returncode:
        raise RuntimeError(f"{' '.join(map(str, command))}\n{result.stdout}\n{result.stderr}")
    return result.stdout


# ---------------------------------------------------------------- cycle model
def instruction_cost(mnemonic: str, operands: str) -> int:
    m = mnemonic.split(".")[0]
    for suffix in ("eq", "ne", "cs", "cc", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le"):
        if m.endswith(suffix) and m[:-2] in {"ldr", "str", "mov", "add", "sub", "b", "bx", "ldrb", "strb", "movs", "adds", "subs"}:
            m = m[:-2]
            break
    if m in ("sdiv", "udiv"):
        return 6
    if m in ("vdiv", "vsqrt"):
        return 14
    if m in ("push", "pop", "ldm", "ldmia", "stm", "stmia", "stmdb", "ldmdb", "vpush", "vpop"):
        regs = 0
        for part in re.findall(r"\{([^}]*)\}", operands):
            for item in part.split(","):
                item = item.strip()
                if "-" in item:
                    a, b = item.split("-")
                    regs += int(re.sub(r"\D", "", b)) - int(re.sub(r"\D", "", a)) + 1
                elif item:
                    regs += 1
        return 1 + regs
    if m.startswith("ldr") or m == "vldr":
        return 2
    return 1


def disassemble(objdump: str, blob: bytes, base: int):
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as handle:
        handle.write(blob)
        path = handle.name
    try:
        text = run([objdump, "-D", "-b", "binary", "-marm", "-Mforce-thumb",
                    f"--adjust-vma={base:#x}", path])
    finally:
        os.unlink(path)
    table = {}
    for line in text.splitlines():
        match = re.match(r"\s*([0-9a-f]+):\s+((?:[0-9a-f]{4} ?)+)\s+(\S+)\s*(.*)$", line)
        if match:
            address = int(match.group(1), 16)
            size = 2 * len(match.group(2).split())
            table[address] = (size, match.group(3), match.group(4), instruction_cost(match.group(3), match.group(4)))
    return table


class Machine:
    """Shared Unicorn runner that counts instructions and estimated cycles."""

    def __init__(self):
        from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)

    def map(self, address: int, size: int, data: bytes = b""):
        size = (size + 0xfff) & ~0xfff
        self.uc.mem_map(address, max(size, 0x1000))
        if data:
            self.uc.mem_write(address, data)

    def execute(self, entry: int, stop: int, table, registers, limit=200_000_000, count=True):
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_LR, UC_ARM_REG_PC
        uc = self.uc
        for reg, value in registers.items():
            uc.reg_write(reg, value)
        uc.reg_write(UC_ARM_REG_LR, stop | 1)
        state = {"count": 0, "cycles": 0, "prev": None, "prev_size": 0}

        def hook(cpu, address, size, _):
            if address == stop:
                cpu.emu_stop()
                return
            prev = state["prev"]
            if prev is not None and address != prev + state["prev_size"]:
                state["cycles"] += 1  # taken branch / pipeline refill
            entry_info = table.get(address)
            state["cycles"] += entry_info[3] if entry_info else 1
            state["count"] += 1
            state["prev"] = address
            state["prev_size"] = size

        if count:
            uc.hook_add(UC_HOOK_CODE, hook)
        uc.emu_start(entry | 1, stop, count=limit if count else 50_000_000)
        if uc.reg_read(UC_ARM_REG_PC) != stop:
            raise RuntimeError("program did not return")
        result = uc.reg_read(UC_ARM_REG_R0)
        return result, state["count"], state["cycles"]


NARMCC_FLAGS: list[str] = []


def run_narmcc(compiler: Path, source: Path, level: int, work: Path, objdump: str, count=True):
    from unicorn.arm_const import (UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
                                   UC_ARM_REG_SP, UC_ARM_REG_FPEXC)
    image = work / f"{source.stem}-O{level}.narm"
    run([str(compiler), str(source), f"-O{level}", *NARMCC_FLAGS, "-o", str(image)])
    data = image.read_bytes()
    u32 = lambda offset: struct.unpack_from("<I", data, offset)[0]
    text, arena, ctx, stack, stop = 0x100000, 0x2000000, 0x3000000, 0x4000000, 0x3001000
    fast_text, fast_data = 0x20000000, 0x20040000
    machine = Machine()
    uc = machine.uc
    machine.map(arena, 0x800000)
    machine.map(ctx, 0x2000)
    machine.map(stack, 0x10000)
    loaded = narm_image.load_unicorn(uc, data, text=text, data=arena, fast=fast_data, code_sram=fast_text)
    text_bytes = loaded.image.section(narm_image.CODE_FLASH).contents
    fast_text_bytes = loaded.image.section(narm_image.CODE_SRAM).contents
    uc.mem_write(stop, b"\x70\x47")
    table = disassemble(objdump, text_bytes, text) if count else {}
    if fast_text_bytes and count:
        table.update(disassemble(objdump, fast_text_bytes, fast_text))
    registers = {UC_ARM_REG_R8: loaded.r8, UC_ARM_REG_R9: arena, UC_ARM_REG_R10: ctx, UC_ARM_REG_SP: stack + 0xf000,
                 UC_ARM_REG_FPEXC: 1 << 30}
    if loaded.image.size(narm_image.FAST_DATA):
        registers[UC_ARM_REG_R11] = fast_data
    result, executed, cycles = machine.execute(loaded.entry & ~1, stop, table, registers, count=count)
    return result, executed, cycles, len(text_bytes) + len(fast_text_bytes)


def run_gcc(arm_bin: Path, source: Path, flags: list[str], work: Path, objdump: str, count=True):
    from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_FPEXC
    gcc, objcopy, nm = tool(arm_bin, "gcc"), tool(arm_bin, "objcopy"), tool(arm_bin, "nm")
    script = work / "bench.ld"
    script.write_text(LINKER_SCRIPT)
    elf = work / f"{source.stem}.elf"
    run([gcc, "-mcpu=cortex-m33", "-mthumb", "-mfpu=fpv5-sp-d16", "-mfloat-abi=softfp",
         *flags, "-ffp-contract=off", "-ffreestanding", "-fno-builtin", "-fno-tree-loop-distribute-patterns",
         "-nostdlib", "-nostartfiles", "-T", str(script), str(source), "-o", str(elf), "-lgcc"])
    text_bin, data_bin = work / f"{source.stem}.text", work / f"{source.stem}.data"
    run([objcopy, "-O", "binary", "-j", ".text", str(elf), str(text_bin)])
    run([objcopy, "-O", "binary", "-j", ".data", str(elf), str(data_bin)])
    symbols = run([nm, str(elf)])
    main = next(int(line.split()[0], 16) for line in symbols.splitlines() if line.endswith(" main"))
    text_bytes = text_bin.read_bytes()
    code_size = len(text_bytes)
    size_out = run([tool(arm_bin, "size"), "-A", str(elf)])
    for line in size_out.splitlines():
        parts = line.split()
        if parts and parts[0] == ".text":
            code_size = int(parts[1])
    machine = Machine()
    machine.map(0x100000, len(text_bytes), text_bytes)
    machine.map(0x2000000, 0x800000, data_bin.read_bytes())
    machine.map(0x4000000, 0x10000)
    machine.map(0x3001000, 0x1000, b"\x70\x47")
    table = disassemble(objdump, text_bytes, 0x100000) if count else {}
    result, executed, cycles = machine.execute(main, 0x3001000, table,
                                               {UC_ARM_REG_SP: 0x4000000 + 0xf000, UC_ARM_REG_FPEXC: 1 << 30},
                                               count=count)
    return result, executed, cycles, code_size


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "narmcc.exe")
    parser.add_argument("--arm-bin", type=Path, default=DEFAULT_ARM)
    parser.add_argument("--level", type=int, default=3, help="NARMCC optimization level")
    parser.add_argument("--gcc-flags", default="-O2")
    parser.add_argument("--only", action="append", help="Run only the named kernel(s)")
    parser.add_argument("--narmcc-flags", default="", help="Extra NARMCC options, e.g. --preemptive")
    args = parser.parse_args()
    NARMCC_FLAGS[:] = args.narmcc_flags.split()
    objdump = tool(args.arm_bin, "objdump")
    kernels = sorted(BENCH.glob("*.c"))
    if args.only:
        kernels = [k for k in kernels if k.stem in args.only]
    rows, failures = [], 0
    with tempfile.TemporaryDirectory(prefix="narmcc-bench-") as temp:
        work = Path(temp)
        for kernel in kernels:
            try:
                g = run_gcc(args.arm_bin, kernel, args.gcc_flags.split(), work, objdump)
                n = run_narmcc(args.compiler.resolve(), kernel, args.level, work, objdump)
            except Exception as error:  # report and continue
                print(f"{kernel.stem:12s} ERROR {str(error).strip().splitlines()[-1][:150]}")
                failures += 1
                continue
            ok = g[0] == n[0]
            if not ok:
                failures += 1
            rows.append((kernel.stem, ok, g, n))
            print(f"{kernel.stem:12s} {'ok ' if ok else 'BAD'} result={n[0]:#x}"
                  f"{'' if ok else f' (gcc {g[0]:#x})'}  instr {n[1]:>9} vs {g[1]:>9} ({n[1]/g[1]:5.2f}x)"
                  f"  cycles {n[2]:>9} vs {g[2]:>9} ({n[2]/g[2]:5.2f}x)  text {n[3]:>6} vs {g[3]:>6} ({n[3]/g[3]:5.2f}x)",
                  flush=True)
    if rows:
        geo = lambda index: math.exp(sum(math.log(r[3][index] / r[2][index]) for r in rows) / len(rows))
        print(f"\ngeomean NARMCC/GCC: instructions {geo(1):.2f}x  cycles {geo(2):.2f}x  text {geo(3):.2f}x"
              f"  ({len(rows)} kernels, NARMCC -O{args.level} {args.narmcc_flags} vs GCC {args.gcc_flags})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
