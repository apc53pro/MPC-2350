"""Builds java.narm for the MPC-2350: build/board/java.narm, with the classes most programs need in flash.

python tools/build_board.py            builds it
python tools/build_board.py --classes  first makes boot_classes.txt again, from what the test programs load
python tools/build_board.py --card     also the folder for the SD card, build/board/card/java

java.narm then holds classes of OpenJDK (GPL version 2 with the Classpath exception): it stays out of the repository.
"""
import contextlib
import hashlib
import io
import pickle
import re
import shutil
import subprocess
import tempfile
import sys
import time
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests"), str(ROOT.parent / "hl1/tools")]
import build_narm  # noqa: E402
import narm_image  # noqa: E402
import build_pc  # noqa: E402
import library
import make_world  # noqa: E402

OUT = ROOT / "build/board"
LIST = ROOT / "tools/boot_classes.txt"
JARS = [library.LIB / n for n in library.JARS]
STACK = 24576
WARNINGS = ["-Wall", "-Wextra", "-Wno-missing-field-initializers", "-Wno-format", "-Werror"]       # uint32_t is a long here; the PC build checks the formats
BOARD = ROOT / "src/board"


def sources():
    shared = [s for s in sorted(ROOT.glob("src/*.c")) if s.stem not in ("main", "plat_pc", "plat_gpu_pc")]
    return [*shared, *(s for s in sorted(BOARD.glob("*.c")) if s.stem != "runtime")]


# tests/java/Board.java measures loading the first two from there; the rest would fill the flash block with XML and pictures.
FROM_CARD = ("java/util/Observable", "java/util/TimerTask", "com/sun/org/", "com/sun/imageio/", "javax/imageio/", "javax/xml/", "org/w3c/", "org/xml/", "java/awt/", "sun/awt/", "sun/java2d/", "java/lang/management/", "sun/management/", "javax/management/", "com/sun/jmx/")


JAVAC = "-Xstats -cp lib/tools.jar com.sun.tools.javac.Main -d classes\n"         # /java/javac.txt
HELLO = '''public class Hello {
    public static void main(String[] args) {
        Runnable r = () -> System.out.println("hello from the board");
        r.run();
    }
}
'''


def boot_jar():
    """The jar that lies in flash: the replacement classes, and those named in boot_classes.txt."""
    from board_emu import jar
    names = [n for n in LIST.read_text("utf-8").split() if not n.startswith(FROM_CARD)]
    classes = {}
    for path in reversed(JARS):
        with zipfile.ZipFile(path) as z:
            there = set(z.namelist())
            classes.update({n + ".class": z.read(n + ".class") for n in names if n + ".class" in there})
    if len(classes) != len(names):
        raise build_narm.BuildError(f"not in the library: {[n for n in names if n + '.class' not in classes][:5]}")
    overlay = build_pc.OUT / "overlay"
    classes.update({p.relative_to(overlay).as_posix(): p.read_bytes() for p in overlay.rglob("*.class")})
    return jar(classes)


def check_code_reservations(info, raw):
    """Check the final NARM records, including the two initialized pointers."""
    image = narm_image.NarmImage(raw)
    for kind, symbol, size in ((narm_image.CODE_SRAM, "jit_sram_start", info.rx_sram),
                               (narm_image.CODE_PSRAM, "jit_psram_start", info.rx_psram)):
        section = image.section(kind)
        if (not size or section.memory_bytes != size or section.file_bytes or
                section.flags != build_narm.SECTION_FLAG_OPTIONAL):
            raise build_narm.BuildError(f"invalid executable RAM reservation for {symbol}")
        patch, offset = info.symbols.get(symbol, (None, None))
        if (patch != narm_image.DATA or
                narm_image.Relocation(offset, 0, patch, kind, narm_image.RELOC_ADDRESS) not in image.relocations):
            raise build_narm.BuildError(f"missing RAM code address relocation for {symbol}")


def build_java(out):
    """Builds it if anything has changed. Returns build_narm's figures, and the size of the jar as `assets`."""
    build_pc.build()
    files = [*sources(), *ROOT.glob("src/*.h"), *ROOT.glob("src/*.inc"), *BOARD.glob("*"), LIST, Path(__file__), Path(build_narm.__file__), *(build_pc.OUT / "overlay").rglob("*.class")]
    files.append(ROOT.parents[1] / "native_code_write.h")
    key = hashlib.sha256(b"".join(f.name.encode() + f.read_bytes() for f in files)).hexdigest()
    kept = out.with_suffix(".pickle")
    if out.exists() and kept.exists():
        old, info = pickle.loads(kept.read_bytes())
        if old == key:
            return info
    build_narm.RUNTIME = BOARD / "runtime.c"        # not Half-Life's, whose mathematics is rough
    assets = boot_jar()
    assets = len(assets).to_bytes(4, "little") + assets        # plat_board.c needs the length
    said = io.StringIO()
    with contextlib.redirect_stderr(said):
        info = build_narm.build(sources(), out, name="java", includes=[ROOT / "src"], defines=[f"C_STACK_BYTES={STACK}", f"BUILD_SECONDS={int(time.time())}"], stack=STACK, flags=WARNINGS, assets=assets)
    for line in said.getvalue().splitlines():
        if "-size enums" not in line:               # of the compiler's own library, where it does not matter
            print(line, file=sys.stderr)
    check_code_reservations(info, out.read_bytes())
    info.assets = len(assets)
    kept.write_bytes(pickle.dumps((key, info)))
    return info


README = """The Java VM for the MPC-2350, milestones 3 to 8
=============================================

1. Copy this folder, java, to the root of the SD card. If there is an old /java, delete it first (keep what is yours).
   It needs /java/lib with the class library and the compiler; "python tools/build_board.py --card --library" adds it.
2. Start /java/java.narm. The first start installs it in flash, about 6 MB.
3. It asks what to run: "java ". Type @screen and press Enter. This checks the graphics by itself and measures them; after
   "all right" a square follows the mouse, turns red, green or blue with its buttons, and each key makes a bar at the
   bottom. Escape ends it, or a minute. Press Escape again and keep /java/out.txt; the next start writes a new one.
4. Start it again and type @real: files, jars, threads. At the end it must say "all right". Keep out.txt again.
5. Start it again and type @javac src/Hello.java. This compiles a program on the board, which takes a few minutes.
6. Start it again and type Hello. It must say "hello from the board".
7. Minecraft: copy your 1.0.jar (on the PC it is in %APPDATA%\\.minecraft\\versions\\1.0) to /java/mc.jar.
   @world makes a piece of world, without pictures.
   @minecraft is the game itself. Give it time: nothing may happen on the screen for many minutes, and each picture takes
   long. The arrow follows the mouse. "Quit Game" ends it. Keep out.txt again: it has the times.
8. A world: on the PC, "python tools/make_world.py" makes one with your 1.0.jar in build/world. Copy its folder, New World, to
   /java/.minecraft/saves. (The board can make a new world too, but that takes hours, and so does saving it.)
   @minecraft, "Singleplayer", click the world, "Play Selected World". By our estimate loading takes 9 to 15 minutes, each
   picture 15 to 30 seconds, and "Save and quit to title" 3 to 4 minutes. Nobody has measured that yet.
   Every picture is one twentieth of a second for the game, so walking four blocks or digging one takes 20 pictures. To hold
   a key that long: Scroll Lock on, press the key once, and it stays down until you press it again. The mouse's buttons too.
   Scroll Lock off lets go of everything. Use it for W and for digging, not for Escape.
   Keep 300 MB free on the card. The JVM tries to reserve 256 MB when the first page needs disk backing.
   With less it grows while it runs, and if it cannot grow, the game ends unsaved.
   Switch the computer off only after "Quit Game": what was not saved is lost, and a world may be damaged.
   minecraft.txt has the game's pace: -Xpicture=50 is one twentieth of a second a picture; 100 makes everything twice as fast
   and half as smooth. -Xclock=1000 keeps the game from noticing how long a picture takes, -Xlatch is Scroll Lock.
   Sound: copy the folder newsound from .minecraft/resources on the PC to /java/.minecraft/resources/newsound. A sound that is
   heard for the first time comes seconds late, because it has to be decoded. Music is off (music:0.0 in options.txt): the
   computer decodes it more slowly than it plays. With music:1.0 it is heard in pieces.
   .minecraft/options.txt has the shortest view and the plainest pictures. The game writes it anew when you change something.

What can be typed
  Hello                a class in /java/classes, and its arguments after it
  -jar game.jar        a jar in /java
  @name                the first line of /java/name.txt in its place: @screen, @real, @javac FILE, @world, @minecraft,
                       @board (speed, one minute)
Backspace deletes, Ctrl+D on an empty line ends the input. Alt+F4 stops a program; if it is swapping at that moment, the
last lines may be missing from out.txt. With a file /java/run.txt its first line runs at once, without the question.
Alt+F2, F3, F5 and F6 belong to the computer, not to the program.

The computer has no clock with a date. /java/clock.txt keeps the date from one start to the next, in milliseconds since
1970, and can be corrected there. Random numbers come from the clock and are not fit for secrets. There is no network.
"""


def build_card(with_library=False):
    """The folder to copy to the SD card."""
    import gl_tests
    import java_tests
    java_tests.compile_java()
    build_java(OUT / "java.narm")
    card = OUT / "card/java"
    lib = card / "lib"
    for old in [card] if with_library or not lib.exists() else [p for p in card.iterdir() if p != lib]:       # the library is 110 MB and does not change
        if old.is_dir():
            shutil.rmtree(old)
        elif old.exists():
            old.unlink()
    (card / "classes").mkdir(parents=True)
    (card / "src").mkdir()
    shutil.copy(OUT / "java.narm", card)
    for path in [*java_tests.CLASSES.glob("*.class"), java_tests.CLASSES / "small.jar"]:
        shutil.copy(path, card / "classes")
    gl_tests.compile_programs()
    for path in gl_tests.CLASSES.glob("Screen*.class"):
        shutil.copy(path, card / "classes")
    for name, text in {"src/Hello.java": HELLO, "javac.txt": JAVAC, "real.txt": "-Xstats Real\n", "board.txt": "-Xstats -Xstore=0 -Xframes=1500 Board\n",
                       "screen.txt": "-Xstats Screen\n", "minecraft.txt": "-Xstats -Xclock=1000 -Xpicture=50 -Xlatch -Xmx=96M -cp mc.jar net.minecraft.client.Minecraft Player\n",
                       ".minecraft/options.txt": make_world.OPTIONS}.items():
        (card / name).parent.mkdir(exist_ok=True)
        (card / name).write_text(text, newline="\n")
    game = card / "game"
    game.mkdir()
    java_tests.run(build_pc.JDK / "bin/javac", "-nowarn", "-XDignore.symbol.file", "-d", game, ROOT / "tests/game/MakeWorld.java")
    (card / "world.txt").write_text("-Xstats -cp game;mc.jar MakeWorld 1 0\n", newline="\n")
    (card / "README.txt").write_text(README, newline="\r\n")
    if with_library:
        shutil.copytree(library.LIB, lib)
        for name in ("tools.jar", "ct.sym"):
            shutil.copy(build_pc.JDK / "lib" / name, lib)
    return card


def built():
    """The program and its symbols, for the emulator."""
    out = OUT / "java.narm"
    return out.read_bytes(), pickle.loads(out.with_suffix(".pickle").read_bytes())[1].symbols


def find_classes():
    """Every class of the library that a test program loads, and those the VM itself names, such as its errors."""
    import error_tests
    import feature_tests
    import java_tests
    build_pc.build()
    programs = java_tests.compile_java()

    def found(*args):
        with tempfile.TemporaryDirectory(dir=build_pc.OUT, prefix="t-", ignore_cleanup_errors=True) as folder:      # some programs write files
            r = subprocess.run([str(build_pc.JAVA), "-verbose:class", *args], capture_output=True, encoding="utf-8", errors="replace", cwd=folder)
        return set(re.findall(r"\[Loaded (\S+)\]$", r.stderr, re.M))

    def feature(name):
        with tempfile.TemporaryDirectory(dir=build_pc.OUT, prefix="t-", ignore_cleanup_errors=True) as folder:
            shutil.copytree(feature_tests.FOLDER / "work", Path(folder) / "work")
            r = subprocess.run([str(build_pc.JAVA), "-verbose:class", "-cp", str(feature_tests.FOLDER / name), "Probe"], capture_output=True, encoding="utf-8", errors="replace", cwd=Path(folder) / "work")
        return set(re.findall(r"\[Loaded (\S+)\]$", r.stderr, re.M))

    def compiling(name):
        with tempfile.TemporaryDirectory(dir=build_pc.OUT, prefix="t-", ignore_cleanup_errors=True) as folder:
            shutil.copy(ROOT / f"tests/java/{name}.java", folder)
            r = subprocess.run([str(build_pc.JAVA), "-verbose:class", "-cp", str(build_pc.JDK / "lib/tools.jar"), "com.sun.tools.javac.Main", f"{name}.java"], capture_output=True, encoding="utf-8", errors="replace", cwd=folder)
        return set(re.findall(r"\[Loaded (\S+)\]$", r.stderr, re.M))

    def failing(case):                  # printing an uncaught exception takes classes too
        name, args, _ = case
        return found("-cp", str(error_tests.FOLDER), name, *args)

    def loaded(name):
        text = "" if name in java_tests.ODD else (ROOT / f"tests/java/{name}.java").read_text("utf-8")
        args = java_tests.first_line(text, "smaller") or java_tests.first_line(text, "args")
        return found(*java_tests.first_line(text, "settings"), "-cp", str(java_tests.CLASSES), name, *args)
    error_tests.prepare()
    feature_tests.prepare()
    with ThreadPoolExecutor(6) as pool:
        names = set().union(*pool.map(loaded, [p for p in programs if p != "Board"]), *pool.map(failing, error_tests.CASES.values()), *pool.map(feature, feature_tests.features()), *pool.map(compiling, ["Hello", "Reflect", "Real"]))
    for source in ROOT.glob("src/*.[ch]"):
        for word in re.findall(r'"([\w/$]+)"', source.read_text("utf-8")):
            names |= {word, "java/lang/" + word}
    library = set()
    for path in JARS:
        library |= {n[:-6] for n in zipfile.ZipFile(path).namelist() if n.endswith(".class")}
    LIST.write_text("".join(n + "\n" for n in sorted(names & library) if not n.startswith(FROM_CARD)), "utf-8", newline="\n")
    print(len(LIST.read_text("utf-8").split()), "classes")


if __name__ == "__main__":
    try:
        if "--classes" in sys.argv:
            find_classes()
        if "--card" in sys.argv:
            print(build_card("--library" in sys.argv))
        print(build_java(OUT / "java.narm"))
    except (build_narm.BuildError, build_pc.BuildError) as error:
        sys.exit(str(error))
