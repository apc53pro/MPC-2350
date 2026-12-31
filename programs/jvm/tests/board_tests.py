"""Runs java.narm in the emulator: python tests/board_tests.py [part of a name ...]"""
import hashlib
import os
import re
import shutil
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from functools import partial
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]
import numpy as np  # noqa: E402
import board_emu  # noqa: E402
import board_report  # noqa: E402
import build_board  # noqa: E402
import make_world  # noqa: E402
import build_pc  # noqa: E402
import error_tests  # noqa: E402
import feature_tests  # noqa: E402
import game_tests  # noqa: E402
import gl_tests  # noqa: E402
import java_tests  # noqa: E402
import sound_tests  # noqa: E402

CARD = {"/java/classes": java_tests.CLASSES}
SMALL = "-Xstore=0 -Xframes=64 -Xnursery=8 -Xfast=10 "
STACK_LEFT = 6 * 1024


def board(run="-cp /java/classes Hello", **options):
    image, symbols = build_board.built()
    return board_emu.Board(image, symbols, run=run, files={**CARD, **options.pop("files", {})}, **options)


def check(condition, *seen):
    if not condition:
        raise AssertionError(" ".join(map(str, seen)))


def ends(b, status):
    got = b.run()
    check(got == status, f"status {got}, wanted {status}:", b.log[-1500:])
    used, most = b.stack_used(), build_board.STACK - STACK_LEFT
    check(used <= most, f"{used} bytes of C stack used, at most {most} are allowed")
    check(board_emu.SWAP not in b.files, "the swap file is still on the card")


HELLO = "hello\nto errors\nexit 0\n"


def test_hello():
    b = board()
    ends(b, 0)
    check(b.log == HELLO, repr(b.log))
    check(not b.library_calls, b.library_calls, "calls for files of the library")
    check(b.reserved is None and not b.swap_most and not b.writes, "Hello initialized swap")


def test_lazy_swap():
    # Even a mark written and removed before exit would change swap_most.
    for api in (22, 23, 24, 25, 26):
        b = board("-Xstats Hello", api_minor=api)
        ends(b, 0)
        check(b.reserved is None and not b.swap_most and not b.writes and not b.reads, b.log)
        check(stats(b, "swap file") == "none", b.log)
        check(stats(b, "store") == "0 pages squeezed 0 ms, 0 brought back 0 ms", b.log)
        check(stats(b, "jit cache").startswith(f"{1024 if api >= 26 else 0} KB PSRAM,"), b.log)


def test_hello_odd():
    b = board(data=board_emu.DATA + 32)
    ends(b, 0)
    check(b.log == HELLO, repr(b.log))


def test_hello_args():
    b = board("-cp /java/classes  Hello one two three\r\nthe rest of the file\r\n")
    ends(b, 0)
    check(b.log == "hello\none\ntwo\nthree\nto errors\nexit 0\n", repr(b.log))


def test_hello_small():
    b = board(SMALL + "Hello")
    ends(b, 0)
    check(b.log == HELLO, repr(b.log))
    check(b.swap_most > 0 and b.reads > 0, "the swap file was not used")


def test_empty_run():
    b = board("\n")
    ends(b, 2)
    check("/java/run.txt" in b.log and "-cp /java/classes Hello" in b.log, repr(b.log))


def test_bad_run():
    b = board("-Xbad Hello")
    ends(b, 2)
    check(b.log == "java: unknown option -Xbad\nexit 2\n", repr(b.log))


def test_notepad_run():
    b = board("\ufeffHello")                        # Notepad may put a mark before the text
    ends(b, 0)
    check(b.log == HELLO, repr(b.log))


def test_long_run():
    b = board("Hello " + "x" * 1000)
    ends(b, 2)
    check("longer than 1000" in b.log, repr(b.log))


def test_time():
    b = board()
    ends(b, 0)
    last = 0
    for start in (10_000_000, 4_294_000_000, 8_589_000_000, 40 * 86_400_000_000, 55 * 86_400_000_000, 95 * 86_400_000_000):     # the counters wrap after 71 minutes and 49 days
        for step in range(0, 3_000_000, 599_999):
            now = start + step
            got = b.nanos(now)
            check(last < got and abs(got // 1000 - now) < 1000, f"{got} ns at {now} us, after {last}")
            last = got


def test_room():
    info = build_board.build_java(build_board.OUT / "java.narm")
    flash = info.flash + info.sram + info.assets
    check(flash < 7.4 * 2**20, "flash", flash)
    check(info.data + info.bss + build_board.STACK < 7000 * 1024, "data", info.data + info.bss)
    on_chip = (info.rx_sram + info.sram + 31 & ~31) + (info.fast + 31 & ~31)
    check(on_chip <= 364 * 1024, "on-chip including the JIT cache", on_chip)
    fmt = board_emu.narm_emu.narm_image
    image = fmt.NarmImage((build_board.OUT / "java.narm").read_bytes())
    check(image.api_minor == 26, "RAM code requires API 1.26")
    for kind, name, capacity in ((fmt.CODE_SRAM, "jit_sram_start", 96 * 1024),
                                 (fmt.CODE_PSRAM, "jit_psram_start", 1024 * 1024)):
        section = image.section(kind)
        check(section.flags == board_emu.SECTION_FLAG_OPTIONAL and not section.file_bytes and
              section.memory_bytes == capacity, "invalid RAM code reservation", section)
        patch, offset = info.symbols[name]
        check(fmt.Relocation(offset, 0, patch, kind, fmt.RELOC_ADDRESS) in image.relocations,
              "missing base pointer relocation", name)
    # Allow for the stack falling back to PSRAM.
    needed = (image.data_block_bytes + 31 & ~31) + (image.stack_bytes + 31 & ~31) + info.rx_psram
    check(needed <= 8128 * 1024, "PSRAM including executable JIT", needed)


def same_as_java(name, settings="", swapping=False, more=(), seconds=300, **options):
    """The program's text, in any order of lines (the log mixes both streams), and its status are real Java's."""
    from run_tests import execute
    source = "" if name in java_tests.ODD else (ROOT / f"tests/java/{name}.java").read_text("utf-8")
    args = swapping and java_tests.first_line(source, "swapping") or java_tests.first_line(source, "smaller") or java_tests.first_line(source, "args")
    with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
        code, out, err = java_tests.expected(name, folder, execute, args, java_tests.first_line(source, "reference"))
    b = board(" ".join([*java_tests.first_line(source, "settings"), settings, name, *args]), seconds=seconds, **options)
    ends(b, code)
    want, got = sorted(java_tests.steady(source, out + err + f"exit {code}").split("\n")), sorted(java_tests.steady(source, b.log.rstrip("\n")).split("\n"))
    want = sorted([w for w in want if w] + list(more))
    got = [g for g in got if g]
    check(want == got, "missing:", [w for w in want if w not in got][:6], "not expected:", [g for g in got if g not in want][:6])
    return b


def feature(name):
    """docs/milestone3-features.txt; the work folder's files lie in /java, where the program runs."""
    from run_tests import execute
    with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
        code, out, err = feature_tests.wanted(name, Path(folder), execute)
    work = feature_tests.FOLDER / "work"
    files = {f"/java/{p.relative_to(work).as_posix()}": p.read_bytes() for p in work.rglob("*") if p.is_file()}
    b = board("-cp /java/classes Probe", files={**files, "/java/classes": feature_tests.FOLDER / name}, seconds=300)
    ends(b, code)
    want, got = sorted((out + err + f"exit {code}").split("\n")), sorted(b.log.rstrip("\n").split("\n"))
    check([w for w in want if w] == [g for g in got if g], "wanted", want, "got", got)


def java_names():
    return java_tests.ODD + [s.stem for s in sorted(ROOT.glob("tests/java/*.java")) if s.stem not in java_tests.SPECIAL and "void main(" in s.read_text("utf-8")]


def swaps(name):
    b = same_as_java(name, SMALL, swapping=True)
    check(b.writes > 10 and b.reads > 10, "hardly any swapping:", b.writes, b.reads)


def chain(count):
    """A program that uses a class with so many classes above it."""
    folder = build_board.OUT / f"chain{count}"
    source = folder / "Chain.java"
    text = f"""public class Chain {{
    public static void main(String[] args) {{
        for (int i = 0; i < 2; ++i) {{
            try {{ System.out.println(new C{count}().x()); }} catch (StackOverflowError e) {{ System.out.println("too deep"); }}
        }}
        System.out.println(new Other());
    }}
}}
class Other {{ public String toString() {{ return "other"; }} }}
class C0 {{ int x() {{ return 7; }} }}
""" + "".join(f"class C{i} extends C{i - 1} {{}}\n" for i in range(1, count + 1))
    if not source.exists() or source.read_text() != text:
        folder.mkdir(exist_ok=True)
        source.write_text(text)
        build_pc.run(build_pc.JDK / "bin/javac", "-d", folder, source)
    return board("Chain", files={"/java/classes": folder})


def test_deep_50():
    b = chain(50)
    ends(b, 0)
    check(b.log == "7\n7\nother\nexit 0\n", b.log)


def test_deep_200():
    b = chain(200)
    ends(b, 0)
    check(b.log == "too deep\ntoo deep\nother\nexit 0\n", b.log)


PAGES = ("Pages", "byte[][] all = new byte[80][]; for (int i = 0; i < 80; ++i) { all[i] = new byte[100000]; for (int k = 0; k < 100000; k += 61) all[i][k] = (byte) (i * 7 + k * (k >> 9)); } "
         "int bad = 0; for (int round = 0; round < 2; ++round) for (int i = 0; i < 80; ++i) { for (int k = 0; k < 100000; k += 61) if (all[i][k] != (byte) (i * 7 + k * (k >> 9))) ++bad; if (round == 0) all[i][5] = all[i][5]; } System.out.println(\"bad \" + bad);")
SWAPPING = "-Xstats -Xstore=0 -Xframes=100 -Xnursery=8 -Xfast=10 Pages"


def stats(b, what):
    return re.search(rf"^\[stats\] {what}: (.*)$", b.log, re.M)[1]


def test_swap_open():
    for exfat in False, True:
        b = board(SWAPPING, exfat=exfat, **printing(*PAGES))
        ends(b, 0)
        check("bad 0\n" in b.log and b.reads > 2000 and b.writes > 200, b.log, b.reads, b.writes)
        check(b.reserved == 256 << 20 and not b.gaps and not b.refused, b.reserved, b.gaps, b.refused)
        check(board_emu.SWAP not in b.path_reads and stats(b, "swap file") == "256 MB reserved, open", b.path_reads, b.log)
        check(b.saved[board_emu.SWAP][0] == b.swap_most, "the card does not know how far the file is written", b.saved, b.swap_most)


def test_swap_reserve():
    b = board(SWAPPING, space=200 << 20, **printing(*PAGES))
    ends(b, 0)
    check(b.reserved == 128 << 20 and "bad 0\n" in b.log and stats(b, "swap file") == "128 MB reserved, open", b.reserved, b.log)
    b = board(SWAPPING, space=20 << 20, **printing(*PAGES))
    ends(b, 0)
    check(b.reserved is None and "bad 0\n" in b.log and b.reads > 2000 and not b.gaps, b.reserved, b.log)
    check(re.fullmatch(r"\d+ MB, open", stats(b, "swap file")), b.log)


def test_swap_old():
    b = board(SWAPPING, api_minor=22, **printing(*PAGES))
    ends(b, 0)
    check("[files] this firmware keeps no files open\n" in b.log and "bad 0\n" in b.log and b.reads > 2000 and not b.handle_calls, b.log, b.handle_calls)
    check(re.fullmatch(r"\d+ MB, by path", stats(b, "swap file")), b.log)


def test_swap_remount():
    for exfat in False, True:
        for how in "back", "pulled":
            b = board(SWAPPING, exfat=exfat, away={400: how, 900: how, 950: how, 1500: how}, **printing(*PAGES))
            ends(b, 0)
            check("bad 0\n" in b.log and not b.away and b.mount == 4 and not b.gaps, how, exfat, b.log, b.away, b.mount)
    b = board(SWAPPING, space=20 << 20, away={900: "pulled"}, **printing(*PAGES))
    ends(b, 0)
    check("bad 0\n" in b.log and not b.away, b.log)


def test_swap_sync():
    """The card is away between a write and its SYNC: it does not know how long the file is, and the write is repeated."""
    for options in {}, {"exfat": True}, {"space": 20 << 20}:
        b = board(SWAPPING, away={("sync", n): how for n, how in ((2, "back"), (40, "pulled"), (41, "back"), (120, "pulled"), (150, "back"))}, **options, **printing(*PAGES))
        ends(b, 0)
        check("bad 0\n" in b.log and not b.away, options, b.log[-500:], b.away)


def test_swap_other():
    """Another card, with the swap file of another program or without one: it stays as it is."""
    other = bytes(range(256)) * 400
    b = board(SWAPPING, away={900: other}, **printing(*PAGES))
    check(b.run() == 2 and "java: the card was changed" in shown(b), shown(b))
    check(bytes(b.files[board_emu.SWAP]) == other, "the other card's file was changed")
    writes = printing("Slow", """java.io.RandomAccessFile f = new java.io.RandomAccessFile("/java/world.dat", "rw");
        for (int i = 1; i <= 60; ++i) { f.write(i); System.out.println("line " + i); Thread.sleep(300); }""")
    for n in 3, 8:
        b = board("Slow", away={("write", n): other}, **writes)
        check(b.run() == 2 and "java: the card was changed" in shown(b), shown(b))
        now = {p: bytes(d) for p, d in b.files.items() if isinstance(d, bytearray)}
        check(b.exchanged == now, "written to the other card:", [p for p in {*now, *b.exchanged} if now.get(p) != b.exchanged.get(p)])


def test_files_held():
    b = same_as_java("Again")
    check(not b.refused, "refused:", b.refused)
    b = same_as_java("Again", away={n: how for n, how in zip(range(20, 400, 37), ["back", "pulled"] * 9)})
    check(not b.refused and b.mount > 5, "refused:", b.refused, b.mount)
    b = same_as_java("Again", more=["[files] this firmware keeps no files open"], api_minor=22)
    check(not b.handle_calls)
    b = same_as_java("Library")
    jars = {p: n for p, n in b.path_reads.items() if p.endswith(".jar")}
    check(b.open_most <= 4 and sum(jars.values()) < b.handle_calls / 5, jars, b.handle_calls, b.open_most)


def test_card_full():
    b = board(SMALL + "Garbage less", fail=(3, 0))
    ends(b, 2)
    check(b.log.endswith("java: the swap file /java/swap.bin cannot be written: the card is full or failing\nexit 2\n"), b.log[-300:])


def test_card_pulled():
    b = board(SMALL + "Garbage less", fail=(3, -2))
    check(b.run() == 2)                     # the swap file stays on the card, of course
    check("java: the swap file /java/swap.bin cannot be written: no card (-2)" in shown(b) and "Java ended (2)" in shown(b), shown(b))


def printing(name, body):
    """A program of its own for a console test: the folder with its class."""
    text = f"public class {name} {{ public static void main(String[] args) throws Exception {{ {body} }} }}\n"
    folder = build_board.OUT / "small" / f"{name}-{hashlib.sha256(text.encode()).hexdigest()[:12]}"
    if not folder.exists():                 # made elsewhere and moved: other tests may want it at the same time
        folder.parent.mkdir(exist_ok=True)
        part = Path(tempfile.mkdtemp(dir=folder.parent, prefix="t-"))
        (part / f"{name}.java").write_text(text)
        build_pc.run(build_pc.JDK / "bin/javac", "-d", part, part / f"{name}.java")
        try:
            part.rename(folder)
        except OSError:
            shutil.rmtree(part)
    return {"files": {"/java/classes": folder}}


END = "Java ended (0). Press Escape"


def test_in_lines():
    b = board("Sum", typed={2_000_000: "12 a\b30\n", 3_000_000: "xy\b\b\b\b\n8\n\x04"}, **printing("Sum", 'java.util.Scanner s = new java.util.Scanner(System.in); int n = 0; while (s.hasNextInt()) n += s.nextInt(); System.out.println("sum " + n);'))
    ends(b, 0)
    check(b.log == "12 30\n\n8\nsum 50\nexit 0\n", repr(b.log))
    check(b.screen()[:5] == ["12 30", "", "8", "sum 50", END], b.screen()[:6])


def test_in_threads():
    body = 'final int[] n = {0}; Thread t = new Thread() { public void run() { try { for (;;) { ++n[0]; sleep(10); } } catch (InterruptedException e) { } } }; t.setDaemon(true); t.start(); System.out.println(System.in.available()); String s = new java.io.BufferedReader(new java.io.InputStreamReader(System.in)).readLine(); System.out.println(s + " " + (n[0] > 50) + " " + System.in.available());'
    b = board("Counts", typed={4_000_000: "typed\n"}, **printing("Counts", body))
    ends(b, 0)
    check(b.log == "0\ntyped\ntyped true 0\nexit 0\n", repr(b.log))


ECHO = ("Echo", 'int c, n = 0; while ((c = System.in.read()) >= 0) ++n; System.out.println(n + " letters");')


def test_in_end():
    b = board("Echo", typed={2_000_000: "ab\x04c\n\x04"}, **printing(*ECHO))      # in a line it does nothing
    ends(b, 0)
    check(b.log == "abc\n4 letters\nexit 0\n", repr(b.log))


def test_in_focus():
    b = board("Echo", typed={2_000_000: "half", 5_000_000: " line\n\x04"}, happens={3_000_000: 2, 4_000_000: 1}, **printing(*ECHO))
    ends(b, 0)
    check(b.log == "half line\n10 letters\nexit 0\n", repr(b.log))
    check(any(p[3] is not None and p[0] > 4_000_000 and b.screen(i)[0] == "half_" for i, p in enumerate(b.presents)), "the half line did not come back")


def test_in_long():
    text = "x" * 170
    b = board("Echo", typed={2_000_000: text, 3_000_000: "\b" * 15, 4_000_000: "\n\x04"}, **printing(*ECHO))
    ends(b, 0)
    check(b.log == text[:155] + "\n156 letters\nexit 0\n", repr(b.log))
    check(b.screen()[:4] == ["x" * 80, "x" * 75, "156 letters", END], b.screen()[:5])


def test_in_close():
    b = board("Echo", typed={2_000_000: "half"}, happens={3_000_000: 3}, **printing(*ECHO))
    check(b.run() == 1)
    check(b.time - b.closing < 250_000 and b.log.endswith("closed\nexit 1\n"), b.time - b.closing, repr(b.log))


def test_prompt_run():
    b = board(None, typed={1_000_000: "\nHello one\n"})
    ends(b, 0)
    check(b.log.endswith("java \njava Hello one\nhello\none\nto errors\nexit 0\n"), repr(b.log))


def test_prompt_end():
    b = board(None, typed={1_000_000: "\x04"})
    ends(b, 0)
    check(b.log.endswith("java exit 0\n"), repr(b.log))


def test_prompt_list():
    b = board(None, files={"/java/game.jar": b"", "/java/OTHER.JAR": b"", "/java/notes.txt": b""}, typed={1_000_000: "\x04"})
    ends(b, 0)
    check("  -jar game.jar\n" in b.log and "  -jar OTHER.JAR\n" in b.log and "notes" not in b.log, repr(b.log))


def test_prompt_at():
    files = {"/java/hi.txt": b"-Dx=y @more\r\nnot this", "/java/more.txt": b"-cp classes Hello two"}
    for run, typed in (None, {1_000_000: "@hi @three\n"}), ("-Dz=1 @hi @three", None):
        b = board(run, files=files, typed=typed)
        ends(b, 0)
        check(b.log.endswith("hello\ntwo\n@three\nto errors\nexit 0\n"), repr(b.log))


def test_prompt_wrong():
    b = board(None, typed={1_000_000: "@nothing\n"})
    ends(b, 2)
    check("/java/nothing.txt cannot be read: not on the card (-3)" in b.log, repr(b.log))
    b = board("@again", files={"/java/again.txt": b"@again"})
    ends(b, 2)
    check("more than 3 files" in b.log, repr(b.log))


NOW = ("Now", "System.out.println(System.currentTimeMillis());")


def test_clock_goes_on():
    first = board("Now", **printing(*NOW))
    ends(first, 0)
    kept = bytes(first.files["/java/clock.txt"])
    check(re.fullmatch(rb"\d{13}\n", kept) and int(kept) >= int(first.log.split()[0]), kept, first.log)
    options = printing(*NOW)
    options["files"]["/java/clock.txt"] = kept
    second = board("Now", microseconds=700_000_000, **options)
    ends(second, 0)
    check(0 <= int(second.log.split()[0]) - int(kept) < 60_000, kept, second.log)


def test_clock_damaged():
    first = board("Now", **printing(*NOW))
    ends(first, 0)
    built = int(first.log.split()[0])
    for text in b"", b"rubbish", b"1000000000000\n", b"9999999999999\n", b"99999999999999999999", b"17", b"\xff" * 30:
        options = printing(*NOW)
        options["files"]["/java/clock.txt"] = text
        b = board("Now", **options)
        ends(b, 0)
        check(abs(int(b.log.split()[0]) - built) < 60_000, text, b.log, built)
GRAY, RED = 0xAD55, 0xFAAA


def test_console_hello():
    b = board("Hello")
    ends(b, 0)
    check(b.screen() == ["hello", "to errors", END] + [""] * 27, b.screen())
    check((b.color(0, 0), b.color(0, 1), b.color(0, 2)) == (GRAY, RED, GRAY))


def test_console_scroll():
    b = board("Lines", **printing("Lines", 'for (int i = 1; i <= 100; ++i) System.out.println("line " + i);'))
    ends(b, 0)
    check(b.screen() == [f"line {i}" for i in range(72, 101)] + [END], b.screen())


def test_console_wrap():
    b = board("Wrap", **printing("Wrap", 'for (int i = 0; i < 20; ++i) System.out.print("0123456789"); System.out.println(); System.out.print("a\\tb\\rc\\n\\u00e9\\u20ac!x\\by");'))
    ends(b, 0)
    check(b.screen()[:6] == ["0123456789" * 8, "0123456789" * 8, "0123456789" * 4, "c       b", "??!y", END], b.screen()[:6])


LOOP = "int s = 0; for (int i = 0; i < 1000000; ++i) s += i * i;"


def test_console_late():
    b = board("Late", tick=1000, **printing("Late", 'System.out.println("before"); ' + LOOP + ' System.out.println("after " + s);'))
    ends(b, 0)
    check([p for p in range(len(b.presents)) if b.screen(p)[:2] == ["before", ""]], b.screen(0))
    check(len(b.presents) <= 4, len(b.presents), "pictures for two lines")
    check(b.log.startswith("before\nafter "), b.log)


def test_console_sleep():
    b = board("Nap", **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    ends(b, 0)
    check(b.screen(0)[:2] == ["before", ""] and b.time > 5_000_000, b.screen(0))


def test_console_log_in_time():
    """What was printed is on the card after 2 s, whatever happens then."""
    b = board("Nap", happens={4_000_000: 3}, **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    b.first_log = None
    write = b._do_file

    def watch(command, pointer, words):
        result = write(command, pointer, words)
        if command == board_emu.WRITE and b.first_log is None and b.log:
            b.first_log = b.time, b.log
        return result
    b._do_file = watch
    ends(b, 1)                              # 3: the user closes the program, which has 250 ms to end
    check(b.first_log[1] == "before\n" and b.first_log[0] < 2_200_000, b.first_log)
    check(b.log == "before\nclosed\nexit 1\n" and b.time < 4_200_000, b.log, b.time)


def test_console_focus():
    b = board("Nap", happens={1_000_000: 2, 2_000_000: 1}, **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    ends(b, 0)
    again = [p for p in b.presents if p[0] > 2_000_000][0]
    check(again[0] < 2_300_000 and again[1] == 30 * 20480, again[:3])
    check(b.screen() == ["before", "after", END] + [""] * 27, b.screen())


def test_console_background():
    """Without the screen the program goes on, and its text appears when the screen is back."""
    b = board("Nap", happens={0: 2, 9_000_000: 1}, **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    ends(b, 0)
    check(b.presents[0][0] > 9_000_000 and b.screen(0) == ["before", "after", END] + [""] * 27, b.presents[0][:3], b.screen(0))


def test_console_few():
    b = board("Few", **printing("Few", 'for (int i = 1; i <= 40; ++i) System.out.println("line " + i); Thread.sleep(1000); System.out.println("one more"); Thread.sleep(1000);'))
    ends(b, 0)
    check([p[1] for p in b.presents] == [30 * 20480, 20480, 20480] and all(p[2] == 30 for p in b.presents), [p[:3] for p in b.presents])


def test_console_flood():
    b = board("Flood", tick=100, seconds=100, **printing("Flood", 'byte[] line = new byte[8192]; java.util.Arrays.fill(line, (byte) 120); line[99] = 10; for (int i = 0; i < 256; ++i) System.out.write(line, 0, 8192); System.out.println("done");'))
    ends(b, 0)
    check(1 << 20 <= len(b.log) <= (1 << 20) + 100 and b.log.endswith("x\n[the log is full]\nexit 0\n"), len(b.log), b.log[-60:])
    check(b.screen()[-2].endswith("done") and b.screen()[-1] == END, b.screen()[-3:])
    times = [p[0] for p in b.presents]
    check(all(t - s >= 90_000 for s, t in zip(times, times[1:-1])), "pictures too close together")


def test_console_broken():
    """A GPU that does not answer costs the screen, not the program."""
    b = board("Nap", **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    b._do_gpu = lambda *a: -5
    ends(b, 0)
    check(b.log == "before\nafter\nexit 0\n", b.log)


def test_console_one_failure():
    """After a failed upload every picture is loaded again."""
    b = board("Nap", **printing("Nap", 'System.out.println("before"); Thread.sleep(5000); System.out.println("after");'))
    gpu, calls = b._do_gpu, []

    def fail_once(command, pointer, words):
        calls.append(command)
        return -5 if len(calls) == 50 else gpu(command, pointer, words)
    b._do_gpu = fail_once
    ends(b, 0)
    check(b.presents[0][1] >= 30 * 20480 + 44_000 and b.screen(0)[:2] == ["before", ""], b.presents[0][:3])


def test_stats():
    b = board(SMALL + "-Xstats -cp /java/classes Board quick", tick=37)
    ends(b, 0)
    m = re.search(r"\[stats\] start-up (\d+) ms, all (\d+) ms\n\[stats\] swap: (\d+) reads (\d+) ms, (\d+) write calls (\d+) pages (\d+) ms\n\[stats\] swap file: .*\n\[stats\] page tables: \d+ KB, \d+ KB of memory left\n(?:\[stats\] store: .*\n)?\[stats\] jars: \d+ reads\n\[stats\] files: 0 reads, 0 write calls\n\[stats\] collections: (\d+) of new objects, (\d+) full, which read \d+ pages\nexit 0\n$", b.log)
    check(m, b.log[-400:])
    start, whole, reads, read_ms, calls, pages, write_ms, minor, full = map(int, m.groups())
    check((reads, calls) == (b.reads, b.writes) and reads > 100 and calls <= pages <= 8 * calls, m.group(), b.reads, b.writes)
    check(0 < start < whole and read_ms > 0 and write_ms > 0 and minor > 0, m.group())


def test_far_classes():
    """What Board loads from the card must not be in flash, or it would measure nothing."""
    names = build_board.LIST.read_text("utf-8").split()
    check("java/util/Observable" not in names and "java/util/TimerTask" not in names)


def test_card():
    """The folder for the card, as it is handed over: its own files, and the report on its log."""
    card = build_board.OUT / "card/java"
    image, symbols = build_board.built()
    check((card / "java.narm").read_bytes() == image, "the folder holds another java.narm")
    b = board_emu.Board(image, symbols, run="@board quick", files={"/java/classes": card / "classes", "/java/board.txt": (card / "board.txt").read_bytes()}, tick=5)
    ends(b, 0)
    text = board_report.report(b.log)
    check("arithmetic: right\nmemory: right\n" in text and "THE RUN" not in text, text)
    check(b.code_writes and "jit: on " in text and " 0 failures\n" in text and "jit exits:" in text, text)
    check("jit cache: 1024 KB PSRAM, 96 KB SRAM," in text and b.psram_bytes and b.sram_bytes, text)
    paths = re.search(r"jit paths: (\d+) relinks (\d+) inlined sites (\d+) cache hits (\d+) allocations", text)
    check(paths and all(int(n) for n in paths.groups()), text)
    counts = {k: float(n) for k, n in re.findall(r"^([a-z-]+) +([\d.]+) +[\d.]+ +[\d.]+$", text, re.M)}
    check(len(counts) == 10 and counts["empty"] == 5 and counts["int"] == 17 and counts["static-call"] == 12, counts)      # javap says so
    check("load java.util.Observable" in text and "page reads: 0" in text, text)
    check("THE RUN DID NOT REACH ITS END" in board_report.report(b.log[:300]))
    check((card / "minecraft.txt").read_text() == "-Xstats -Xclock=1000 -Xpicture=50 -Xlatch -Xmx=96M -cp mc.jar net.minecraft.client.Minecraft Player\n", (card / "minecraft.txt").read_text())
    options = (card / ".minecraft/options.txt").read_text().split("\n")
    check({"viewDistance:3", "fancyGraphics:false", "ao:false", "clouds:false", "music:0.0", "sound:1.0"} <= set(options), options)
    names = {p.relative_to(card).as_posix() for p in card.rglob("*") if p.is_file() and "lib" not in p.relative_to(card).parts[:1]}
    others = sorted(n for n in names if not re.fullmatch(r"java\.narm|README\.txt|\w+\.txt|\.minecraft/options\.txt|src/Hello\.java|classes/[\w$.]+|game/MakeWorld[\w$]*\.class", n))
    check(not others, "not ours:", others)          # above all nothing of the game's: no jar, no world


def test_card_real():
    card = build_board.OUT / "card/java"
    image, symbols = build_board.built()
    b = board_emu.Board(image, symbols, run=None, typed={1_000_000: "@real\n"}, files={"/java/classes": card / "classes", "/java/real.txt": (card / "real.txt").read_bytes()}, seconds=300)
    ends(b, 0)
    check("\nall right\n" in b.log and "/java/run.txt" not in b.files and not (card / "run.txt").exists(), b.log)
    text = board_report.report(b.log)
    check(text.startswith("Real: all right\n") and "write-bytes" in text and "page reads:" in text and "THE RUN" not in text, text)
    check("Real: WRONG: jar" in board_report.report(b.log.replace("\nall right\n", "\nwrong: jar\n")))


def test_gl_still():
    """A program that draws only when there is a reason. After it has the screen again the next thing it draws is shown, and isDirty tells it to."""
    key = [(KEY_A, PRESS, "a"), (KEY_A, RELEASE, "")]
    for way, wanted in ("keys", [(255, 0, 0), (0, 255, 0), (255, 255, 0)]), ("dirty", [(255, 0, 0), (255, 0, 0), (0, 255, 0), (255, 255, 0)]):
        b = gl_board(f"Still {way}", mouse=False, happens={1_300_000: 1}, actions={2_000_000: key, 3_000_000: key, 4_000_000: [(ESCAPE_KEY, PRESS, "")]})
        ends(b, 0)
        check([tuple(int(v) for v in p[0, 0]) for p in b.windows()] == wanted, way, [tuple(p[0, 0]) for p in b.windows()])
        check(b.log == "dirty 1\nexit 0\n", b.log)


def test_gl_banner():
    """The firmware's own text does not stay in a picture that stands still, though the arrow moves meanwhile."""
    for moves in (2_000_000,), (2_000_000, 4_000_000), ():
        actions = {500_000: [(-220, -189, 0, 0)], **{t: [(10, 0, 0, 0)] for t in moves}, 5_000_000: [(ESCAPE_KEY, PRESS, "")]}
        b = gl_board("Still keys", banner=(1_500_000, 3_500_000), actions=actions)
        ends(b, 0)
        kinds = [kind for _, kind, _ in b.views if kind != "console"]
        check("banner" in kinds and b.log == "dirty 1\nexit 0\n", kinds, b.log)
        last = [p for _, kind, p in b.views if kind != "console"][-1]
        check(not arrow_at(last, 100 + 10 * len(moves), 50, (255, 0, 0)), moves, arrow_at(last, 100 + 10 * len(moves), 50, (255, 0, 0)))


def test_gl_busy():
    """Alt+F4 while a program only sends textures, or only reads the screen: the log is whole."""
    for way in "send", "read":
        b = gl_board(f"Busy {way}", happens={2_500_000: 3}, link=True)
        check(b.run() == 1 and b.time - b.closing < 250_000 and b.log == "busy\nclosed\nexit 1\n", way, b.time - (b.closing or 0), b.log)


def test_gl_twice():
    click = [(KEY_A, PRESS, "a"), (5, 5, 0, 0), (0, 0, 1, 0)]
    b = gl_board("Twice", actions={600_000: click, 700_000: [(KEY_A, RELEASE, ""), (0, 0, 0, 0)]})
    ends(b, 0)
    check(b.log == "0 false false\n1 false false\nexit 0\n", b.log)


def test_card_screen():
    """@screen checks the graphics by itself, and the report says what it found."""
    card = build_board.OUT / "card/java"
    image, symbols = build_board.built()
    actions = {150 + n: a for n, a in enumerate(([(-100, 40, 0, 0)], [(0, 0, 1, 0)], [(0, 0, 0, -1)], [(KEY_A, PRESS, "a")], [(KEY_A, RELEASE, "")], [(ESCAPE_KEY, PRESS, "")]))}
    for swapped in (False, True):
        b = board_emu.Board(image, symbols, run=None, typed={1_000_000: "@screen\n"}, files={"/java/classes": card / "classes", "/java/screen.txt": (card / "screen.txt").read_bytes()}, seconds=300, tick=20, pictures=True, red_blue=swapped, actions=actions)
        ends(b, 0)
        text = board_report.report(b.log)
        if swapped:
            check(text.startswith("Screen: WRONG: corners texture") and "\nwrong: corners texture" in b.log, text)
            continue
        check("\nall right\n" in b.log and text.startswith("Screen: all right\n") and "THE RUN" not in text and "time-read-600-KB" in text, b.log)
        check(re.search(r"^\[frames\] 21-40: \d+ ms each: \d+ sending, \d+ waiting, \d+ reading back; \d+ page reads, \d+ unpacked$", b.log, re.M), b.log)
        shows = re.search(r"^\[screen\] (\d+) frames, \d+ passes, \d+ copies, (\d+) KB sent, (\d+) KB read back$", b.log, re.M)
        check(shows and 0 <= len(b.windows()) - int(shows[1]) <= 2 and int(shows[2]) > 60 * 128 + 1024 and int(shows[3]) > 600 and "KB read back" in text and "ms each" in text, len(b.windows()), b.log)     # moving the arrow alone is a picture too, but not the program's
        check("button 0 down at 220 200\nbutton 0 up at 220 200\nwheel 120\nkey A down 97\nkey A up\nmouse at 220 200\n" in b.log, b.log)


def gl_board(run, **options):
    gl_tests.compile_programs()
    return board(f"-cp /java/gl {run}", files={"/java/gl": gl_tests.CLASSES}, pictures=True, **options)


def differ(a, b):
    """How many pixels differ, and the first one."""
    where = (a != b).any(axis=2)
    return f"{where.sum()} pixels, the first at {[int(v[0]) for v in where.nonzero()[::-1]]}" if where.any() else None


def on_pc(folder, name, *settings, keys=None):
    """The pictures and the text of the PC build."""
    import screen
    _, text = gl_tests.show(Path(folder), name, *settings, keys=keys)
    return [screen.picture(folder, n) for n in range(1, 1 + len(list(Path(folder).glob("*.bmp"))))], text


def test_gl_pictures():
    """Small OpenGL programs draw the same as on the PC, pixel for pixel."""
    for name in ("Triangle", "Cube", "Letters", "Glass", "Mirror", "Atlas", "Large", "Extras", "Lights", "Fog", "Lamps"):
        with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
            pictures, text = on_pc(folder, name)
        b = gl_board(name, mouse=False)            # no arrow
        ends(b, 0)
        check("".join(l for l in b.log.splitlines(True) if not l.startswith("OpenGL: ")) == text + "exit 0\n", name, repr(b.log), repr(text))        # the log has the errors too
        check(len(b.windows()) == len(pictures) and (pictures or name == "Atlas"), name, len(b.windows()), "pictures, on the PC", len(pictures))
        for n, (ours, theirs) in enumerate(zip(b.windows(), pictures), 1):
            check(not differ(ours, theirs), name, "picture", n, differ(ours, theirs))


def test_gl_window():
    """A window made with AWT, as the game makes it. Nothing closes it here but the user."""
    b = gl_board("Window", happens={9_000_000: 3}, seconds=120)
    check(b.run() == 1 and "shown true 640 x 480 at 0 0 Game\n" in b.log and "display 640 x 480\n" in b.log and len(b.windows()) > 10, b.log)


def test_gl_console():
    """The console gives the screen to a window, and has it back at the end, with everything that was printed."""
    for way, status, tail in ("close", 0, ["No OpenGL context found in the current thread.", "after", END]), ("exit", 3, ["Java ended (3). Press Escape"]), ("throw", 1, ['Exception in thread "main" java.lang.IllegalStateException: thrown', None, "Java ended (1). Press Escape"]):
        b = gl_board(f"Ends {way}", mouse=False)
        ends(b, status)
        kinds = [kind for _, kind, _ in b.views]
        first = kinds.index("window")
        check(kinds[first:first + 2] == ["window"] * 2 and kinds[-1] == "console" and len(b.windows()) == 2 + (way == "close"), way, kinds)
        for n, picture in enumerate(b.windows()):
            check((picture == (0, 255 * (n == 1), 255)).all(), way, "picture", n, "has something else on it")
        lines = b.screen()
        want = ["before", "during", *tail]
        check(all(w is None or w == l for w, l in zip(want, lines)) and not any(lines[len(want):]), way, lines)
        check(b.log.startswith("before\nduring\n") and b.log.endswith(f"exit {status}\n"), way, b.log)
    b = gl_board("Ends wait", happens={3_000_000: 3})
    check(b.run() == 1 and b.time - b.closing < 250_000 and b.log == "before\nduring\nclosed\nexit 1\n", b.time - (b.closing or 0), b.log)


LETTERS = {"H": 0x0B, "i": 0x0C, " ": 0x2C, "2": 0x1F, "!": 0x1E}
SHIFT, KEY_A, KEY_W = 0xE1, 0x04, 0x1A
PRESS, RELEASE, REPEAT = 1, 2, 3
ESCAPE_KEY = 0x29


def test_gl_input():
    """The same prints as on the PC for what tests/gl_tests.py's KEYS says."""
    # What comes after picture n is seen in the program's round n. After the second the arrow moves, which is a picture of its own.
    actions = {1: [(SHIFT, PRESS, ""), (KEY_A, PRESS, "A")], 2: [(-220, -189, 0, 0), (0, 0, 1, 0)], 4: [(KEY_A, RELEASE, "")],
               5: [(SHIFT, RELEASE, ""), (0, 0, 0, 0), (0, 0, 0, 1), *((LETTERS[c], way, c) for c in "Hi 2!" for way in (PRESS, RELEASE))], 6: [(-10, 20, 0, 0)]}
    with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
        _, text = on_pc(folder, "Keys", keys=gl_tests.KEYS)
    b = gl_board("Keys", happens={20_000_000: 3}, tick=10_000, actions=actions)      # each round is longer than the 20 ms between two looks
    check(b.run() == 1)
    check(b.log == text.rpartition("1 0 null")[0] + "closed\nexit 1\n", b.log)


def test_gl_held():
    """Repeats come only when asked for. In a frame of six seconds no release is lost, though the firmware keeps only 32 events."""
    actions = {1: [(KEY_A, PRESS, "a"), (KEY_A, REPEAT, "a")], 2: [(KEY_A, REPEAT, "a"), (KEY_A, REPEAT, "a"), (KEY_A, RELEASE, "")]}
    actions[3_000_000] = [(KEY_W, PRESS, "w"), (0, 0, 1, 0)]
    actions |= {t: [(KEY_W, REPEAT, "w")] for t in range(3_250_000, 5_500_000, 33_000)}
    actions |= {t: [(0, 0, 1 + 2 * (t % 2), 0)] for t in range(3_500_001, 3_500_031)}       # 30 clicks with the other button at once
    actions[5_500_000] = [(KEY_W, RELEASE, ""), (3, 4, 0, 0)]
    b = gl_board("Held long", tick=100, seconds=100, actions=actions)
    ends(b, 0)
    clicks = "".join(f"long button 1 {'true' if t % 2 else 'false'}\n" for t in range(3_500_001, 3_500_031))
    check(b.log == gl_tests.HELD + "long W true 119\nlong W false 0\nlong button 0 true\n" + clicks + "long button -1 false\nlong button 0 false\nfalse false 323 236\nexit 0\n", b.log)


def pressed(keys):
    """A keys file without ways of the mouse, as the board's actions."""
    usb, actions, buttons = {"SCROLL": 0x47, "W": KEY_W, "A": KEY_A, "S": 0x16, "ESCAPE": ESCAPE_KEY}, {}, 0
    for line in keys.splitlines():
        frame, what, name, *way = line.split()
        if what == "key":
            action = usb[name], {"down": PRESS, "up": RELEASE, "repeat": REPEAT}[way[0]], name.lower() if len(name) == 1 and way[0] != "up" else ""
        else:
            buttons = buttons | 1 << int(name) if way[0] == "down" else buttons & ~(1 << int(name))
            action = 0, 0, buttons, 0
        actions.setdefault(int(frame), []).append(action)
    return actions


def test_gl_latch():
    """Scroll Lock holds keys and buttons as on the PC."""
    keys = "".join(line for line in gl_tests.LATCH.splitlines(True) if not line.endswith(" lost\n"))         # test_gl_lost and its like take the screen away
    with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
        _, text = on_pc(folder, "Latch", "-Xlatch", keys=keys)
    check(" W+ | W\n4: | W\n5: | W\n" in text, text)
    b = gl_board("-Xlatch Latch", actions=pressed(keys), tick=10_000)
    ends(b, 0)
    check(b.log == text + "exit 0\n", b.log, text)


def test_gl_frames():
    """What a picture read does not count what the start read."""
    b = gl_board(f"-Xstats {SMALL} Latch", seconds=200)
    ends(b, 0)
    first, all_reads = re.search(r"^\[frames\] 1-20: .*; (\d+) page reads, \d+ unpacked$", b.log, re.M), re.search(r"^\[stats\] swap: (\d+) reads", b.log, re.M)
    check(first and int(all_reads[1]) > 1000 and int(first[1]) * 20 < int(all_reads[1]) / 2, b.log)


def arrow_at(picture, x, y, ground):
    """What is wrong with a picture of one color and an arrow with its tip there."""
    other = (picture != ground).any(axis=2)
    rows, columns = other.nonzero()
    if (len(rows), rows.min(), columns.min(), rows.max(), columns.max()) != (118, y, x, y + 18, x + 11):
        return f"{len(rows)} pixels of an arrow from {columns.min()}, {rows.min()} to {columns.max()}, {rows.max()}, wanted at {x}, {y}" if len(rows) else "no arrow"
    dark, light = (picture == 0).all(axis=2), (picture == 255).all(axis=2)
    return None if dark[y, x] and dark[y + 9, x] and light[y + 5, x + 2] and dark.sum() == 49 and light.sum() == 69 else "not black and white"


def test_gl_pointer():
    """The arrow is on every picture, moves while the program sleeps, leaves nothing behind, and goes when the mouse is held."""
    blue, green, red = (0, 0, 255), (0, 255, 0), (255, 0, 0)
    actions = {1: [(-220, -189, 0, 0)], 1_000_000: [(200, 100, 0, 0)], 1_500_000: [(5000, 5000, 0, 0)], 2_000_000: [(-339, -329, 0, 0)]}
    actions |= {t: [(1, 0, 0, 0)] for t in range(2_010_000, 2_800_000, 10_000)}
    b = gl_board("Arrow", actions=actions)
    ends(b, 0)
    first, *pictures = b.windows()
    check(not arrow_at(first, 320, 239, blue), "the first picture", arrow_at(first, 320, 239, blue))
    check(b.log == "400 379\nexit 0\n", b.log)
    for n, x, y in (0, 100, 50), (1, 300, 150):
        check(not arrow_at(pictures[n], x, y, blue), "picture", n, arrow_at(pictures[n], x, y, blue))
    corner = pictures[2]
    check((corner[479, 639] == 0).all() and (corner != blue).any(axis=2).sum() == 1, "the corner")
    moving = [n for n, p in enumerate(pictures) if (p[0, 0] == blue).all()]
    check(moving == list(range(len(moving))) and 3 + 5 <= len(moving) <= 3 + 10, "pictures while it moves:", moving)
    check([int((p != blue).any(axis=2).sum()) for p in pictures[3:len(moving)]] == [118] * (len(moving) - 3), "something is left behind")
    last, x = len(moving), 300 + 79
    check(not arrow_at(pictures[last - 1], x, 150, blue), "after moving", arrow_at(pictures[last - 1], x, 150, blue))
    check(not arrow_at(pictures[last], x, 150, green), "second picture", arrow_at(pictures[last], x, 150, green))
    check((pictures[last + 1] == red).all(), "the mouse is held, and there is an arrow")
    rest = pictures[last + 2:]
    check(len(rest) == 7, len(rest), "pictures at the end")
    for n, picture in enumerate(rest):
        check((picture == 0).all(axis=2).sum() == 49, "picture", n, "of the last ones has", (picture == 0).all(axis=2).sum(), "black pixels")
    check((rest[-1][100, 400] == 0).all() and (rest[-1][435, 65] == 255).all() and (rest[-1][435, 25] == 255).all() and (rest[-1][435, 45] != 255).any(), "the last picture")


def test_gl_no_mouse():
    b = gl_board("Arrow", mouse=False)
    ends(b, 0)
    check(all((p == p[0, 0]).all() for p in b.windows()[:3]), "an arrow without a mouse")


def test_gl_lost():
    """Another program has the screen 40 times, at all parts of a frame. The GPU refuses nothing, and each picture shown is right."""
    loses = {500 + 487 * n: ("asked", "forced", "away")[n % 3] for n in range(40)}
    b = gl_board("Lost 290", mouse=False, loses=loses)
    ends(b, 0)
    check(b.log == "false false 0\nexit 0\n", b.log)
    check(not b.loses, "too few requests:", b.requests)
    check(not b.resets, "the GPU was reset", b.resets, "times")
    first = b.windows()[0]
    check(tuple(first[0, 0]) == (0, 0, 132) and tuple(first[449, 0]) in ((255, 255, 255), (255, 0, 0)) and (first[100:228, 300:428] == 255).all(axis=2).sum() == 128 * 64, "the first picture")
    check(len(b.windows()) >= 290 - 2 * 40, len(b.windows()), "pictures")
    for n, picture in enumerate(b.windows()):
        check(not differ(picture, first), "picture", n, differ(picture, first))


def test_gl_away():
    """A key and a button that are released while another program has the screen are released for the program afterwards."""
    b = gl_board("Lost 150", happens={1_000_000: 2, 1_200_000: 1}, tick=1000, actions={2: [(KEY_W, PRESS, "w"), (0, 0, 1, 0)], 1_100_000: [(KEY_W, RELEASE, "")]})
    ends(b, 0)
    check(b.log == "W true\nbutton 0 true\nW false\nbutton 0 false\nfalse false 0\nexit 0\n", b.log)


def test_gl_failing():
    """The GPU is reset when it fails. If that does not help, the program ends."""
    b = gl_board("Lost 12", mouse=False, gpu_fails={7: -5, 15: -2})
    ends(b, 0)
    check(b.resets == 2 and b.log.count("java: the GPU answers -5 to command 4; its status: 000102") == 1 and b.log.count("answers -2") == 1 and b.log.endswith("false false 0\nexit 0\n"), b.log)
    check("answers -2" in b.log_at_reset, "the log is not on the card before the reset:", b.log_at_reset)
    check(not any(differ(p, b.windows()[0]) for p in b.windows()) and len(b.windows()) >= 8, len(b.windows()), "pictures")
    b = gl_board("Lost 40", mouse=False, gpu_fails={n: -5 for n in range(5, 99)})
    ends(b, 2)
    check(b.log.count("the GPU answers") == 3 and "the GPU does not answer" in b.log and any("the GPU does not answer" in line for line in b.screen()), b.log)


def al(name, status=0, **options):
    """A program of tests/java/al. What it printed, and what the firmware's mixer made of it."""
    b = board(f"-cp /java/classes {name}", files={"/java/classes": sound_tests.CLASSES}, seconds=120, **options)
    ends(b, status)
    return b, b.log.rpartition("exit ")[0], np.concatenate([p for _, p in b.played] or [np.zeros((0, 2))])


def test_al_tones():
    b, text, heard = al("Tones")
    check(not (wrong := sound_tests.tones_wrong(text, heard)), wrong)
    check(b.voices[1] == 0, b.voices)


def test_al_places():
    b, text, heard = al("Places")
    check(not (wrong := sound_tests.places_wrong(text, heard)), wrong)
    check(b.voices[1] == 0, "the program forgot AL.destroy, and the table stayed")


def test_al_wrong():
    b, text, _ = al("Wrong")
    check(text == sound_tests.WRONG, text)
    check(b.voices[1] == 0, b.voices)


def test_al_none():
    b, text, _ = al("Tones", 1, sound=False)
    check("[sound] none: the firmware has no table of voices" in text and "LWJGLException: There is no sound device" in text, text)


def test_clock():
    slow, quick = same_as_java("Clocks"), board("Clocks")
    ends(quick, 0)
    check(500_000 < slow.time < 1_500_000 and 500_000 < quick.time < 1_500_000, slow.time, quick.time)       # who only waits is not slowed down


def test_uncaught():
    """An error report is all from flash: reading rt.jar's directory would take 10 s."""
    error_tests.prepare()
    b = board("Uncaught", files={"/java/classes": error_tests.FOLDER})
    ends(b, 1)
    check('Exception in thread "main" Uncaught$Fault: wrapped' in b.log and "\tat Uncaught.main(" in b.log and not b.library_calls, b.library_calls, b.log)


def lost(result):
    b = board("Slow", lose_log=(2, result), **printing("Slow", 'for (int i = 1; i <= 100; ++i) { System.out.println("line " + i); Thread.sleep(100); }'))
    ends(b, 0)
    check(b.log == "".join(f"line {i}\n" for i in range(1, 101)) + "exit 0\n" and b.log_writes > 3, b.log[-200:])


def test_log_error():
    lost(-5)


def test_log_nothing():
    lost(0)


def test_log_part():
    lost(30)


def test_log_flood_error():
    """Text that no longer fits while the card fails is missing, and the log says so."""
    b = board("Flood2", lose_log=(2, -5), **printing("Flood2", 'byte[] line = new byte[100]; java.util.Arrays.fill(line, (byte) 120); line[99] = 10; for (int i = 0; i < 200; ++i) System.out.write(line, 0, 100); System.out.println("done");'))
    ends(b, 0)
    check("\n[some text is missing here]\n" in b.log and b.log.endswith("[some text is missing here]\nexit 0\n") and b.screen()[-2] == "done", len(b.log), b.log[-300:])


def shown(b):
    return "\n".join(b.screen())


def test_card_clean():
    """Nothing of Minecraft's is in the folder for the card."""
    card = build_board.OUT / "card/java"
    names = [p.relative_to(card).as_posix() for p in card.rglob("*") if p.is_file() and not p.is_relative_to(card / "lib")]
    check(not [n for n in names if re.search(r"\.(ogg|mus|mcr|dat|png)$|mc\.jar|1\.0\.jar|net/minecraft|paulscode|resources", n)], names)
    check("sound:1.0" in (card / ".minecraft/options.txt").read_text() and "newsound" in (card / "README.txt").read_text(), "sound is not explained")


def test_card_none():
    b = board(card_out=0)
    check(b.run() == 2)
    check(b.presents[0][0] < 5_000_000 and "/java/run.txt cannot be read: no card (-2)" in shown(b), b.presents[0][0], shown(b))
    check(b.file_calls == 1, b.file_calls, "file calls")
    b = board(card_out=0, happens={6_000_000: 3})
    b.run()
    check("no card (-2)" in shown(b), "closed after 6 s:", shown(b))


def test_card_out_swapping():
    b = board(SMALL + "Garbage less", tick=20, card_out=150_000)
    check(b.run() == 2)
    check(b.presents[-1][0] < 5_000_000 and "/java/swap.bin cannot be" in shown(b) and "no card (-2)" in shown(b), b.presents[-1][0], shown(b))


def test_card_out():
    """A program that needs no card goes on at its speed when the card is pulled out, and says that the log ends."""
    b = board("Slow", card_out=3_000_000, **printing("Slow", 'for (int i = 1; i <= 100; ++i) { System.out.println("line " + i); Thread.sleep(100); }'))
    check(b.run() == 0)
    check(b.time < 16_000_000 and "java: /java/out.txt ends here: no card (-2)" in "\n".join(s for p in range(max(0, len(b.presents) - 39), len(b.presents)) for s in b.screen(p)[-8:] + b.screen(p)), b.time, shown(b))
    check("line 100" in shown(b))


def test_swap_unmade():
    b = board(SMALL + "Garbage less", no_swap_file=True)
    check(b.run() == 2)
    check(b.log.endswith("java: the swap file /java/swap.bin cannot be made: the card is full or failing\nexit 2\n"), b.log[-200:])


def test_no_library():
    folder = build_board.OUT / "far"
    folder.mkdir(exist_ok=True)
    (folder / "Far.java").write_text("""public class Far {
    public static void main(String[] args) {
        for (int i = 0; i < 2; ++i) try { System.out.println(new java.util.Observable().countObservers()); } catch (NoClassDefFoundError e) { System.out.println(e); }
        new java.util.TimerTask() { public void run() {} };
    }
}""")
    build_pc.run(build_pc.JDK / "bin/javac", "-d", folder, folder / "Far.java")
    b = board("Far", files={"/java/classes": folder})
    ends(b, 0)
    check(b.log == "0\n0\nexit 0\n" and b.library_calls, b.log)
    b = board("Far", files={"/java/classes": folder}, library=False)
    ends(b, 1)
    check(b.log.count("java: the library /java/lib/rt.jar cannot be opened: not on the card (-3)\n") == 1, b.log)
    check(b.log.count("java.lang.NoClassDefFoundError: java/util/Observable\n") == 2 and 'Exception in thread "main" java.lang.NoClassDefFoundError: ' in b.log, b.log)


def test_files_exfat():
    same_as_java("Files1", exfat=True)
    same_as_java("Files2", exfat=True)


JAR_SAYS = """small.Main [a, b c] helper Extra
other.jar small.jar
small things jar
no.Such
Exception in thread "main" java.lang.NoClassDefFoundError: other/Gone
"""


def test_loaders_jar():
    for name in ("small.jar", "SMALL.JAR"):
        b = board(f"-jar {name.replace("small", "/java/classes/small").replace("SMALL", "classes/SMALL")} a b")
        ends(b, 1)
        check(b.log.replace("SMALL.JAR", "small.jar").startswith(JAR_SAYS.replace("b c", "b")) and "Caused by: java.lang.ClassNotFoundException: other.Gone" in b.log and b.log.endswith("exit 1\n"), b.log)


def test_loaders_jar_missing():
    b = board("-jar /java/none.jar")
    ends(b, 1)
    check(b.log == "Error: Unable to access jarfile /java/none.jar\nexit 1\n", b.log)


def test_javac_hello():
    """The compiler runs from the card, and what it made runs too."""
    image, symbols = build_board.built()
    b = board_emu.Board(image, symbols, run="@javac src/Hello.java", files={"/java/src/Hello.java": build_board.HELLO.encode(), "/java/javac.txt": build_board.JAVAC.encode()}, seconds=600)
    b.made.add("/java/classes")
    ends(b, 0)
    (build_board.OUT / "javac.log").write_text(b.log + f"[emulator] {b.time / 1e6:.0f} s, {b.file_calls} file calls, swap file {b.reads} reads, {b.writes} writes\n", "utf-8")
    text = board_report.report(b.log)
    check(text.startswith("no errors\n") and "page reads:" in text and "THE RUN" not in text, text)
    c = board_emu.Board(image, symbols, run="Hello", files={k: bytes(v) for k, v in b.files.items() if k != board_emu.LOG})
    c.made.add("/java/classes")
    ends(c, 0)
    check(c.log == "hello from the board\nexit 0\n", repr(c.log))


def test_files_save():
    """The usual way to save: the old file is still open somewhere, is deleted, and the new one takes its name."""
    b = board("Save", **printing("Save", 'java.io.File f = new java.io.File("s.txt"), t = new java.io.File("s.tmp"); java.util.Properties p = new java.util.Properties(); try (java.io.FileWriter w = new java.io.FileWriter(f)) { w.write("a=1"); } p.load(new java.io.FileInputStream(f)); p.setProperty("a", "2"); try (java.io.FileOutputStream o = new java.io.FileOutputStream(t)) { p.store(o, null); } System.out.println(f.delete() + " " + f.exists() + " " + t.renameTo(f) + " " + t.exists()); p.clear(); p.load(new java.io.FileInputStream(f)); System.out.println(p);'))
    ends(b, 0)
    check(b.log == "true false true false\n{a=2}\nexit 0\n" and b"a=2" in b.files["/java/s.txt"] and not [f for f in b.files if "gone" in f], b.log, list(b.files))


def test_files_zip_replaced():
    """A jar that is open is deleted, and another takes its name: each reads its own."""
    body = 'java.io.File f = new java.io.File("x.zip"); java.util.zip.ZipFile[] z = new java.util.zip.ZipFile[2]; for (int i = 0; i < 2; ++i) { try (java.util.zip.ZipOutputStream o = new java.util.zip.ZipOutputStream(new java.io.FileOutputStream(f))) { o.putNextEntry(new java.util.zip.ZipEntry("e")); o.write(65 + i); } z[i] = new java.util.zip.ZipFile(f); if (i == 0) System.out.println(f.delete()); } for (int i = 0; i < 2; ++i) { System.out.println((char) z[i].getInputStream(z[i].getEntry("e")).read()); z[i].close(); }'
    b = board("Replaced", **printing("Replaced", body))
    ends(b, 0)
    check(b.log == "true\nA\nB\nexit 0\n" and not [f for f in b.files if "gone" in f], b.log, list(b.files))


def test_library_more():
    """Preferences are kept in files, as on Linux; the space on the card is not known, so it looks large."""
    b = board("Prefs", **printing("Prefs", 'java.util.prefs.Preferences p = java.util.prefs.Preferences.userRoot().node("game"); p.putInt("best", 7); p.flush(); System.out.println(p.getInt("best", 0) + " " + (new java.io.File(".").getUsableSpace() > 100000000));'), seconds=240)
    ends(b, 0)
    check(b.log.endswith("7 true\nexit 0\n") and "Exception" not in b.log and [f for f in b.files if f.endswith("prefs.xml") and b"best" in b.files[f]], b.log, list(b.files))


def ending(how, status):
    error_tests.prepare()
    b = board(f"FilesEnd {how}", files={"/java/classes": error_tests.FOLDER})
    ends(b, status)
    check(bytes(b.files["/java/end.txt"]) == (b"abcdefghijklmnopqrstuvwxyz" * 193)[:5000], len(b.files["/java/end.txt"]))


def test_files_return():
    ending("return", 0)


def test_files_exit():
    ending("exit", 3)


def test_files_throw():
    ending("throw", 1)


WRITER = 'java.io.FileOutputStream o = new java.io.FileOutputStream("big.bin"); for (int i = 0; i < 30000; ++i) o.write(i); o.close(); System.out.println("written");'


def test_files_full():
    b = board("Writer", full=9000, **printing("Writer", WRITER))
    ends(b, 1)
    check('Exception in thread "main" java.io.IOException: No space left on device' in b.log and "written" not in b.log, b.log)


def test_files_full_end():
    """Nobody closed the file, so the VM itself says that its end is missing."""
    b = board("Writer", full=0, **printing("Writer", 'new java.io.FileOutputStream("big.bin").write(1);'))
    ends(b, 0)
    check("java: /java/big.bin could not be written: No space left on device\n" in b.log, b.log)


def test_files_pulled():
    b = board("Writer", card_out=600_000, tick=2000, **printing("Writer", 'System.out.println("started"); ' + WRITER.replace("30000", "300000")))
    check(b.run() == 1)
    check("java.io.IOException: No such device" in shown(b), shown(b))


def test_files_closed():
    """F4 while a file is open: what was written is on the card."""
    b = board("Writer", happens={3_000_000: 3}, **printing("Writer", 'java.io.FileOutputStream o = new java.io.FileOutputStream("big.bin"); for (int i = 0; i < 5000; ++i) o.write(i); Thread.sleep(9000);'))
    check(b.run() == 1, b.log)
    check(len(b.files["/java/big.bin"]) == 5000, len(b.files["/java/big.bin"]))


def test_files_own():
    """The VM's own files are not for the program, and the jar in flash can be read."""
    b = board("Own", **printing("Own", 'for (String s : new String[] {"swap.bin", "OUT.txt", "boot.jar"}) { try { java.io.FileInputStream in = new java.io.FileInputStream(s); System.out.println(in.read()); in.close(); } catch (java.io.IOException e) { System.out.println(e); } System.out.println(new java.io.File(s).delete()); }'))
    ends(b, 0)
    check(b.log.count("Device or resource busy") == 2 and "\n80\n" in b.log and b.log.count("false\n") == 3, b.log)


def test_game_world():
    """A chunk and those it needs, by Minecraft's own classes. They fill the page store, too."""
    if not game_tests.JAR.exists():
        return
    from run_tests import execute
    game_tests.prepare()
    with tempfile.TemporaryDirectory(dir=build_board.OUT, prefix="t-") as folder:
        want = game_tests.expected(0, 0, False, folder, execute)
    card = build_board.OUT / "card/java"
    b = board((card / "world.txt").read_text().replace("MakeWorld 1 0", "MakeWorld 0 0"), seconds=400, files={"/java/game": card / "game", "/java/mc.jar": game_tests.JAR.read_bytes()})
    ends(b, 0)
    lines = b.log.split("\n")
    got = "\n".join(l for l in lines if l.startswith(("chunk ", "27 ", "174 "))) + "\n"
    check(got == want, game_tests.difference(got, want))
    print("\n".join(l for l in lines if l.startswith("[stats]") or l.endswith(" ms")))


def test_game_title():
    """The original game's title screen as on the PC, with the arrow; "Options...", "Done" and "Quit Game" work. This takes about eight minutes.
    Without -Xstats, which looks at the clock so often that the emulator's time would run away."""
    if not game_tests.JAR.exists():
        return
    card = build_board.OUT / "card/java"
    image, symbols = build_board.built()

    def click(at, dx, dy):
        return {at: [(dx, dy, 0, 0)], at + 1: [(0, 0, 1, 0)], at + 2: [(0, 0, 0, 0)]}
    actions = {1: [(-315, -40, 0, 0)], **click(16, 195, 200), **click(24, 120, 35), **click(32, 100, -35)}
    b = board_emu.Board(image, symbols, run=(card / "minecraft.txt").read_text().replace("-Xstats ", ""), files={"/java/mc.jar": game_tests.JAR.read_bytes()}, seconds=1800, tick=3000, pictures=True, actions=actions)
    try:
        ends(b, 0)
    finally:
        np.save(build_board.OUT / "title.npy", np.array(b.windows()))       # to look at; it stays in build
        (build_board.OUT / "title.txt").write_text(b.log + f"C stack {b.stack_used()} bytes, {b.library_calls} library calls, {b.file_calls} file calls\n", "utf-8")
    pictures = [p.astype(int) for p in b.windows()]
    before, there, back = pictures[14], pictures[22], pictures[30]
    check(not game_tests.wrong_title(before), "title:", game_tests.wrong_title(before))
    check((before[200:210, 5] == 0).all() and (before[205, 7] == 255).all(), "no arrow")
    check(all(game_tests.framed(there, *box) for box in ((120, 296, 520, 336), (120, 344, 520, 384), (10, 128, 310, 168))) and game_tests.wrong_title(there), "no options")
    check(all(game_tests.framed(back, *box) for n, box in enumerate(game_tests.BUTTONS) if n != 4) and game_tests.colors(back[150:215]) >= 200, "not back at the title")


def memory_left(b):
    """What plat_ram can still give, in bytes: page tables and threads need more the longer a program runs."""
    size = int(re.search(r"ARENA = (\d+) \* 1024", (ROOT / "src/board/plat_board.c").read_text("utf-8"))[1]) * 1024
    return size - int.from_bytes(b.uc.mem_read(b.address("arena_used"), 4), "little")


def in_world(name, events, **options):
    """@minecraft with the settled world on the card, driven by events for make_world.start. The board, and the folder with what the card has afterwards."""
    card, world = build_board.OUT / "card/java", make_world.make()
    image, symbols = build_board.built()
    folder = build_board.OUT / f"run-{name}"
    shutil.rmtree(folder, ignore_errors=True)
    saves = "/java/.minecraft/saves/New World"
    files = {"/java/mc.jar": game_tests.JAR.read_bytes(), "/java/.minecraft/options.txt": (card / ".minecraft/options.txt").read_bytes()}
    files |= {f"{saves}/{p.relative_to(world).as_posix()}": p.read_bytes() for p in world.rglob("*") if p.is_file()}
    files |= {f"/java/.minecraft/resources/newsound/{p.relative_to(game_tests.SOUNDS).as_posix()}": p.read_bytes() for p in game_tests.SOUNDS.rglob("*.ogg")}
    actions, x, y, keys = {}, 320, 240, []
    for frame, what in sorted(events, key=lambda e: e[0]):
        word, *rest = what.split()
        if word == "mouse":
            to = int(rest[0]), int(rest[1])
            actions.setdefault(frame, []).append((to[0] - x, to[1] - y, 0, 0))
            x, y = to
        else:
            keys.append(f"{frame} {what}")
    for frame, more in pressed("\n".join(keys)).items():
        actions.setdefault(frame, []).extend(more)
    b = board_emu.Board(image, symbols, run=(card / "minecraft.txt").read_text().replace("-Xstats ", ""), files=files, seconds=7200, tick=3000, pictures=True, actions=actions, keeps=150, **options)
    try:
        status = b.run()
    finally:
        for path, data in b.files.items():
            if path.startswith("/java/.minecraft/"):
                out = folder / path[6:]
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(data)
        (folder / "log.txt").write_text(b.log + f"C stack {b.stack_used()} bytes, {memory_left(b)} bytes of memory left, {b.library_calls} library calls, {b.file_calls} file calls, {b.reads} swap reads, {b.writes} swap writes\n", "utf-8")
        np.save(folder / "pictures.npy", np.array([p for n, p in enumerate(b.windows()) if p is not None and (n % 20 == 0 or n > len(b.windows()) - 12)]))
    check(memory_left(b) >= 48 * 1024, "only", memory_left(b), "bytes of memory are left", b.log[-600:])
    return b, status, folder


def test_game_save():
    """The whole goal in the emulator: load, walk with Scroll Lock, dig, save, quit; the PC build finds the hole. Takes long."""
    if not game_tests.JAR.exists():
        return
    at = game_tests.ENTERED + 10
    events = [*make_world.load(), (at, "mouse 20 240"), (at + 3, "key SCROLL down"), (at + 4, "key SCROLL up"), (at + 5, "key W down"), (at + 6, "key W up"), (at + 10, "key W down"), (at + 11, "key W up"),
              (at + 13, "mouse 20 470"), (at + 18, "button 0 down"), (at + 19, "button 0 up"), (at + 44, "button 0 down"), (at + 45, "button 0 up"), (at + 47, "key SCROLL down"), (at + 48, "key SCROLL up"), *make_world.leave(at + 52, 20, 470), *game_tests.quit_game(at + 95, 20, 577)]
    b, status, folder = in_world("save", events)
    check(status == 0 and b.log.endswith("exit 0\n"), status, b.log[-1500:])
    world, saved = make_world.make(), folder / ".minecraft/saves/New World"
    check(game_tests.away(world, saved) > 0.3, "the player went", game_tests.away(world, saved))
    check(game_tests.broken(world, saved), "no block is missing")
    check(not re.search("draws nothing|does nothing", b.log), b.log)
    check(b.stack_used() < build_board.STACK - 6 * 1024, "C stack", b.stack_used())
    before = b.windows()[at + 50]
    pc = folder / "pc"
    shutil.copytree(saved, pc / ".minecraft/saves/New World")
    (again,), _ = game_tests.play(pc, [*make_world.load(), (game_tests.ENTERED + 12, "close")], "-Xframes=30000", frames=[game_tests.ENTERED + 10])
    check(game_tests.unlike(before, again) < 4, "the PC build shows another world:", game_tests.unlike(before, again))


def test_game_full():
    """A save writes over the old chunks and needs no room, but level.dat_new is written beside level.dat. The card has 200 bytes left then: the log says so, the title comes back, and the world can still be loaded."""
    if not game_tests.JAR.exists():
        return
    at = game_tests.ENTERED + 10
    b, status, folder = in_world("full", [*make_world.load(), *make_world.leave(at), *game_tests.quit_game(at + 45)], full=(game_tests.ENTERED + 5, 200))
    check(status == 0 and "No space left on device" in b.log, status, b.log[-1500:], "bytes left:", b.full)
    title = b.windows()[-2].astype(int)              # with the arrow on "Quit Game", which has another frame then
    check(all(game_tests.framed(title, *box) for n, box in enumerate(game_tests.BUTTONS) if n != 4) and game_tests.colors(title[150:215]) >= 200, "the title did not come back")
    pc = folder / "pc"
    shutil.copytree(folder / ".minecraft/saves/New World", pc / ".minecraft/saves/New World")
    game_tests.play(pc, [*make_world.load(), (game_tests.ENTERED + 12, "close")], "-Xframes=30000")


FIRST = ("game.save", "game.full", "game.title", "game.world", "java.Numbers", "java.Library", "java.Threads", "java.swap.Library")       # the slowest


def tests():
    found = {k[5:].replace("_", ".", 1): v for k, v in globals().items() if k.startswith("test_") and callable(v)}
    found.update({f"java.{n}": partial(same_as_java, n) for n in java_names()})
    found.update({f"java.swap.{n}": partial(swaps, n) for n in ("Garbage", "Threads", "Library", "Reflect")})
    found.update({f"feature.{n}": partial(feature, n) for n in feature_tests.features()})
    return found


def one(name):
    start = time.time()
    try:
        tests()[name]()
        return name, None, time.time() - start
    except Exception as error:
        return name, f"{type(error).__name__}: {error}", time.time() - start


def main():
    sys.stdout.reconfigure(errors="backslashreplace")
    wanted = [a for a in sys.argv[1:] if not a.startswith("-")]
    try:
        build_pc.build()
        java_tests.compile_java()
        feature_tests.prepare()
        sound_tests.compile_programs()
        build_board.build_card()
    except Exception as error:
        sys.exit(f"BUILD FAILED\n{error}")
    names = [n for n in tests() if not wanted or any(w.lower() in n.lower() for w in wanted)]
    names.sort(key=lambda n: n not in FIRST)
    failed = 0
    with ProcessPoolExecutor(min(8, max(2, (os.cpu_count() or 4) - 4))) as pool:
        for job in as_completed([pool.submit(one, n) for n in names]):
            name, problem, seconds = job.result()
            if problem:
                failed += 1
                print(f"FAIL {name}: {problem}")
            elif "-t" in sys.argv:
                print(f"{name} {seconds:.0f} s")
    print(f"{len(names) - failed} passed, {failed} failed")
    return 1 if failed or not names else 0


if __name__ == "__main__":
    sys.exit(main())
