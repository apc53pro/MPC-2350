"""python tools/make_world.py [JAR]: a world for the board, made on the PC by the game itself in build/world/New World.

A fresh world has more than 100,000 blocks waiting for an update, and saving one on the board would take hours. This one has settled:
those left are in the chunks at its edge.
The jar is the user's own Minecraft 1.0 and is only read.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

import build_pc
import world_files
from build_pc import ROOT

JAR = Path(os.environ.get("MINECRAFT") or Path(os.environ.get("APPDATA", "."), ".minecraft/versions/1.0/1.0.jar"))
WORLD = ROOT / "build/world/New World"
SEED = "6021703070335953551"                        # open ground near trees
PACE = ("-Xclock=1000", "-Xpicture=50")             # one tick a picture, however long it takes
# The least to draw, and no music, which takes too long to decode. Only settings, nothing of the game's.
OPTIONS = "music:0.0\nsound:1.0\nviewDistance:3\nfancyGraphics:false\nao:false\nclouds:false\n"


def inside(path):
    """The VM knows no drives."""
    return path.resolve().as_posix()[2:]


def lines(events):
    return "".join(f"{frame} {what}\n" for frame, what in sorted(events, key=lambda e: e[0]))


def click(frame, x, y):
    """The pointer goes there first: a button is only pressed if it was seen under the pointer."""
    return [(frame, f"mouse {x} {y}"), (frame + 3, "button 0 down"), (frame + 4, "button 0 up")]


def load(frame=1):
    """From the title into the first world of the list."""
    return click(frame, 320, 236) + click(frame + 8, 200, 200) + click(frame + 15, 160, 396) + [(frame + 21, "mouse 320 240")]


def leave(frame, x=320, y=240):
    """Save and quit to the title. The pointer was last put at x, y: while the game holds the mouse, only its ways count, and the menu finds it in the middle."""
    return [(frame, "key ESCAPE down"), (frame + 1, "key ESCAPE up")] + click(frame + 6, x, y + 107)


def start(folder, events, *settings, pictures=(), limit=600, jar=JAR, sound=False):
    """The game in a folder of its own, with a proxy that nobody answers: nothing is sent. sound: it is heard in heard.wav. Its log; the pictures lie in the folder."""
    home = folder / ".minecraft"
    home.mkdir(parents=True, exist_ok=True)
    if not (home / "options.txt").exists():
        (home / "options.txt").write_text(OPTIONS if sound else OPTIONS.replace("sound:1.0", "sound:0.0"), "utf-8", newline="\n")
    (folder / "keys.txt").write_text(lines(events), "utf-8", newline="\n")
    command = [build_pc.JAVA, "-Dhttp.proxyHost=127.0.0.1", "-Dhttp.proxyPort=9", *PACE, *settings, *(["-Xsound=heard.wav"] if sound else []), f"-Duser.home={inside(folder)}", "-Xkeys=keys.txt",
               f"-Xscreen={folder.as_posix()},{','.join(map(str, pictures)) or 0}", "-cp", inside(jar), "net.minecraft.client.Minecraft", "Player"]
    env = {**os.environ, "APPDATA": str(folder), "TEMP": str(folder)}
    with open(folder / "log.txt", "wb") as log:
        code = subprocess.run(list(map(str, command)), cwd=folder, env=env, stdout=log, stderr=log, timeout=limit).returncode
    text = (folder / "log.txt").read_text("utf-8", "replace")
    if code:
        raise RuntimeError(f"status {code}: {text[-1500:]}")
    return text


def make(jar=JAR):
    if WORLD.exists():
        return WORLD
    if not jar.exists():
        raise SystemExit(f"{jar} is not there; give the path of your Minecraft 1.0 as an argument")
    folder = ROOT / "build/world/making"
    shutil.rmtree(folder, ignore_errors=True)
    saved = folder / ".minecraft/saves/New World"
    events = click(1, 320, 236) + click(9, 470, 396) + click(16, 320, 364) + click(23, 320, 140) + [(29, f"text {SEED}")] + click(80, 160, 444)
    start(folder, [*events, (86, "mouse 320 240"), *leave(900), (990, "close")], "-Xframes=30000", jar=jar, pictures=(8, 15, 22, 79, 500, 899, 915, 989))
    print("made:", world_files.level(saved)["Time"], "ticks old,", world_files.waiting(saved), "blocks waiting")
    start(folder, [*load(), *leave(500), (580, "close")], "-Xframes=30000", jar=jar, pictures=(499, 579))
    print("settled:", world_files.level(saved)["Time"], "ticks old,", world_files.waiting(saved), "blocks waiting")
    if world_files.level(saved)["Time"] < 280 or world_files.waiting(saved) > 50_000:
        raise SystemExit(f"the world has not settled; see {folder}")
    half = WORLD.with_name("copying")
    shutil.rmtree(half, ignore_errors=True)
    shutil.copytree(saved, half)
    half.rename(WORLD)                              # a broken-off copy must not count as a world
    return WORLD


if __name__ == "__main__":
    build_pc.build()
    print(make(*map(Path, sys.argv[1:2])))
