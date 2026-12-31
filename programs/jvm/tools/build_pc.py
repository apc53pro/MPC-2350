"""Builds the VM for the PC: build/pc/java.exe, the unit tests, and the replacement Java classes."""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import library
import screen

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/pc"
MINGW = Path(os.environ.get("MINGW", "C:/msys64/mingw64/bin"))
JDK = Path(os.environ.get("JDK8", "C:/Program Files/Zulu/zulu-8"))
RT = library.LIB / "rt.jar"
FLAGS = ["-std=gnu11", "-Wall", "-Wextra", "-Wno-missing-field-initializers", "-Werror", "-O2", "-g", "-ffp-contract=off", "-fno-strict-aliasing"]
MIXER = ROOT / "src/plat_sound_pc.cpp"
JAVA = OUT / "java.exe"           # the one that build() made last
ENV = {**os.environ, "PATH": f"{MINGW}{os.pathsep}{os.environ['PATH']}"}


class BuildError(RuntimeError):
    pass


def run(*args):
    result = subprocess.run([str(a) for a in args], capture_output=True, text=True, env=ENV)
    if result.returncode:
        raise BuildError((result.stdout + result.stderr).strip()[:6000])


def newer(target, sources):
    return target.exists() and all(target.stat().st_mtime >= s.stat().st_mtime for s in sources)


def build(aligned=False):
    """With aligned, java-aligned.exe instead: it stops at a misaligned access, as the board does for 8 bytes."""
    global JAVA
    try:
        library.ensure()
    except library.LibraryError as error:
        raise BuildError(str(error)) from None
    JAVA = OUT / ("java-aligned.exe" if aligned else "java.exe")
    flags = [*FLAGS, "-fsanitize=alignment", "-fsanitize-trap=alignment"] if aligned else FLAGS
    objects = OUT / ("obj-aligned" if aligned else "obj")
    objects.mkdir(parents=True, exist_ok=True)
    headers = [*ROOT.glob("src/*.h"), *ROOT.glob("src/*.inc"), *ROOT.glob("tests/unit/*.h"), *ROOT.glob("src/board/*"), ROOT.parents[1] / "audio_mixer.h", ROOT.parents[1] / "native_abi.h", Path(__file__)]
    sources = [*sorted(ROOT.glob("src/*.c")), MIXER]
    units = [] if aligned else sorted(ROOT.glob("tests/unit/*.c"))
    obj = {s: objects / (s.stem + ".o") for s in sources + units}

    tests_source = {u: [t for t in sources if f'"../../src/{t.name}"' in u.read_text("utf-8")] for u in units}     # some include the source that they test

    def compile_one(s):
        if not newer(obj[s], [s, *headers, *tests_source.get(s, [])]):
            run(MINGW / "gcc", *(["-std=gnu++20", "-fno-exceptions", "-fno-rtti", *flags[1:]] if s is MIXER else flags), "-c", s, "-o", obj[s])

    def link(target, objects):
        if not newer(target, objects):
            run(MINGW / "gcc", "-static", *objects, "-o", target)

    if not newer(OUT / "mixer.dll", [MIXER, *headers]):         # for the board's emulator
        run(MINGW / "gcc", "-std=gnu++20", "-fno-exceptions", "-fno-rtti", *FLAGS[1:], "-DMIXER_ONLY", "-shared", "-static", MIXER, "-o", OUT / "mixer.dll")
    try:
        problem = screen.build(MINGW, ENV)
    except RuntimeError as error:
        raise BuildError(str(error)) from None
    if problem:
        print(f"no pictures: {problem}")
    with ThreadPoolExecutor() as pool:
        list(pool.map(compile_one, sources + units))
        common = [obj[s] for s in sources if s.stem != "main"]
        jobs = [(OUT / (u.stem + ".exe"), [obj[u], *(obj[s] for s in sources if s.stem != "main" and s not in tests_source[u])]) for u in units]
        if (ROOT / "src/main.c").exists():
            jobs.append((JAVA, [*common, obj[ROOT / "src/main.c"]]))
        list(pool.map(lambda j: link(*j), jobs))
    overlay = sorted(ROOT.glob("overlay/**/*.java"))
    stamp = OUT / "overlay.done"
    names = "\n".join(map(str, overlay))
    if not newer(stamp, overlay) or stamp.read_text() != names:
        shutil.rmtree(OUT / "overlay", ignore_errors=True)
        (OUT / "overlay").mkdir()
        run(JDK / "bin/javac", "-nowarn", "-XDignore.symbol.file", "-g:source,lines", f"-Xbootclasspath:{RT};{library.LIB / 'jce.jar'}", "-d", OUT / "overlay", *overlay)
        stamp.write_text(names)


if __name__ == "__main__":
    try:
        build("--aligned" in sys.argv)
    except BuildError as error:
        sys.exit(str(error))
