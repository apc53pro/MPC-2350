"""The game code on real maps, run as the board's program in the emulator."""
import functools
import re
import shutil
import struct
import tempfile
import unittest
from pathlib import Path

from build_hl1 import MAPS, ROOT, build_walk, copy_card_files
from narm_emu import Emu
from tests.fixtures import TempCase

W, E = 0x1A, 0x08
FREE, PRIVATE, FIELDS = 0, None, {}         # offsets in an edict


def read_layout():
    """Where each field of an entity is, from Valve's headers."""
    sizes = {"vec3_t": 12, "byte": 1, "short": 2, "link_t": 8}
    engine = ROOT / "vendor/halflife/engine"

    def fields(path, struct_name, start):
        body = re.search(rf"struct {struct_name}\s*{{(.*?)\n}}", (engine / path).read_text(errors="replace"), re.S)[1]
        for kind, name, count in re.findall(r"^\s*(\w+)\s*\*?\s*(\w+)(?:\[(\w+)\])?;", body, re.M):
            if kind == "entvars_t":
                FIELDS[name] = start + 3 & ~3
                return start + 3 & ~3
            size = sizes.get(kind, 4)
            start = start + min(size, 4) - 1 & -min(size, 4)
            FIELDS[name] = start
            start += size * (48 if count == "MAX_ENT_LEAFS" else int(count or 1))
        return start + 3 & ~3
    return fields("progdefs.h", "entvars_s", fields("edict.h", "edict_s", 0))


EDICT_BYTES = read_layout()


class Thing:
    """One entity in the running program."""

    def __init__(self, game, number):
        self.game, self.number = game, number
        self.at = struct.unpack("<I", game.uc.mem_read(game.address("server"), 4))[0] + number * EDICT_BYTES

    def _read(self, name, form):
        return struct.unpack("<" + form, self.game.uc.mem_read(self.at + FIELDS[name], struct.calcsize(form)))

    def vector(self, name):
        return self._read(name, "3f")

    def number_of(self, name):
        return self._read(name, "f")[0]

    def whole(self, name):
        return self._read(name, "i")[0]

    def put(self, name, data):
        self.game.uc.mem_write(self.at + FIELDS[name], data)

    def string(self, name):
        return self.game.string(self.whole(name))

    @property
    def free(self):
        return self.whole("free") != 0


class Game(Emu):
    """The program, with a look into its memory. script: {frame: function(game)}, called after that frame."""

    def __init__(self, *args, script=None, **options):
        super().__init__(*args, **options)
        self.script = script or {}

    def _do_gpu(self, command, pointer, words):
        before = self.frame
        result = super()._do_gpu(command, pointer, words)
        if self.frame != before and self.frame in self.script:
            self.script[self.frame](self)
        return result

    def words(self, symbol):
        return self.cstring(self.address(symbol))

    def cstring(self, at):
        out = b""
        while b"\0" not in out:
            out += bytes(self.uc.mem_read(at + len(out), 64))
        return out.split(b"\0")[0].decode("latin-1")

    def string(self, offset):
        return self.cstring(self.address("no_text") + offset & 0xFFFFFFFF) if offset else ""

    def floats(self, symbol, count):
        return struct.unpack(f"<{count}f", self.uc.mem_read(self.address(symbol), 4 * count))

    def stats(self):
        return struct.unpack("<5i", self.uc.mem_read(self.address("game_stats"), 20))

    def things(self, name=None, **fields):
        count, = struct.unpack("<i", self.uc.mem_read(self.address("server") + 4, 4))
        for i in range(count):
            t = Thing(self, i)
            if not t.free and (name is None or t.string("classname") == name) and all(t.string(k) == v for k, v in fields.items()):
                yield t

    def put_player(self, origin, yaw=0.0, fly=False):
        self.uc.mem_write(self.address("go_to"), struct.pack("<i4f", 1 if fly else 2, *origin, yaw))


def middle(thing):
    return [(a + b) / 2 for a, b in zip(thing.vector("absmin"), thing.vector("absmax"))]


@functools.cache
def program():
    with tempfile.TemporaryDirectory() as folder:
        info = build_walk(Path(folder) / "hl1.narm")
        return (Path(folder) / "hl1.narm").read_bytes(), info.symbols


class GameCase(TempCase):
    def start(self, name, limit=4_000_000_000, frame_us=50000, files=True, **options):
        image, symbols = program()
        shutil.rmtree(self.tmp / "hl", ignore_errors=True)
        (self.tmp / "hl/maps").mkdir(parents=True)
        shutil.copy2(ROOT / f"data/maps/{name}.hlp", self.tmp / f"hl/maps/{name}.hlp")
        if files:
            copy_card_files(self.tmp / "hl", [name])
        emu = Game(image, root=self.tmp, symbols=symbols, frame_us=frame_us,
                   values={"first_map": name.encode() + b"\0"}, **options)
        emu.run(limit)
        return emu


class SpawnTest(GameCase):
    def spawns(self, name):
        emu = self.start(name, frames=5)
        entities, skipped, *_ = emu.stats()
        self.assertGreater(entities, 50)
        self.assertEqual(skipped, 0)
        self.assertNotIn("out of entities", emu.words("game_log"))
        self.assertNotIn("Got a zero", emu.words("game_log"))
        player = Thing(emu, 1)
        self.assertEqual(player.string("classname"), "player")
        self.assertEqual(player.number_of("health"), 100)


for _name in MAPS:
    setattr(SpawnTest, f"test_{_name}", lambda self, name=_name: self.spawns(name))


class RouteTest(GameCase):
    """Monsters plan their ways with Valve's packed route tables."""

    def routes(self, name):
        game = self.start(name, frames=4)
        graph = game.address("WorldGraph")
        ready, linked, routed, _, pool, _, nodes, links = struct.unpack("<8I", game.uc.mem_read(graph, 32))
        self.assertTrue(ready and linked and routed)
        raw = game.uc.mem_read(pool, 24 * links)
        weights = {struct.unpack_from("<ii", raw, 24 * i): struct.unpack_from("<f", raw, 24 * i + 20)[0] for i in range(links)}
        path, found = game.address("game_log"), 0            # any 1,024 bytes the call may overwrite
        for start in range(0, nodes, max(1, nodes // 40)):
            for end in range(0, nodes, max(1, nodes // 40)):
                if start == end:
                    continue
                count, _ = game.call("_ZN6CGraph16FindShortestPathEPiiiii", graph, path, start, end, 1, 0)
                steps = struct.unpack(f"<{count}i", game.uc.mem_read(path, 4 * count))
                if not count or steps[-1] != end:           # no way, or longer than the game keeps
                    continue
                found += 1
                self.assertEqual(steps[0], start)
                for pair in zip(steps, steps[1:]):
                    self.assertIn(pair, weights)
                _, length = game.call("_ZN6CGraph10PathLengthEiiii", graph, start, end, 1, 0)
                self.assertAlmostEqual(length, sum(weights[p] for p in zip(steps, steps[1:])), delta=1)
        self.assertGreater(found, 50)

    def test_c2a5(self):
        self.routes("c2a5")

    def test_c1a0d(self):
        self.routes("c1a0d")


class WorkingsTest(GameCase):
    """On c1a0d, which has doors, buttons and triggers."""

    def test_trigger_opens_doors(self):
        seen = {}

        def before(game):
            seen["doors"] = {d.number: d.vector("origin") for d in game.things("func_door", targetname="lk2")}
            trigger, = game.things("trigger_multiple", target="lk2")
            game.put_player(middle(trigger))
        game = self.start("c1a0d", frames=10, script={3: before})      # before they meet the player and turn back
        self.assertEqual(len(seen["doors"]), 4)
        for number, origin in seen["doors"].items():
            self.assertNotEqual(Thing(game, number).vector("origin"), origin)

    def test_trigger_once(self):
        seen = {}

        def before(game):
            trigger = next(game.things("trigger_once"))
            seen["trigger"] = trigger.number
            game.put_player(middle(trigger))
        game = self.start("c1a0d", frames=16, script={3: before})
        self.assertTrue(Thing(game, seen["trigger"]).free)

    def test_use_key(self):
        """Stand before each button in turn, on each side, and press E."""
        script, pressed, buttons = {}, set(), []

        def look(game):
            if not buttons:
                buttons.extend(b.number for b in game.things("func_button"))
            for n in buttons:
                if Thing(game, n).number_of("frame") or any(Thing(game, n).vector("velocity")):
                    pressed.add(n)

        def go(game, index, side):
            look(game)
            if index >= len(buttons):
                return
            b = Thing(game, buttons[index])
            x, y, z = middle(b)
            half = [s / 2 + 20 for s in b.vector("size")]
            dx, dy = ((1, 0), (0, 1), (-1, 0), (0, -1))[side]
            game.put_player((x + dx * half[0], y + dy * half[1], z - 20), (180 + 90 * side) % 360, fly=True)
        for i in range(8 * 4):
            script[3 + i * 4] = lambda game, i=i: go(game, i // 4, i % 4)
        for i in range(8 * 4):
            script[6 + i * 4] = look
        self.start("c1a0d", frames=3 + 8 * 16, script=script, keys={E: [(5 + 4 * i, 5 + 4 * i) for i in range(32)]})
        self.assertGreaterEqual(len(pressed), 3)

    def test_scripted_scene(self):
        """A trigger sends a character to a mark, who acts there, and the scene starts the next one."""
        seen = {}

        def before(game):
            trigger = next(game.things("trigger_once", target="pond1"))
            script, = game.things("scripted_sequence", targetname="pond1")
            actor, = game.things(targetname="scientist1")
            seen.update(actor=actor.number, mark=script.vector("origin"), start=actor.vector("origin"))
            game.put_player(middle(trigger), fly=True)

        def look(game):
            actor = Thing(game, seen["actor"])
            seen.setdefault("path", []).append((actor.vector("origin"), actor.whole("sequence")))
        self.start("c1a0d", frames=125, frame_us=100000, script={3: before, **{i: look for i in range(50, 125, 6)}})
        on_mark = [s for o, s in seen["path"] if abs(o[0] - seen["mark"][0]) + abs(o[1] - seen["mark"][1]) < 2]
        self.assertGreaterEqual(len(set(on_mark)), 2, "no animation at the mark")
        last = seen["path"][-1][0]
        self.assertGreater(abs(last[0] - seen["mark"][0]) + abs(last[1] - seen["mark"][1]), 64, "the next scene did not start")

    def test_level_exit(self):
        """An exit names the next map once and then leaves the player alone."""
        seen = {}

        def before(game):
            exit_ = next(e for e in game.things("trigger_changelevel") if e.whole("solid") == 1)
            seen["exit"] = exit_.number
            game.put_player(middle(exit_), fly=True)
            game.uc.mem_write(game.address("current_map"), b"c1a0d\0")
        game = self.start("c1a0d", frames=12, script={3: before})
        self.assertRegex(game.words("game_log"), r"CHANGE LEVEL: c1a0")

    def test_card_with_maps_only(self):
        """Everything but the maps and textures is in the program."""
        game = self.start("c1a0d", frames=12, files=False)
        self.assertGreater(len(list(game.things("monster_scientist"))), 0)
        self.assertNotIn("is missing", game.words("game_log"))

    def test_chapter_title(self):
        """The title's text comes from titles.txt, not its name."""
        game = self.start("c2a5", frames=30, frame_us=100000)
        at, _ = game.call("message_shown", 4, game.address("game_log"))
        self.assertTrue(at, "no title")
        text = game.cstring(at & 0xFFFFFFFF)
        self.assertNotIn("TITLE", text)
        self.assertGreater(len(text), 3)

    def test_fade(self):
        """c0a0 starts black for 3 seconds and clears in 2: one more polygon, two triangles, over the picture."""
        triangles = {}

        def count(game):
            everything, = struct.unpack("<I", game.uc.mem_read(game.address("frame_stats"), 4))
            _, people = struct.unpack("<2i", game.uc.mem_read(game.address("figure_stats"), 8))     # they move
            triangles[game.frame] = everything - people
        game = self.start("c0a0", frames=16, frame_us=100000, script={6: count, 14: count})
        _, length, hold = game.floats("fade", 3)
        self.assertEqual((length, hold), (2, 3))
        self.assertEqual(triangles[14] - triangles[6], 2)

    def test_walk(self):
        still = self.start("c1a0d", frames=20)
        moved = self.start("c1a0d", frames=20, keys={W: [(2, 99)]})
        a, b = still.floats("view_eye", 3), moved.floats("view_eye", 3)
        self.assertGreater(abs(a[0] - b[0]) + abs(a[1] - b[1]), 32)
        self.assertTrue(Thing(still, 1).whole("flags") & 512, "the player does not stand on the ground")


if __name__ == "__main__":
    unittest.main()
