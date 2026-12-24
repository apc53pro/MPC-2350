"""Which sounds the chosen maps can play: those the game code, the maps and the models' animations name, and the words
of their sentences."""
import re
import struct
from pathlib import Path

from .assets import map_files
from .bsp import load_bsp
from .sdkscan import scan_sdk


def read_sentences(text):
    """[(NAME, [(file, {letter: number})])], numbered as the game does: every line that starts with a letter counts.

    A word can have settings, word(p120 t30): p pitch, v volume, s and e where it starts and ends, t how much shorter
    it is spoken, all in percent. Settings on their own hold for all words after them.
    """
    out = []
    for line in text.split("\n"):
        line = line.rstrip("\r").lstrip(" ")
        name, space, rest = line.partition(" ")
        if not name[:1].isalpha() or not name.isascii() or not space:
            continue
        rest = rest.split("//")[0].strip()
        folder = re.match(r"[\w/]+/", rest)
        folder, rest = (folder[0].lower(), rest[folder.end():]) if folder else ("vox/", rest)
        words, common = [], {}
        for word, settings, stop in re.findall(r"([^\s(),.]*)(?:\(([^)]*)\))?([,.]?)", rest):
            own = {k: int(v) for k, v in re.findall(r"([pvset])(\d+)", settings.lower())}
            if word:
                words.append((folder + word.lower() + ".wav", common | own))
            elif settings:
                common = common | own
            if stop:
                words.append(("vox/_comma.wav" if stop == "," else "vox/_period.wav", {}))
        out.append((name.upper(), words))
    return out


def animation_events(data):
    """The texts of the events in a studio model's sequences: sounds and sentences."""
    if data[:4] != b"IDST":
        return set()
    out = set()
    count, first = struct.unpack_from("<2i", data, 164)
    for at in range(first, first + 176 * count, 176):
        events, where = struct.unpack_from("<2i", data, at + 48)
        for i in range(events):
            out.add(data[where + 76 * i + 12:where + 76 * i + 76].split(b"\0")[0].decode("latin-1"))
    return out


def reachable(valve, halflife, maps, own_sources=()):
    """(files named directly, files that are only words of sentences), without the sound/ in front.
    own_sources: files of this port that name sounds."""
    valve = Path(valve)
    source = "".join(p.read_text(errors="replace") for p in Path(halflife, "dlls").glob("*.cpp"))
    asked = {s.upper() for s in re.findall(r'"!?([A-Za-z0-9_]{2,30})"', source)}
    needs, direct, models = scan_sdk(Path(halflife, "dlls")), set(), set()
    for name in maps:
        bsp = load_bsp(valve / f"maps/{name}.bsp")
        files = map_files(bsp, needs)
        direct |= {f.lower().removeprefix("sound/").lstrip("*") for f in files.sounds}
        models |= {f.lower() for f in files.models if f.lower().endswith(".mdl")}
        asked |= {v.upper().lstrip("!") for entity in bsp.entities for v in entity.values()}
    for name in models:
        for text in animation_events((valve / name).read_bytes()) if (valve / name).is_file() else ():
            if text.lower().endswith(".wav"):
                direct.add(text.lower().lstrip("*"))
            else:
                asked.add(text.upper().lstrip("!"))
    # Pain, steps and other sounds that the game names in full
    direct |= {s.lower().lstrip("*") for s in re.findall(r'"\*?([\w/]+\.wav)"', source) if s.lower().startswith(("player/", "common/", "items/", "buttons/"))}
    direct |= {s for p in own_sources for s in re.findall(r'"([\w/]+\.wav)"', Path(p).read_text())}
    direct |= {f"player/{p.name.lower()}" for p in (valve / "sound/player").glob("pl_*.wav")}
    words = {w for name, words in read_sentences((valve / "sound/sentences.txt").read_text("latin-1"))
             if name in asked or name.rstrip("0123456789") in asked for w, _ in words}
    exists = lambda n: (valve / "sound" / n).is_file()
    return {n for n in direct if exists(n)}, {n for n in words - direct if exists(n)}
