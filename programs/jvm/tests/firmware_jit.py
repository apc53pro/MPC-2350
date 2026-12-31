"""Exercise the real Thumb firmware service in the linked Arduino ELF.

Build the firmware first. Run python tests/firmware_jit.py [path to .elf].
The Arm TTT probe, banked MPU registers and XIP maintenance alias are modeled here. The
context checks, allocation bounds, copies, barriers and IRQ mask are
those in the firmware. No target or USB connection is used.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import board_emu  # noqa: F401,E402
import build_board  # noqa: E402
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE, UC_HOOK_MEM_WRITE  # noqa: E402
from unicorn import arm_const as arm  # noqa: E402

RNR, RBAR = 0xe000ed98, 0xe000ed9c
STOP, SP = 0x10000000, 0x20082000
REGS = [getattr(arm, f"UC_ARM_REG_R{i}") for i in range(13)] + [arm.UC_ARM_REG_SP, arm.UC_ARM_REG_LR]
SRAM_BYTES = 128 * 1024
# Keep the test code well away from the ELF's own PSRAM process records
# and the simulated context and data at 0x11100000 and 0x11110000.
PSRAM, EXT_SIZE = 0x11400000, 1 << 20
MAINT = 0x18000000 + PSRAM - STOP


def firmware(elf):
    """Load initialized sections by virtual address. Ask the ELF for symbols and layout."""
    def tool(name, *args):
        path = build_board.build_narm.toolchain() / f"arm-none-eabi-{name}.exe"
        return subprocess.run([path, *args], check=True, capture_output=True, text=True, errors="replace").stdout

    symbols = tool("nm", "-C", elf)

    def symbol(name):
        m = re.search(r"^([0-9a-f]+) . \(anonymous namespace\)::" + name + r"\b", symbols, re.M)
        assert m, name
        return int(m[1], 16)

    fields = ["", ".shared", ".sram_code.aligned", ".sram_code.bytes", ".sram_code.arena",
              ".data.aligned", ".data.bytes", ".psram_code.aligned", ".psram_code.bytes", ".psram_code.arena"]
    queries = [f"p/x (unsigned)&'(anonymous namespace)::processes'[0]{f}" for f in fields]
    queries.append("p/x (unsigned)&((NativeContextV1*)0)->process_handle")
    debug = tool("gdb", "-nx", "-batch", elf, *(arg for q in queries for arg in ("-ex", q)))
    addresses = [int(s, 16) for s in re.findall(r"^\$\d+ = (0x[0-9a-f]+)", debug, re.M)]
    assert len(addresses) == len(queries), debug
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M33)
    for addr, size in ((STOP, 0x100000), (0x11000000, 0x800000), (0x20000000, 0x82000), (0xe000e000, 4096)):
        cpu.mem_map(addr, size)
    cpu.mem_map(MAINT, EXT_SIZE)
    image = elf.read_bytes()
    for size, at, offset in re.findall(r"^\s*\d+ \.(?:text|data)\s+(\w+)\s+(\w+)\s+\w+\s+(\w+)", tool("objdump", "-h", elf), re.M):
        i = int(offset, 16)
        cpu.mem_write(int(at, 16), image[i:i + int(size, 16)])
    return cpu, addresses, symbol


def test(elf):
    cpu, fields, symbol = firmware(elf)
    (proc, shared, aligned, allocated, arena, data_start, data_size,
     ext, ext_bytes, ext_arena, handle) = fields
    region = symbol("narm_fast_sram_storage")
    start = region
    end, context, data = start + SRAM_BYTES, 0x11100000, 0x11110000
    peer = end + 0x1000
    source, args = data + 0x100, data + 0x20
    invoke = symbol("api_invoke")
    ready, active = symbol("mpu_ready"), symbol("active_process")

    def put(where, *values):
        cpu.mem_write(where, struct.pack(f"<{len(values)}I", *values))

    put(active, proc)
    put(shared, context)
    put(context + handle, proc)
    put(aligned, region)
    put(allocated, end - region)
    put(arena, symbol("narm_fast_sram_arena"))
    put(ext, PSRAM)
    put(ext_bytes, EXT_SIZE)
    put(ext_arena, symbol("narm_psram_arena"))
    put(data_start, data)
    put(data_size, 4096)
    cpu.mem_write(ready, b"\1")
    cpu.mem_write(start, b"S" * SRAM_BYTES)
    cpu.mem_write(PSRAM, b"X" * 4096)
    cpu.mem_write(peer, b"P" * SRAM_BYTES)
    cpu.mem_write(source, bytes(range(256)) * 8)
    # Two private RX regions, one writable region and a gate. The peer
    # is physically present in the same arena but absent from this MPU.
    rx = region | 6
    banks = {0: STOP | 6, 2: rx, 3: data | 3, 4: PSRAM | 6, 6: context | 7}
    original = banks.copy()
    selected = 6
    changes, stores, maintenance = [], [], []
    put(RNR, selected, banks[selected])
    code_slot, data_end = 2, data + 4096

    def probe(at):
        if region <= at < end:
            return 0x50000 | code_slot
        if PSRAM <= at < PSRAM + EXT_SIZE:
            return 0x50004
        if data <= at < data_end:
            return 0xd0003
        if STOP <= at < STOP + 4096:
            return 0x50000
        return 0

    def instruction(uc, pc, size, _):
        # TTT Rd,Rn. Unicorn has no model of the RP2350's MPU.
        lo, hi = struct.unpack("<HH", uc.mem_read(pc, 4))
        if lo & 0xfff0 == 0xe840 and hi & 0xf0ff == 0xf040:
            uc.reg_write(REGS[hi >> 8 & 15], probe(uc.reg_read(REGS[lo & 15])))
            uc.reg_write(arm.UC_ARM_REG_PC, (pc + 4) | 1)

    def write(uc, access, at, size, value, _):
        nonlocal selected
        if at == RNR:
            assert uc.reg_read(arm.UC_ARM_REG_PRIMASK) == 1
            selected = value
            put(RBAR, banks[value])
        elif at == RBAR:
            assert uc.reg_read(arm.UC_ARM_REG_PRIMASK) == 1 and selected in (2, 4)
            banks[selected] = value
            changes.append(value)
        elif PSRAM <= at < PSRAM + EXT_SIZE:
            assert selected == 4 and banks[4] == PSRAM | 1
            assert uc.reg_read(arm.UC_ARM_REG_PRIMASK) == 1
            stores.append(at)
        elif MAINT <= at < MAINT + EXT_SIZE:
            assert banks[4] == PSRAM | 6 and size == 1
            maintenance.append(at)
        elif region <= at < peer + SRAM_BYTES:
            assert start <= at <= end - size and banks[2] == region | 1
            assert uc.reg_read(arm.UC_ARM_REG_PRIMASK) == 1
            stores.append(at)
        elif 0xe000e000 <= at < 0xe000f000:
            raise AssertionError(f"unexpected system register write at {at:#x}")

    cpu.hook_add(UC_HOOK_CODE, instruction)
    cpu.hook_add(UC_HOOK_MEM_WRITE, write)
    cases = 0

    def check(to=start, src=source, size=4, vector=args, words=3, ctx=context, ok=False, mask=0):
        nonlocal cases
        changes.clear()
        stores.clear()
        maintenance.clear()
        put(args, to, src, size)
        external = PSRAM <= to < PSRAM + EXT_SIZE
        target = PSRAM if external else region
        before = bytes(cpu.mem_read(region, end - region))
        expected = bytearray(before)
        if ok and not external:
            expected[to - region:to - region + size] = cpu.mem_read(src, size)
        saved = banks.copy()
        for reg, v in zip(REGS, (ctx, 0x14, vector, words)):
            cpu.reg_write(reg, v)
        cpu.reg_write(arm.UC_ARM_REG_SP, SP)
        cpu.reg_write(arm.UC_ARM_REG_LR, STOP | 1)
        cpu.reg_write(arm.UC_ARM_REG_PRIMASK, mask)
        cpu.emu_start(invoke | 1, STOP, count=30000)
        assert cpu.reg_read(arm.UC_ARM_REG_PC) == STOP
        result = cpu.reg_read(REGS[0])
        assert result == (0 if ok else 0xfffffffe), (cases, hex(result), ok)
        assert cpu.reg_read(arm.UC_ARM_REG_PRIMASK) == mask and selected == 6 and banks == saved
        assert cpu.mem_read(region, len(before)) == expected and cpu.mem_read(peer, SRAM_BYTES) == b"P" * SRAM_BYTES
        assert changes == ([target | 1, target | 6] * ((size + 127) // 128) if ok else [])
        assert stores == (list(range(to, to + size, 4)) if ok else [])
        if ok and external:
            assert cpu.mem_read(to, size) == cpu.mem_read(src, size)
            lines = range((to - PSRAM) & ~7, to - PSRAM + size, 8)
            assert maintenance == [MAINT + offset + op for op in (3, 2) for offset in lines]
        else:
            assert not maintenance
        cases += 1

    check(ok=True)
    check(end - 2048, size=2048, ok=True, mask=1)
    check(start + 20, size=132, ok=True)
    # Loaded functions and zero-filled space have identical write semantics.
    check(vector=0, words=0)
    check(start + 8192, size=2048, ok=True)
    check(start + 96 * 1024 - 4, size=8, ok=True)
    check(PSRAM, size=2048, ok=True)
    check(PSRAM + 4, size=136, ok=True, mask=1)
    check(PSRAM + EXT_SIZE - 4, ok=True)
    for address in (PSRAM - 4, PSRAM + 1, PSRAM + EXT_SIZE - 4, PSRAM + EXT_SIZE):
        check(address, size=8)
    for size in (0, 2, 7, 2052, 0xfffffffc):
        check(PSRAM, size=size)
    check(PSRAM, src=start)
    check(start, src=PSRAM)
    for field in (ext_arena, ext_bytes, ext):
        old = bytes(cpu.mem_read(field, 4))
        put(field, 0)
        check(PSRAM)
        cpu.mem_write(field, old)
    banks[4] = PSRAM | 7
    check(PSRAM)
    banks[4] = PSRAM | 6
    for address in (0, 0xfffffffc, STOP, data, start - 4, start + 2, end - 4, end, peer):
        check(address, size=8)
    for address in (0, 0xfffffffc, STOP, region, start, peer, context, source + 1, data + 4092):
        check(src=address, size=8)
    for size in (0, 2, 7, 2052, 0xfffffffc):
        check(size=size)
    for vector in (0, 0xfffffffc, peer, context, data + 1, data + 4088):
        check(vector=vector)
    for words in (0, 2, 4, 0x40000003):
        check(words=words)
    check(ctx=context + 4)
    check(ctx=0)
    for field, value in ((active, 0), (ready, 0), (arena, 0), (allocated, 2), (aligned, STOP)):
        old = bytes(cpu.mem_read(field, 4))
        put(field, value)
        check()
        cpu.mem_write(field, old)
    code_slot = 0
    check()
    code_slot = 2
    data_end = source + 4
    check(size=8)
    data_end = data + 4096
    banks[2] = region | 7
    check()
    banks[2] = rx
    assert banks == original
    # Switch the active process. A stale caller must lose access even if
    # the bytes are still mapped. Restore the caller and publish again.
    put(active, proc + 0x8000)
    check()
    check(PSRAM)
    check(vector=0, words=0)
    put(active, proc)
    check(end - 4, ok=True)
    print(f"{cases} firmware publication cases passed")

    # Connect two M33s in the test process. The program emulator places
    # code at 0x20000000, where the firmware itself lives in the ELF.
    # Translate cache offsets between the two address spaces, and execute
    # only the bytes actually returned from the firmware's two code tiers.
    import board_tests as board
    board.java_tests.compile_java()
    for name in ("Calls", "Throwing", "Arrays2"):
        expected = board.board("-Xtest -Xjit=0 " + name)
        board.ends(expected, 0)
        vm = board.board("-Xtest -Xjit=1 " + name)

        def publish(pointer, words):
            assert words == 3 and vm._contains(pointer, 12)
            to, src, size = vm._args(pointer, words)
            assert vm._contains(src, size) and 0 < size <= 2048
            if PSRAM <= to <= PSRAM + EXT_SIZE - size:
                at = to
            else:
                at = start + to - vm.code_base
                assert start <= at <= end - size
            cpu.mem_write(source, bytes(vm.uc.mem_read(src, size)))
            check(at, size=size, ok=True)
            vm.uc.mem_write(to, bytes(cpu.mem_read(at, size)))
            vm.uc.ctl_remove_cache(to, to + size)
            vm.code_writes += 1
            return 0

        vm._code_write = publish
        board.ends(vm, 0)
        assert vm.log == expected.log and vm.code_writes
        print(f"{name} passed through {vm.code_writes} firmware publications")


if __name__ == "__main__":
    test(Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT.parents[2] / "build-resource-development/MPC-2350_Firmware.ino.elf")
