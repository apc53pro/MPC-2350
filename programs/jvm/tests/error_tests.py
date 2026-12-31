"""Programs that fail: our VM must report the same exceptions and exit status as real Java."""
import re
import time
import shutil
import zipfile

import build_pc
from build_pc import JDK, OUT, ROOT, run
from java_tests import clean, difference

FOLDER = OUT / "errors"
# test: (class, arguments, exactly the same text?)
CASES = {
    "other_indy": ("OtherIndy", [], False),
    "uncaught": ("Uncaught", [], True),
    "exit": ("Uncaught", ["7"], True),
    "missing": ("Nowhere", [], True),
    "missing_package": ("no.such.Main", [], True),
    "no_main": ("NoMain", [], False),
    "init": ("InitFails", [], False),
    "damaged": ("Damaged", [], False),
    "cut": ("Cut", [], False),
    "version": ("Version", [], False),
    "other_name": ("OtherName", [], False),
    "changed": ("Changed", [], True),
}


def prepare():
    sources = sorted(ROOT.glob("tests/errors/*.java"))
    mark = OUT / "errors.done"
    if mark.exists() and all(p.stat().st_mtime < mark.stat().st_mtime for p in [*sources, *ROOT.glob("tests/errors/later/*.java"), ROOT / "tests/error_tests.py"]):
        return
    FOLDER.mkdir(exist_ok=True)
    run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-d", FOLDER, *sources)
    run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-cp", FOLDER, "-d", FOLDER, *ROOT.glob("tests/errors/later/*.java"))
    (FOLDER / "Lost.class").unlink()
    good = (FOLDER / "Uncaught.class").read_bytes()
    (FOLDER / "Damaged.class").write_bytes(b"\xca\xfe\xba\xbd" + good[4:])
    (FOLDER / "Cut.class").write_bytes(good[:300])
    (FOLDER / "Version.class").write_bytes(good[:6] + b"\0\x35" + good[8:])
    shutil.copy(FOLDER / "Uncaught.class", FOLDER / "OtherName.class")
    indy = FOLDER / "OtherIndy.class"
    indy.write_bytes(indy.read_bytes().replace(b"LambdaMetafactory", b"LambdaMetafactorz"))
    mark.touch()


def many_jars(folder):
    """main.jar, whose manifest names 100 more jars; the last one has the class it needs."""
    source = folder / "Main.java"
    source.write_text("public class Main { public static void main(String[] a) throws Exception { System.out.println(new Last()); System.out.println(Main.class.getResource(\"/n50.txt\") != null); } } class Last { public String toString() { return \"found\"; } }")
    run(JDK / "bin/javac", "-d", folder, source)
    for i in range(100):
        with zipfile.ZipFile(folder / f"library-{i}.jar", "w") as z:
            z.writestr(f"n{i}.txt", "x")
            if i == 99:
                z.write(folder / "Last.class", "Last.class")
    path = "Class-Path: " + " ".join(f"library-{i}.jar" for i in range(100))
    lines = [path[:70]] + [" " + path[i:i + 69] for i in range(70, len(path), 69)]
    with zipfile.ZipFile(folder / "main.jar", "w") as z:
        z.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\nMain-Class: Main\n" + "\n".join(lines) + "\n\n")
        z.write(folder / "Main.class", "Main.class")


def names(text):
    """The exceptions reported, in order, without repeats."""
    found = re.findall(r"\b(?:java|sun)\.[\w.$]*(?:Error|Exception)\b", text)
    return [n for i, n in enumerate(found) if n not in found[:i]]


# What real Java can do and ours cannot: it must say so and end.
REFUSED = {
    "long_lambda": ("LongLambda", "java.lang.InternalError: a lambda in LongLambda is too large"),
}


def collect(settings):
    from run_tests import execute
    prepare()

    def hundred(folder):
        many_jars(folder)
        got = execute([build_pc.JAVA, *settings, "-jar", "main.jar"], folder)
        return None if got[0] == 0 and clean(got[1]) == "found\ntrue\n" and not got[2] else f"{got[0]}: {clean(got[1])} {clean(got[2])[:1500]}"
    yield "jar.hundred", hundred
    for test, (name, message) in REFUSED.items():
        def refused(folder, name=name, message=message):
            code, _, err = execute([build_pc.JAVA, *settings, "-cp", FOLDER, name], folder)
            return None if code == 1 and message in clean(err) else f"status {code}: {clean(err)[:1500]}"
        yield f"errors.{test}", refused
    for test, (name, args, exact) in CASES.items():
        def one(folder, name=name, args=args, exact=exact):
            want = execute([JDK / "bin/java", "-cp", FOLDER, name, *args], folder)
            got = execute([build_pc.JAVA, *settings, "-cp", FOLDER, name, *args], folder)
            a, b = clean(want[2]), clean(got[2])
            if want[0] != got[0] or clean(want[1]) != clean(got[1]):
                return f"status {got[0]}, wanted {want[0]}; output {clean(got[1])!r}, wanted {clean(want[1])!r}\n{b}"
            if exact:
                return None if a == b else f"errors {difference(a, b)}"
            if names(a) != names(b) or name not in b:
                return f"wanted {names(a)} and {name}, got:\n{b}\nreal Java:\n{a}"
            return None
        yield f"errors.{test}", one

    for how, status in (("return", 0), ("exit", 3), ("throw", 1)):
        def end(folder, how=how, status=status):
            code, _, err = execute([build_pc.JAVA, *settings, "-cp", FOLDER, "FilesEnd", how], folder)
            data = (folder / "end.txt").read_bytes()
            return None if code == status and data == (b"abcdefghijklmnopqrstuvwxyz" * 193)[:5000] else f"status {code}, {len(data)} bytes: {clean(err)}"
        yield f"errors.files_{how}", end

    def jars(folder):
        """Reading a class takes at most two reads, and the directories a few more."""
        code, _, err = execute([build_pc.JAVA, *settings, "-Xstats", "-verbose:class", "-cp", OUT / "classes", "Hello"], folder)
        text = clean(err)
        reads, classes = int(re.search(r"jars: (\d+) reads", text)[1]), len(re.findall(r"^\[Loaded \S+\]$", text, re.M))
        return None if code == 0 and classes > 150 and reads <= 2 * classes + 250 else f"status {code}, {reads} reads for {classes} classes"
    yield "jar.reads", jars

    def clock(folder):
        """With -Xclock, waiting takes as long as the program asked, by its own clock and outside. Only work is made to look faster."""
        start = time.monotonic()
        code, out, err = execute([build_pc.JAVA, *settings, "-Xclock=10", "-cp", OUT / "classes", "Clocks"], folder)
        if code or clean(out).count(" right\n") != 5:
            return f"status {code}: {clean(out)} {clean(err)}"
        took = time.monotonic() - start
        if took > 60:
            return f"{took:.1f} s"
        start = time.monotonic()
        code, out, err = execute([build_pc.JAVA, *settings, "-Xclock=1000", "-cp", OUT / "classes", "Sleepers", "3000000"], folder)
        took = time.monotonic() - start
        if code or clean(out) != "true true true true true\nfalse true true\ntrue true\n" or not 1.6 < took < 90:
            return f"status {code}, {took:.1f} s: {clean(out)} {clean(err)}"
        for bad in ("-Xpicture=1001", "-Xpicture=x"):
            code, out, err = execute([build_pc.JAVA, *settings, bad, "-cp", OUT / "classes", "Clocks"], folder)
            if code != 2 or f"{bad}: a number from 0 to 1000 is needed" not in clean(err):
                return f"{bad}: status {code}: {clean(err)}"
        return None
    yield "errors.clock", clock

    small = OUT / "classes/small.jar"

    def both(folder, *arguments, exact=False):
        """Real Java and ours with the same arguments. The frames of the library's class loaders may differ."""
        want, got = execute([JDK / "bin/java", *arguments], folder), execute([build_pc.JAVA, *settings, *arguments], folder)
        def seen(r):
            err = clean(r[2]) if exact else re.sub(r"\tat (?:java\.net\.URLClassLoader|java\.lang\.ClassLoader|sun\.misc\.Launcher).*\n", "", clean(r[2]))
            return r[0], clean(r[1]).replace(";", ":"), err          # Linux separates paths with ":"
        return None if seen(want) == seen(got) else f"wanted {seen(want)}, got {seen(got)}"
    yield "jar.main", lambda folder: both(folder, "-jar", small, "one", exact=True)
    yield "jar.main_misses", lambda folder: both(folder, "-jar", small, "one", "two")
    yield "jar.main_none", lambda folder: both(folder, "-jar", "none.jar", exact=True)
    yield "jar.main_no_manifest", lambda folder: both(folder, "-jar", OUT / "classes/other.jar", exact=True)
    yield "jar.on_path", lambda folder: both(folder, "-cp", f"{small};nowhere", "small.Main", "x", exact=True)

    def without(folder):
        with zipfile.ZipFile(folder / "P.JAR", "w") as z:
            z.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\n\nName: x\nMain-Class: No\n\n")
        return both(folder, "-jar", "P.JAR", exact=True)
    yield "jar.main_no_attribute", without

    def capitals(folder):
        shutil.copy(small, folder / "SMALL.JAR")
        shutil.copy(OUT / "classes/other.jar", folder / "other.jar")
        shutil.copytree(OUT / "classes/more classes", folder / "more classes")
        return both(folder, "-jar", "SMALL.JAR", exact=True)
    yield "jar.capitals", capitals

    def program_jar(folder, change=lambda data: data, packing=zipfile.ZIP_DEFLATED):
        path = folder / "p.jar"
        with zipfile.ZipFile(path, "w", packing) as z:
            for name in ("Uncaught.class", *(p.name for p in FOLDER.glob("Uncaught$*.class"))):
                z.write(FOLDER / name, name)
        path.write_bytes(change(path.read_bytes()))
        code, out, err = execute([build_pc.JAVA, *settings, "-cp", path, "Uncaught", "7"], folder)
        return code, clean(out), clean(err)

    def packed(folder):
        want = execute([JDK / "bin/java", "-cp", FOLDER, "Uncaught", "7"], folder)
        got = program_jar(folder)
        return None if got == (want[0], clean(want[1]), clean(want[2])) else str(got)
    yield "jar.packed", packed

    def cut(folder):
        code, out, err = program_jar(folder, lambda data: data[:-1000])
        return None if code == 1 and re.match(r"java: \S+p\.jar cannot be opened: error in opening zip file\n", err) and "Uncaught" in err and err.count("p.jar") == 1 else f"{code} {out} {err}"
    yield "jar.cut", cut
    for packing in (zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED):
        def damaged(folder, packing=packing):
            code, out, err = program_jar(folder, lambda data: data[:300] + bytes([data[300] ^ 4]) + data[301:], packing)
            return None if code == 2 and re.fullmatch(r"java: \S+p\.jar is damaged at Uncaught\.class\n", err) else f"{code} {out} {err}"
        yield f"jar.damaged{packing}", damaged

    def swap_left(folder):
        swap = folder / "swap.bin"
        code, out, err = execute([build_pc.JAVA, "-Xframes=16", f"-Xswap={swap}", "-cp", FOLDER, "Uncaught", "0"], folder)
        return "the swap file is still there" if swap.exists() else None if code == 0 else clean(err)
    yield "errors.swap_left", swap_left
