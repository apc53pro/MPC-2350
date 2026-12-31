"""The Java tests: each program must print the same on our VM as on real Java 8."""
import hashlib
import re
import shutil
import zipfile
from pathlib import Path

import build_pc
from build_pc import JDK, OUT, ROOT, RT, BuildError, run

CLASSES = OUT / "classes"
ODD = ["OddStack", "OddWide", "OddJsr", "OddBig", "OddFar"]         # written by tests/gen/Odd.java
EARLY = {*ODD, "Numbers", "Flow", "Objects", "Calls", "Arrays2", "Throwing", "Init", "Garbage", "Full", "Deep"}     # these also run without the library's startup
SPECIAL = {"Sleepers", "Script"}               # another test runs these, with settings of its own


def compile_java():
    sources = sorted(ROOT.glob("tests/java/*.java"))
    generator = ROOT / "tests/gen/Odd.java"
    mark = OUT / "classes.done"
    others = [p for part in ("jar", "resources") for p in sorted(ROOT.glob(f"tests/java/{part}/**/*")) if p.is_file()]
    if not mark.exists() or any(s.stat().st_mtime > mark.stat().st_mtime for s in [*sources, *others, generator]):
        CLASSES.mkdir(exist_ok=True)
        run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-XDignore.symbol.file", "-encoding", "UTF-8", "-d", CLASSES, *sources)
        (OUT / "gen").mkdir(exist_ok=True)
        run(JDK / "bin/javac", "-nowarn", "-XDignore.symbol.file", "-d", OUT / "gen", generator)
        run(JDK / "bin/java", "-cp", OUT / "gen", "Odd", CLASSES)
        shutil.copytree(ROOT / "tests/java/resources", CLASSES, dirs_exist_ok=True)
        small_jars()
        mark.touch()
    return ODD + [s.stem for s in sources if s.stem not in SPECIAL and "void main(" in s.read_text("utf-8")]


def small_jars():
    """small.jar: its manifest names a folder with a space in its name, a jar that does not exist, and other.jar."""
    source, made = ROOT / "tests/java/jar", OUT / "small"
    made.mkdir(exist_ok=True)
    run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-d", made, *source.glob("*/*.java"))
    with zipfile.ZipFile(CLASSES / "small.jar", "w", zipfile.ZIP_DEFLATED) as z:
        z.write(source / "MANIFEST.MF", "META-INF/MANIFEST.MF")
        z.write(source / "both.txt", "both.txt")
        z.write(made / "small/Main.class", "small/Main.class")
    with zipfile.ZipFile(CLASSES / "other.jar", "w") as z:
        z.write(made / "other/Helper.class", "other/Helper.class")
    (CLASSES / "more classes/extra").mkdir(parents=True, exist_ok=True)
    shutil.copy(made / "extra/Extra.class", CLASSES / "more classes/extra/Extra.class")


def first_line(source, tag):
    m = re.search(rf"^// {tag}: (.*)$", source, re.M)
    return m[1].split() if m else []


def expected(name, folder, execute, args, extra):
    """Real Java's answer, kept until the classes change."""
    key = hashlib.sha256(b"".join(p.read_bytes() for p in [*sorted(CLASSES.glob("*.class")), *sorted(CLASSES.glob("*.jar"))] if p.stem.split("$")[0] in (name, "T") or (name == "Loaders" and p.suffix == ".jar")) + repr((args, extra)).encode()).hexdigest()[:20]
    kept = OUT / "expected" / f"{name}-{key}.txt"
    if kept.exists():
        return eval(kept.read_text("utf-8"))
    place = Path(folder) / "real"              # so that ours finds no files of its
    place.mkdir()
    code, out, err = execute([JDK / "bin/java", "-Xint", *extra, "-cp", CLASSES, name, *args], place)
    answer = code, clean(out), clean(err)
    kept.parent.mkdir(exist_ok=True)
    part = place / "expected"
    part.write_text(repr(answer), "utf-8")
    try:
        part.replace(kept)                  # at once: another test may want it
    except PermissionError:
        pass                                # another test has just written or is reading the same answer
    return answer


def clean(data):
    return data.replace(b"\r\n", b"\n").decode("utf-8", "replace")


def steady(source, text):
    """Without the parts that differ at each run, such as times: `// changing: regular expression`."""
    m = re.search(r"^// changing: (.*)$", source, re.M)
    return re.sub(m[1], "#", text) if m else text


def difference(want, got):
    a, b = want.split("\n"), got.split("\n")
    for i, (x, y) in enumerate(zip(a + [None] * len(b), b + [None] * len(a))):
        if x != y:
            return f"line {i + 1}: wanted {x!r}, got {y!r}"
    return "?"


def collect(settings):
    from run_tests import execute
    names = compile_java()
    for name in names:
        source = "" if name in ODD else (ROOT / f"tests/java/{name}.java").read_text("utf-8")
        args, extra, other = first_line(source, "args"), first_line(source, "settings"), first_line(source, "reference")
        less = first_line(source, "smaller")
        if any(a.startswith("-Xframes") for a in settings):
            less = first_line(source, "swapping")
        elif not {"-Xshake", "-Xgc-always"} & set(settings):
            less = []
        if less:
            args = less
            print(f"{name} runs with smaller counts")

        def one(folder, name=name, source=source, args=args, extra=extra, other=other, early=False):
            want = expected(name, folder, execute, args, other)
            got = execute([build_pc.JAVA, *(["-Xtest"] if early else []), *extra, *settings, "-cp", CLASSES, name, *args], folder)
            want = [want[0], steady(source, want[1]), want[2]]
            code, out, err = got[0], steady(source, clean(got[1])), clean(got[2])
            if out != want[1]:
                return f"output {difference(want[1], out)}\n{err[-1500:]}"
            if code != want[0] or (err != want[2] and not early):
                return f"status {code}, wanted {want[0]}; errors {difference(want[2], err)}\n{err[-1500:]}"
            return None
        if name in EARLY:
            yield f"early.{name}", lambda folder, one=one: one(folder, early=True)
        if (ROOT / "src/native_lang.c").exists():
            yield f"java.{name}", one


def script(settings):
    """JavaScript with Nashorn, which is part of Java 8 and is made of method handles."""
    small = [a for a in settings if a.startswith(("-Xstore", "-Xnursery"))]
    if small:
        print("script.Script runs without", *small, "(it would take many minutes)")
        settings = [a for a in settings if a not in small]
    def one(folder):
        from run_tests import execute
        want = expected("Script", folder, execute, [], [])
        nashorn = build_pc.library.LIB / "ext/nashorn.jar"
        code, out, err = execute([build_pc.JAVA, *settings, "-cp", f"{CLASSES};{nashorn}", "Script"], folder)
        if (code, clean(out), clean(err)) != want:
            return f"status {code}, output {difference(want[1], clean(out))}; errors {difference(want[2], clean(err))}\n{clean(err)[-1500:]}"
        return None
    return "script.Script", one


def opcodes_wanted():
    lines = (ROOT / "tests/gen/expected_opcodes.txt").read_text("utf-8").split("\n")
    return {int(line.split()[0]): line.split()[1] for line in lines if line}


def coverage(names):
    """All tests together must run every opcode of Java 8. This runs each program once more, with counts."""
    from concurrent.futures import ThreadPoolExecutor
    from run_tests import execute

    def one(folder):
        def counts(name):
            source = "" if name in ODD else (ROOT / f"tests/java/{name}.java").read_text("utf-8")
            place = folder / name
            place.mkdir()
            args = first_line(source, "smaller") or first_line(source, "args")
            err = execute([build_pc.JAVA, "-Xcount", *first_line(source, "settings"), "-cp", CLASSES, name, *args], place)[2]
            return {int(n) for n in re.findall(r"^\[count\] op (\d+) ", clean(err), re.M)}
        with ThreadPoolExecutor(4) as pool:
            seen = set().union(*pool.map(counts, names))
        wanted = opcodes_wanted()
        missing, extra = sorted(set(wanted) - seen), sorted(seen - set(wanted))
        if missing or extra:
            return f"never run: {', '.join(wanted[n] for n in missing)}; not expected: {extra}"
        return None
    return "coverage.opcodes", one


def library_names():
    """The class library is the one for Linux."""
    def one(folder):
        import zipfile
        names = set(zipfile.ZipFile(build_pc.RT).namelist())
        missing = {"java/io/UnixFileSystem.class", "sun/nio/fs/UnixNativeDispatcher.class", "java/lang/Object.class"} - names
        return f"missing: {missing}" if missing or "java/io/WinNTFileSystem.class" in names else None
    return "library.names", one
