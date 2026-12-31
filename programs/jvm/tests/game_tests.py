"""Minecraft 1.0's own classes make, play and save a world, and it must be real Java's in every block, light value and animal.

The jar is the user's: %APPDATA%/.minecraft/versions/1.0/1.0.jar, or the path in MINECRAFT. It is only read. Without it there are no such tests.
"""
import gzip
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import build_pc
import library
import make_world
import world_files
from build_pc import JDK, OUT, ROOT, run
from java_tests import clean
from make_world import JAR, inside

FOLDER = OUT / "game"
SOURCE = ROOT / "tests/game/MakeWorld.java"
BOARD_MEMORY = ("-Xframes=364", "-Xstore=4440K", "-Xmx=96M")      # as in main_board.c


def prepare():
    FOLDER.mkdir(exist_ok=True)
    if not (FOLDER / "MakeWorld.class").exists() or (FOLDER / "MakeWorld.class").stat().st_mtime < SOURCE.stat().st_mtime:
        for old in FOLDER.glob("*"):
            old.unlink()
        run(JDK / "bin/javac", "-nowarn", "-XDignore.symbol.file", "-d", FOLDER, SOURCE)


def expected(radius, ticks, saved, folder, execute):
    kept = FOLDER / f"expected-{radius}-{ticks}-{saved}"
    if not kept.exists():
        path = f"{FOLDER};{JAR}" if not ticks else FOLDER
        code, out, err = execute([JDK / "bin/java", "-noverify", "-Djava.awt.headless=true", f"-Dgame={JAR}", "-cp", path, "MakeWorld", radius, ticks, *(["real"] if saved else [])], folder)
        if code:
            raise RuntimeError(clean(err)[-1500:])
        kept.write_text(clean(out), "utf-8", newline="\n")
    return kept.read_text("utf-8")


def difference(got, want):
    if got == want:
        return None
    pairs = [(g, w) for g, w in zip(got.split("\n") + [""] * 9, want.split("\n")) if g != w]
    return f"{len(pairs)} lines differ; wanted {pairs[0][1][:200]!r}, got {pairs[0][0][:200]!r}"


STUBS = OUT / "game-stubs"


def stubs():
    """Classes for org.lwjgl that only write down each call."""
    source = ROOT / "tests/game/trace"
    if (STUBS / "done").exists() and all((STUBS / "done").stat().st_mtime > p.stat().st_mtime for p in source.glob("*")):
        return
    shutil.rmtree(STUBS, ignore_errors=True)
    subprocess.run([sys.executable, str(source / "make_stubs.py"), str(JAR), str(STUBS / "source")], check=True)
    shutil.copy(source / "Log.java", STUBS / "source/org/lwjgl/Log.java")
    (STUBS / "classes").mkdir()
    (STUBS / "title").mkdir()
    run(JDK / "bin/javac", "-nowarn", "-d", STUBS / "classes", *(STUBS / "source").rglob("*.java"))
    run(JDK / "bin/javac", "-nowarn", "-d", STUBS / "title", source / "Title.java")
    (STUBS / "done").touch()


def start_game(java, folder, *settings, main=("Title",), limit=150):
    """The game gets a home of its own and a proxy that nobody answers: the user's folder is not touched, and nothing is sent."""
    env = {**os.environ, "APPDATA": str(folder), "TEMP": str(folder)}
    r = subprocess.run([str(java), "-Dhttp.proxyHost=127.0.0.1", "-Dhttp.proxyPort=9", *map(str, settings), *map(str, main)], cwd=folder, env=env, capture_output=True, timeout=limit)
    return r.returncode, clean(r.stdout), clean(r.stderr)


def calls(folder):
    """The same calls to OpenGL as on real Java, up to the title screen and for one frame of it."""
    stubs()
    kept = STUBS / "calls"
    if not kept.exists():
        code, out, err = start_game(JDK / "bin/java", folder, "-Djava.awt.headless=true", f"-Duser.home={folder}", f"-Dlog={folder}/real.txt", "-cp", f"{STUBS / 'classes'};{STUBS / 'title'};{JAR}")
        if code:
            return f"real Java: status {code}: {err[-1500:]}"
        kept.write_bytes((folder / "real.txt").read_bytes())
    boot = ";".join([inside(STUBS / "classes"), inside(OUT / "overlay"), *(inside(library.LIB / f"{n}.jar") for n in ("rt", "jsse", "jce", "charsets", "resources", "ext/sunjce_provider"))])
    code, out, err = start_game(build_pc.JAVA, folder, *BOARD_MEMORY, f"-Xboot={boot}", f"-Duser.home={inside(folder)}", f"-Dlog={inside(folder)}/ours.txt", "-cp", f"{inside(STUBS / 'title')};{inside(JAR)}")
    if code:
        return f"status {code}: {err[-1500:]}"
    return difference((folder / "ours.txt").read_text("utf-8"), kept.read_text("utf-8"))


def pictures(folder, keys, frames, *settings):
    """The game with its own main, a window, and a file with what the player does."""
    import screen
    folder.mkdir(exist_ok=True)
    (folder / "keys.txt").write_text(keys)
    code, out, err = start_game(build_pc.JAVA, folder, *settings, f"-Duser.home={inside(folder)}", "-Xkeys=keys.txt", f"-Xscreen={folder.as_posix()},{','.join(map(str, frames))}", "-cp", inside(JAR), main=("net.minecraft.client.Minecraft",))
    if code:
        raise RuntimeError(f"status {code}: {err[-1500:]}")
    return [screen.picture(folder, n).astype(int) for n in frames]


def framed(picture, x0, y0, x1, y1):
    """Is there a button: a black line two wide around a gray inside?"""
    edge = [picture[y0:y0 + 2, x0:x1], picture[y1 - 2:y1, x0:x1], picture[y0:y1, x0:x0 + 2], picture[y0:y1, x1 - 2:x1]]
    inside_ = picture[y0 + 2:y1 - 2, x0 + 2:x1 - 2]
    gray = abs(inside_.max(axis=2) - inside_.min(axis=2)) < 12
    return all(e.max() == 0 for e in edge) and gray.mean() > 0.9 and inside_.mean() > 60


BUTTONS = ((120, 216, 520, 256), (120, 264, 520, 304), (120, 312, 520, 352), (120, 384, 316, 424), (324, 384, 520, 424))


def colors(part):
    return len({tuple(c) for c in part.reshape(-1, 3)})


def wrong_title(picture):
    without = [n for n, box in enumerate(BUTTONS) if not framed(picture, *box)]
    if without:
        return f"no frame around the buttons {without}"
    if colors(picture[62:146, 45:350]) < 20 or not all(colors(picture[y:y + 1, 45:595]) > 5 for y in range(62, 146, 4)):
        return "no logo"
    if colors(picture[150:215]) < 200:
        return "no landscape"
    yellow = (picture[80:190, 350:640, 0] == 255) & (picture[80:190, 350:640, 2] == 0)
    white = (picture[458:476] == 255).all(axis=2)
    return "no yellow line" if yellow.sum() < 200 else "no line at the bottom" if white.sum() < 400 else None


def title(folder):
    """The title screen, with plenty of memory and with the board's. The landscape turns with the clock and the yellow line is drawn by lot, but the rest is the same."""
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(2) as pool:
        runs = [pool.submit(pictures, folder / name, "1 mouse 5 200\n40 close\n", [40], *settings) for name, settings in (("large", ()), ("board", BOARD_MEMORY))]
        (first,), (second,) = (r.result() for r in runs)
    if problem := wrong_title(first) or wrong_title(second):
        return problem
    return next((f"button {n} differs" for n, (x0, y0, x1, y1) in enumerate(BUTTONS) if (first[y0:y1, x0:x1] != second[y0:y1, x0:x1]).any()), None)


def options(folder):
    """A click on "Options..." and one on "Done"."""
    before, there, back = pictures(folder, "1 mouse 5 200\n36 mouse 200 400\n37 button 0 down\n38 button 0 up\n50 mouse 320 435\n51 button 0 down\n52 button 0 up\n70 close\n", [34, 48, 70], *BOARD_MEMORY)
    if problem := wrong_title(before) or wrong_title(back):
        return problem
    if not all(framed(there, *box) for box in ((120, 296, 520, 336), (120, 344, 520, 384), (120, 416, 520, 456), (10, 128, 310, 168))):
        return "no buttons on the options screen"
    return None if there[60:75].max() < 80 and wrong_title(there) else "still the title"


ENTERED = 314                               # the first picture in the world


def play(folder, events, *settings, frames=(), when=None, sound=False):
    """The game in a copy of the settled world. when: the time of day, or as it was. The pictures and the log."""
    import screen
    saved = folder / ".minecraft/saves/New World"
    if not saved.exists():
        shutil.copytree(make_world.make(), saved)
    if when is not None:
        data = gzip.decompress((saved / "level.dat").read_bytes())
        at = data.index(b"\4\0\4Time") + 7
        (saved / "level.dat").write_bytes(gzip.compress(data[:at] + when.to_bytes(8, "big") + data[at + 8:]))
    log = make_world.start(folder, events, *settings, pictures=frames, sound=sound)
    return [screen.picture(folder, n).astype(int) for n in frames], log


def quit_game(frame, x=320, y=347):
    """From the title."""
    return make_world.click(frame, x + 100, y + 57)


WALK = [(ENTERED + 10, "mouse 20 240"), (ENTERED + 14, "key W down"), (ENTERED + 54, "key W up"), (ENTERED + 56, "mouse 20 470"), (ENTERED + 62, "button 0 down"), (ENTERED + 102, "button 0 up")]


def away(before, after):
    return sum((a - b) ** 2 for a, b in zip(world_files.level(before)["Player"]["Pos"], world_files.level(after)["Player"]["Pos"])) ** 0.5


def broken(before, after):
    """The grass blocks near the player that are air now."""
    x, y, z = world_files.level(after)["Player"]["Pos"]
    old, new = world_files.blocks(before), world_files.blocks(after)
    return [at for at, block in old.items() if block == world_files.GRASS and new.get(at) == world_files.AIR and (at[0] - x) ** 2 + (at[1] - y) ** 2 + (at[2] - z) ** 2 < 64]


def unlike(a, b):
    """How much the middles of two pictures differ, in squares of 10 pixels: the eye is not at the same fraction of a pixel again."""
    a, b = (p[140:340, 220:420].reshape(20, 10, 20, 10, 3).mean(axis=(1, 3)) for p in (a.astype(float), b.astype(float)))
    return abs(a - b).mean()


def played(folder):
    """Walk, dig, save, quit; then another VM finds the world as it was left."""
    saved, world = folder / ".minecraft/saves/New World", make_world.make()
    last = ENTERED + 110
    (grass, hole), log = play(folder, [*make_world.load(), *WALK, *make_world.leave(last + 1, 20, 470), *quit_game(last + 45, 20, 577)], "-Xframes=30000", frames=[ENTERED + 60, last])
    if re.search(r"draws nothing|does nothing", log):
        return log[-1500:]
    if away(world, saved) < 3:
        return f"the player went {away(world, saved):.1f} blocks"
    if not broken(world, saved):
        return "no block is missing"
    (again,), _ = play(folder, [*make_world.load(), (ENTERED + 12, "close")], "-Xframes=30000", frames=[ENTERED + 10])
    middle, other = unlike(hole, again), unlike(grass, again)
    return None if middle < 3 < other else f"after loading the world differs by {middle:.1f} from what was left, by {other:.1f} from the one before digging"


SOUNDS = JAR.parents[2] / "resources/newsound"         # the user's own


def heard(folder):
    """The sounds of grass under the feet, and those of digging it. The game has no others here, so what is heard is them."""
    from concurrent.futures import ThreadPoolExecutor
    import sound_tests
    if not SOUNDS.exists():
        print(f"no game.sound: {SOUNDS} is not there")
        return None
    walk = [(ENTERED + 10, "mouse 20 240"), (ENTERED + 14, "key W down"), (ENTERED + 54, "key W up")]
    dig = [(ENTERED + 6, "mouse 320 470"), (ENTERED + 12, "button 0 down"), (ENTERED + 52, "button 0 up")]

    def one(name, events):
        place = folder / name
        steps = place / ".minecraft/resources/newsound/step"
        steps.mkdir(parents=True)
        for path in (SOUNDS / "step").glob("grass*.ogg"):
            shutil.copy(path, steps)
        _, log = play(place, [*make_world.load(), *events, (ENTERED + 75, "close")], "-Xframes=30000", sound=True)
        return log, sound_tests.sound(place / "heard.wav")
    with ThreadPoolExecutor(3) as pool:
        runs = {name: pool.submit(one, name, events) for name, events in (("walk", walk), ("dig", dig), ("stand", []))}
        runs = {name: run.result() for name, run in runs.items()}
    for name, (log, sound) in runs.items():
        if "OpenAL initialized" not in log or re.search(r"LWJGLException|OutOfMemory|Error in class|error occurred|draws nothing|\[sound\]", log):
            return f"{name}: {log[-1500:]}"
        found = [p for p in sound_tests.pieces(sound, 200) if abs(p).max() > 0.01]
        print(f"game.sound: {name}: {len(found)} sounds, {sum(map(len, found)) / 48000:.1f} s, at most {abs(sound).max():.2f}")
        if bool(found) != (name != "stand"):
            return f"{name}: {len(found)} sounds"
    return None


def wrong_light(view):
    """Places in the picture after loading the settled world: open ground and ground under the tree in the same rows, and a tree here and one far away."""
    def mean(x0, y0, x1, y1):
        return view[y0:y1, x0:x1].mean(axis=(0, 1))
    sky, open_ground, shade = mean(10, 216, 24, 230), mean(20, 300, 110, 320), mean(290, 300, 360, 320)
    here, far, near_ground, far_ground = mean(130, 200, 250, 400), mean(48, 235, 80, 270), mean(0, 380, 110, 410), mean(0, 272, 110, 280)
    if not shade.sum() < 0.7 * open_ground.sum():
        return f"no shade: {shade.round()} under the tree, {open_ground.round()} in the open"
    if not (abs(far - sky).sum() < 0.75 * abs(here - sky).sum() and far[2] > here[2] + 30 and far_ground[2] / far_ground[1] > near_ground[2] / near_ground[1] + 0.15):
        return f"no fog: bark {here.round()} here, {far.round()} far away; ground {near_ground.round()}, {far_ground.round()}; sky {sky.round()}"
    return None


def light(folder):
    """At noon: shade under the trees, and what is far fades into the fog."""
    at = ENTERED + 20
    (view,), _ = play(folder, [*make_world.load(), (at + 2, "close")], "-Xframes=30000", frames=[at], when=6000)
    return wrong_light(view)


def saved_with_little(folder):
    """With the board's memory: load, 45 ticks, save and quit. What it cost is printed."""
    last = ENTERED + 45
    _, log = play(folder, [*make_world.load(), *make_world.leave(last), *quit_game(last + 40)], *BOARD_MEMORY, "-Xstats", "-Xcount")
    code = int(re.search(r"^\[count\] bytecodes (\d+)$", log, re.M)[1])
    reads, writes = map(int, re.search(r"^\[stats\] swap: (\d+) reads \d+ ms, (\d+) write calls", log, re.M).groups())
    unpacked = int(re.search(r"(\d+) brought back", log)[1])
    print(f"game.world: {code / 1e6:.0f} M bytecodes, {reads} page reads, {writes} write calls, {unpacked} pages unpacked")
    # Loading, 45 pictures, and save and quit, as in the plan's table, and a quarter more. The title's start is not in it.
    return None if world_files.level(folder / ".minecraft/saves/New World")["Time"] > world_files.level(make_world.make())["Time"] + 30 else "it did not save"


def collect(settings):
    if not JAR.exists():
        print(f"no game tests: {JAR} is not there")
        return []

    def test(radius, ticks, saved, own=()):
        def go(folder):
            from run_tests import execute
            prepare()
            want = expected(radius, ticks, saved, folder, execute)
            path = f"{inside(FOLDER)};{inside(JAR)}" if not ticks else inside(FOLDER)
            code, out, err = execute([build_pc.JAVA, *own, *settings, f"-Dgame={inside(JAR)}", "-cp", path, "MakeWorld", radius, ticks, *(["ours"] if saved else [])], folder, 400)
            return f"status {code}: {clean(err)[-1500:]}" if code else difference(clean(out), want)
        return go
    found = []
    if "-Xgc-always" not in settings:           # hours
        tiny = any(a.startswith("-Xframes=") and int(a[9:]) < 100 for a in settings)
        found.append(("game.saved", test(0 if tiny else 1, 0, True)))
    if not settings:                            # 361 chunks around a player; most of the time goes into making them
        found.append(("game.played", test(1, 10, False, BOARD_MEMORY)))
        found += [("game.calls", calls), ("game.title", title), ("game.options", options), ("game.play", played), ("game.light", light), ("game.sound", heard), ("game.world", saved_with_little)]
    return found
