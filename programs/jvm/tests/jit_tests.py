"""JIT differential and isolation tests for java.narm.

python tests/jit_tests.py                 # focused smoke, fault and pressure tests
python tests/jit_tests.py --full          # plus Java 8 suite, random methods, handoffs and counts
python tests/jit_tests.py --bench         # just the instruction comparisons
python tests/jit_tests.py --pressure      # slow, with 24 frames and moving pages
"""
import argparse
import random
import re
import struct
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed

import board_tests as B
from board_emu import narm_emu as N
from unicorn import UC_PROT_EXEC, UC_PROT_WRITE, UcError
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_LR

OUT = B.build_board.OUT / "jit"
SOURCE = B.ROOT / "tests/jit"
JDK = B.build_pc.JDK / "bin"
STATS = r"jit: (\w+) (\d+) methods (\d+) bytes (\d+) entries (\d+) evictions (\d+) refused (\d+) failures"
CACHE = (r"jit cache: (\d+) K?B PSRAM, (\d+) K?B SRAM, (\d+) PSRAM runs, (\d+) SRAM runs, "
         r"(\d+) promotions (\d+) bytes, (\d+) demotions")


def prepare():
    B.build_board.build_java(B.build_board.OUT / "java.narm")
    B.java_tests.compile_java()
    OUT.mkdir(exist_ok=True)
    B.build_pc.run(JDK / "javac", "-g", "-d", OUT, B.ROOT / "tests/java/T.java", *SOURCE.glob("*.java"))


def oracle(name, args):
    return subprocess.check_output([JDK / "java", "-Xint", "-cp", OUT, name, *args], text=True)


def run(name="Compiled", settings="-Xjit=1", args=(), expected=None, **opts):
    expected = oracle(name, args) if expected is None else expected
    command = " ".join(("-Xstats -Xtest", settings, name, *args))
    b = B.board(command, files={"/java/classes": OUT}, seconds=300, **opts)
    b.symbols = {}  # counting instructions does not need to attribute them to C functions
    B.ends(b, 0)
    got = b.log.split("[stats]")[0]
    assert got == expected, (command, expected[-350:], got[-350:])
    m = re.search(STATS, b.log)
    assert m, b.log[-600:]
    state, methods, size, entries, evicted, refused, failed = m.groups()
    cache = re.search(CACHE, b.log)
    assert cache, b.log[-750:]
    external, fast, slow_runs, fast_runs, promotions, promoted_bytes, demotions = map(int, cache.groups())
    assert external <= (1024 if "KB PSRAM" in cache[0] else 1 << 20)
    assert fast <= (96 if "KB SRAM" in cache[0] else 96 << 10) and demotions <= promotions
    assert slow_runs + fast_runs >= int(entries), b.log[-750:]
    if opts.get("refuse_write"):
        assert state == "off" and failed == "1" and b.code_writes + 1 == opts["refuse_write"], b.log
    elif ("-Xjit=0" in settings or b.api_minor < 26 or
          (not b.code_sram and (not b.code_psram or "-Xjit-psram=0" in settings))):
        assert state == "off" and not b.code_writes and entries == "0", b.log
        assert not any(map(int, cache.groups()))
    else:
        assert state == "on" and int(methods) and int(entries) and failed == "0", b.log
        assert int(size) + promoted_bytes == b.code_bytes and b.code_writes >= int(methods) + promotions
        if b.code_psram and "-Xjit-psram=0" not in settings:
            assert b.psram_base and slow_runs and b.psram_bytes == int(size) and b.sram_bytes == promoted_bytes
            if not b.code_sram:
                assert not (fast or fast_runs or promotions or b.sram_bytes)
        else:
            assert not (external or slow_runs or promotions or b.psram_bytes)
            assert fast_runs and b.sram_bytes == int(size)
    return b


def isolation():
    b = B.board()
    b._setup()
    base, uc, src = b.code_base, b.uc, b.data + 64
    ptr = b.data
    uc.reg_write(UC_ARM_REG_R0, N.CONTEXT)
    assert b._do_invoke(0x14, 0, 0) == -2
    psram, psram_end = b.psram_base, b.psram_end
    assert b._args(b.address("jit_psram_start"), 1) == (psram,) and psram
    assert b._args(b.address("jit_sram_start"), 1) == (base,) and base
    hot = b.loaded.placement[B.board_emu.CODE_SRAM_PREFER]
    assert hot == base + 96 * 1024 and b.code_end >= hot + 4
    assert uc.mem_read(base, hot - base) == bytes(hot - base)
    assert uc.mem_read(psram, psram_end - psram) == bytes(1 << 20)
    for lo, hi, rights in uc.mem_regions():
        assert not (rights & UC_PROT_WRITE and rights & UC_PROT_EXEC), (hex(lo), hex(hi))
    before = bytes(uc.mem_read(base, b.code_end - base))
    for to, source, size in ((base - 4, src, 4), (base, src, 0), (base, src, 2052), (base, src, 2),
                             (base, base, 4), (base, 0xfffffffc, 12), (base, src + 2, 4), (base + 1, src, 4),
                             (base, N.CONTEXT, 4), (b.code_end - 4, src, 8), (N.STUBS, src, 4),
                             (b.code_end + 4096, src, 4), (b.text, src, 4), (b.data, src, 4),
                             (base - 32, src, 4), (psram - 4, src, 4), (psram_end - 4, src, 8),
                             (psram_end, src, 4), (psram + 2, src, 4), (psram, src, 2052),
                             (psram, base, 4), (base, psram, 4), (psram, psram, 4)):
        uc.mem_write(ptr, struct.pack("<III", to, source, size))
        assert b._do_invoke(0x14, ptr, 3) == -2
    uc.mem_write(ptr, struct.pack("<III", base, src, 4))
    for a, n in ((ptr, 0), (ptr, 2), (ptr, 4), (ptr + 1, 3), (0xfffffffc, 3)):
        assert b._do_invoke(0x14, a, n) == -2
    uc.reg_write(UC_ARM_REG_R0, N.CONTEXT + 4)
    assert b._do_invoke(0x14, ptr, 3) == -2
    assert b._do_invoke(0x14, 0, 0) == -2
    assert uc.mem_read(base, len(before)) == before

    def publish(code):
        uc.reg_write(UC_ARM_REG_R0, N.CONTEXT)
        uc.mem_write(src, code)
        assert b._do_invoke(0x14, ptr, 3) == 0
        uc.reg_write(UC_ARM_REG_LR, N.STOP | 1)

    # This isolated instance can also overwrite a loaded native function.
    for at in (psram, psram_end - 4, hot, base):
        uc.mem_write(ptr, struct.pack("<III", at, src, 4))
        for n in (17, 41):
            publish(bytes([n, 0x20, 0x70, 0x47]))  # movs r0,#n ; bx lr
            uc.emu_start(at | 1, N.STOP, count=8)
            assert uc.reg_read(UC_ARM_REG_R0) == n
    # Hardware-enforced rights of the guest, independent of service checks.
    publish(b"\x01\x60\x70\x47")  # str r1,[r0] ; bx lr
    for pc, dest in ((base, base), (base, psram), (base, N.CONTEXT), (base, b.text), (src, src)):
        uc.reg_write(UC_ARM_REG_R0, dest)
        try:
            uc.emu_start(pc | 1, N.STOP, count=4)
        except UcError as err:
            assert ("FETCH_PROT" if pc == src else "WRITE_PROT") in str(err), err
        else:
            raise AssertionError(f"protection missing for {pc:#x} -> {dest:#x}")
    print("RX, NX, service bounds, replacement and guest faults passed", flush=True)


def focused():
    isolation()
    expected = oracle("Compiled", [])
    for flags, opts in [
        ("-Xjit=0", {}), ("", {}), ("-Xjit=1", {}),
        ("-Xjit=1", dict(code_sram=False, code_psram=False)), ("-Xjit=1", dict(code_psram=False)),
        ("-Xjit=1 -Xjit-psram=0", dict(code_sram=False)),
        ("-Xjit=1 -Xjit-psram=0", {}),
        ("-Xjit=1", dict(code_sram=False)), ("-Xjit=1", dict(refuse_write=1)),
        ("-Xjit=1", dict(refuse_write=3)), ("-Xjit=1 -Xjit-cache=2K", {}),
        ("-Xjit=1 -Xjit-cache=2K", dict(code_psram=False)),
        ("-Xjit=1 -Xjit-cache=2K -Xjit-psram=2K", {}),
        ("-Xjit=1 -Xjit-cache=2K -Xstore=0", {}),
        ("-Xjit=1 -Xframes=24 -Xstore=0 -Xshake -Xgc-always", {}),
    ]:
        b = run(settings=flags, expected=expected, **opts)
        m = re.search(STATS, b.log)
        cache = tuple(map(int, re.search(CACHE, b.log).groups()))
        if "cache=" in flags:
            assert cache[1] == 2, cache
            if not b.code_psram or "-Xjit-psram=2K" in flags:
                assert int(m[5]) > 1 and int(m[6]) > 0
            else:
                assert cache[0] == 1024 and cache[2] > 0, cache
        if "shake" in flags:
            assert b.reads and b.writes and re.search(r"collections: [1-9]", b.log), b.log
        if flags == "-Xjit=1" and not opts:
            assert re.search(r"[1-9]\d* yields", b.log)
            assert cache[:2] == (1024, 96) and all(cache[2:6]), cache
        print(flags or "default", opts, m[0], flush=True)
    # Force repeated moves at a limit below the combined size of the
    # arithmetic methods. The larger run also exercises compiled callers.
    expected_cycle = oracle("CacheCycle", ())
    for limit in (256, 768):
        b = run("CacheCycle", f"-Xjit=1 -Xjit-cache={limit}", expected=expected_cycle)
        if limit == 256:
            cache = re.search(CACHE, b.log)
            assert int(cache[5]) > 1 and int(cache[7]) > 0, b.log[-750:]
    # Count the same original bytecodes including the one on which a
    # compiled exception guard returns control to the interpreter.
    counts = []
    for mode in (0, 1):
        b = run(settings=f"-Xjit={mode} -Xcount", expected=expected)
        counts.append(re.findall(r"^\[count\] op .*", b.log, re.M))
    assert counts[0] and counts[0] == counts[1]
    print("Bytecode counts match", flush=True)
    for setting in ("-Xjit=65535", "-Xjit-cache=255", "-Xjit-cache=97K", "-Xjit-psram=255",
                    "-Xjit-psram=1025K", "-Xjit-exit=3001"):
        b = B.board(setting + " Hello")
        B.ends(b, 2)
        assert "a number from" in b.log and not b.code_writes
    b = B.board("-Xtest -Xjit=1 Loops a b c d e f", files={"/java/classes": OUT},
                tick=1000, happens={500_000: 3}, seconds=30)
    assert b.run() == 1 and b.code_writes, b.log
    print("Host close interrupted a compiled infinite loop", flush=True)
    b = B.board("-Xstats -Xjit=1 -Xjit-cache=2K -Xjit-psram=2K Turns", files={"/java/classes": OUT}, seconds=120)
    B.ends(b, 0)
    assert b.log.split("[stats]")[0] == oracle("Turns", ())
    assert int(re.search(STATS, b.log)[5]) and re.search(r"[1-9]\d* yields", b.log)
    print("Nested waits, collections and cache recycling passed", flush=True)


def bench():
    for j, name in enumerate(("integers", "static calls", "fields and arrays")):
        pair = []
        for threshold in (0, 200):
            counts = []
            for extra in (0, 1):
                args = ["a"] * (2 * j + extra)
                b = run("Loops", f"-Xjit={threshold}", args, count=True)
                counts.append(b.instructions)
            pair.append((counts[1] - counts[0]) / 10000)
        print(f"{name}: {pair[0]:.2f} -> {pair[1]:.2f} ARM instructions/iteration ({pair[0]/pair[1]:.2f}x)", flush=True)
        assert 0 < pair[1] < pair[0], pair


def generated():
    """2048 reproducible methods with varying live words, branches and shifts."""
    rng = random.Random(2350)
    ops = ["+", "-", "*", "^", "|", "&", "<<", ">>", ">>>", "/", "%"]
    tests = ["==", "!=", "<", "<=", ">", ">="]
    groups = []
    main = ["public class Generated { public static void main(String[] args) {"]
    for g in range(32):
        path = OUT / f"Group{g}.java"
        groups.append(path)
        main.append(f"Group{g}.run();")
        methods = [f"final class Group{g} {{"]
        body = ["static void run() { int[] a = new int[129];"]
        for i in range(64):
            def expr(a, b):
                op = rng.choice(ops)
                if op in ("/", "%"):
                    b = f"({b} | 1)"
                return f"({a} {op} {b})"
            x, y = rng.getrandbits(32), rng.getrandbits(32)
            word = expr(expr("x", "y"), expr("y", "x"))
            wide = expr(expr("z", "x"), expr("z", "y"))
            cast = rng.choice(["int", "char", "short", "byte"])
            typ = rng.choice(["float", "double"])
            real = rng.choice(["+", "-", "*", "/", "%"])
            methods.append(f"""static int f{i}(int x, int y, int[] a) {{
                long z = ((long)x << 32) ^ y;
                for (int j = 0; j < 5; ++j) {{
                    z = {wide};
                    x += ({cast}){word};
                    if (x {rng.choice(tests)} y) y ^= (int)(z >>> j);
                    else y = -y + (int)z;
                    {typ} f = ({typ})z {real} ({typ})y;
                    int at = (x ^ j) & 127;
                    a[at] += (int)f ^ (int)(long)(-f);
                    x ^= a[at] + y;
                }}
                return x ^ y ^ (int)z;
            }}""")
            body.append(f"T.i(f{i}(0x{x:08x}, 0x{y:08x}, a));")
        path.write_text("\n".join(methods + body + ["}}"]), encoding="ascii")
    source = OUT / "Generated.java"
    source.write_text("\n".join(main + ["}}"]), encoding="ascii")
    B.build_pc.run(JDK / "javac", "-g:none", "-cp", OUT, "-d", OUT, source, *groups)
    expected = oracle("Generated", [])
    assert len(expected.splitlines()) == 2048
    run("Generated", "-Xjit=0", expected=expected)
    b = run("Generated", "-Xjit=1", expected=expected)
    m = re.search(STATS, b.log)
    assert int(m[2]) >= 2048 and int(m[5]) > 1, m[0]
    print("2048 generated methods match interpreter and Java 8", m[0], flush=True)


def handoffs():
    expected = oracle("Loops", [])
    for offset in range(1, 33):
        run("Loops", f"-Xjit=1 -Xjit-exit={offset}", expected=expected)
    print("32 forced exit settings passed", flush=True)


def compare(name):
    b = B.same_as_java(name, settings="-Xjit=1")
    assert b.code_writes, name
    return name


def java_suite():
    names = sorted(B.java_names(), key=lambda n: n not in ("Handles", "Library", "Sites", "Numbers"))
    with ProcessPoolExecutor(6) as pool:
        for job in as_completed([pool.submit(compare, n) for n in names]):
            print(job.result(), flush=True)
    print(f"{len(names)} Java tests matched with -Xjit=1")


def pressure():
    # Keep the full library start-up for tests involving threads and lambdas.
    for name in ("Hello", "Lambdas", "Threads", "Board", "Deep", "Calls"):
        b = B.same_as_java(name, settings="-Xjit=1 -Xframes=24 -Xshake", swapping=True, seconds=600)
        assert b.code_writes, name
        print("24 frames", name, flush=True)
    # The early T output methods avoid collecting and shuffling the entire
    # print stream machinery on every printed number.
    stress = "-Xtest -Xframes=24 -Xstore=128K -Xshake -Xgc-always"
    for name in ("Numbers", "Flow", "Calls", "Init", "Arrays2", "Throwing", "Objects",
                 "OddJsr", "OddStack", "OddWide", "OddFar", "Deep"):
        b = B.same_as_java(name, settings=stress + " -Xjit=1", swapping=True, seconds=2400)
        assert b.code_writes, name
        print("24 frames, collect on every allocation", name, flush=True)
    # Early startup intentionally omits the library's uncaught-exception
    # formatting. Check that diagnostic directly against the board interpreter.
    logs = []
    for mode in (0, 1):
        b = B.board(f"{stress} -Xjit={mode} OddBig", seconds=120)
        B.ends(b, 1)
        logs.append(b.log)
    assert logs[0] == logs[1] and "ArithmeticException" in logs[0] and b.code_writes
    print("24 frames, early uncaught exception passed")


def main():
    parser = argparse.ArgumentParser()
    for flag in ("full", "bench", "java", "random", "exits", "pressure"):
        parser.add_argument("--" + flag, action="store_true")
    args = parser.parse_args()
    prepare()
    if not any(vars(args).values()) or args.full:
        focused()
    if args.full or args.bench:
        bench()
    if args.full or args.exits:
        handoffs()
    if args.full or args.random:
        generated()
    if args.full or args.java:
        java_suite()
    if args.pressure:
        pressure()


if __name__ == "__main__":
    main()
