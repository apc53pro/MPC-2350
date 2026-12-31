"""c1a2, the Office Complex: over 500 entities, and lights that go on and off all the time."""
import random
import re
import struct
import unittest

from build_hl1 import ROOT
from tests.test_game import EDICT_BYTES, FIELDS, GameCase, Thing, middle
from unicorn import UC_HOOK_MEM_READ

SOLID, TRIGGER, CONTENTS = 1, 2, 3
MONSTER, CLIENT = 32, 8


class BusyTest(GameCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.game = None

    def setUp(self):
        super().setUp()
        if BusyTest.game is None:
            BusyTest.game = self.start("c1a2", frames=8)
        self.game = BusyTest.game
        self.room = self.game.address("game_log")       # any 4,096 bytes the calls may overwrite

    def put(self, at, *values):
        self.game.uc.mem_write(self.room + at, struct.pack(f"<{len(values)}f", *values))
        return self.room + at

    def cost(self, *call):
        """What the call returns, and its instructions."""
        before = self.game.instructions
        result, _ = self.game.call(*call)
        return result, self.game.instructions - before

    def boxes(self):
        """The places of things, and random ones."""
        chance = random.Random(4)
        things = [t for t in self.game.things() if t.number]
        for i in range(150):
            half = chance.choice((0, 16, 60, 400, 3000))
            at = middle(chance.choice(things)) if i % 3 else [chance.uniform(-4000, 4000) for _ in range(3)]
            yield [v - half for v in at], [v + half for v in at]

    def test_neighbors(self):
        """All that a box touches are found, in the order of their numbers, without a look at every entity."""
        solid = {t.number: (t.vector("absmin"), t.vector("absmax")) for t in self.game.things() if t.number and t.whole("solid") in (2, 3, 4)}
        found, small = 0, []
        for low, high in self.boxes():
            a, b, at, all_cost = self.put(0, *low), self.put(12, *high), 0, 0
            expected = [i for i, (l, h) in solid.items() if all(l[k] <= high[k] and h[k] >= low[k] for k in range(3))]
            got = []
            while True:
                at, cost = self.cost("link_next", at, SOLID, a, b)
                all_cost += cost
                if not at:
                    break
                got.append(at)
            self.assertEqual(got, expected)
            found += len(got)
            if high[0] - low[0] <= 32:
                small.append(all_cost / (len(got) + 1))
        self.assertGreater(found, 1000)
        self.assertLess(sum(small) / len(small), 700)

    def test_entities_in_box(self):
        """Valve's search by flags gives what it always did, the dead that nothing collides with included."""
        dead = next(t for t in self.game.things() if t.whole("flags") & MONSTER)
        old = dead.whole("solid")
        dead.put("solid", struct.pack("<i", 0))
        self.game.call("SV_LinkEdict", dead.at, 0)
        beings = {t.number: t for t in self.game.things() if t.whole("flags") & (MONSTER | CLIENT)}
        found, costs = set(), []
        for low, high in [*self.boxes(), ([v - 1 for v in middle(dead)], [v + 1 for v in middle(dead)])]:
            a, b = self.put(0, *low), self.put(12, *high)
            count, cost = self.cost("_Z18UTIL_EntitiesInBoxPP11CBaseEntityiRK6VectorS4_i", self.room + 32, 100, a, b, MONSTER | CLIENT)
            got = struct.unpack(f"<{count}I", self.game.uc.mem_read(self.room + 32, 4 * count))
            expected = [t.whole("pvPrivateData") & 0xFFFFFFFF for t in beings.values()
                        if all(t.vector("absmin")[k] <= high[k] and t.vector("absmax")[k] >= low[k] for k in range(3))]
            self.assertEqual(list(got), expected)
            found.update(got)
            if high[0] - low[0] <= 32:
                costs.append(cost)
        self.assertIn(dead.whole("pvPrivateData") & 0xFFFFFFFF, found)
        self.assertLess(sum(costs) / len(costs), 2000)
        dead.put("solid", struct.pack("<i", old))
        self.game.call("SV_LinkEdict", dead.at, 0)

    def test_contents_of_the_same_place(self):
        """A thing that rests asks every frame whether it is in water. The way down the map's tree is taken once."""
        first, again = [], []
        points = [middle(t) for t in self.game.things() if t.number][:80]
        for costs in (first, again):
            costs.extend(self.cost("SV_TruePointContents", self.put(0, *p)) for p in points)
        self.assertEqual([c for c, _ in first], [c for c, _ in again])
        self.assertIn(-1, [c for c, _ in first])
        self.assertLess(sum(n for _, n in again), 0.7 * sum(n for _, n in first))

    def levels(self, style, pattern, time):
        g = self.game
        g.uc.mem_write(g.address("light_pattern") + 64 * style, pattern.encode() + b"\0")
        g.uc.mem_write(self.time_at(), struct.pack("<f", time))
        g.call("light_levels", self.room, self.room + 256)
        return g.floats("game_log", 128)[style], g.floats("game_log", 128)[64 + style]

    def time_at(self):
        """server.time comes after three words and the game's own functions."""
        text = (ROOT / "vendor/halflife/engine/eiface.h").read_text(errors="replace")
        functions = re.findall(r"\(\s*\*\s*pfn\w+\s*\)", text[:text.index("} DLL_FUNCTIONS;")][text[:text.index("} DLL_FUNCTIONS;")].rindex("typedef struct"):])
        return self.game.address("server") + 12 + 4 * len(functions)

    def test_light_that_is_switched_on_and_off(self):
        """Walls keep the light they were made with while a switch may turn it on again, and are drawn darker instead."""
        at = self.time_at()
        begin, step, active = struct.unpack("<ffi", self.game.uc.mem_read(at, 12))
        self.assertTrue(1 < begin < 10 and 0 < step < 0.2 and active == 1)
        self.assertEqual(self.levels(40, "a", begin + 20), (0, 0))
        self.assertEqual(self.levels(40, "m", begin + 21), (1, 1))
        for i in range(22, 60):
            now, made_for = self.levels(40, "ma"[i % 2], begin + i)
            self.assertEqual((now, made_for), (1 - i % 2, 1))
        self.assertEqual(self.levels(40, "a", begin + 80), (0, 0))      # for good: no need to darken it each frame
        self.game.uc.mem_write(at, struct.pack("<f", begin))

    def test_the_same_view_again(self):
        """Faces in view stay in fast memory: 734 of them in this hall, where only a part had room once."""
        g, at = self.game, self.put(0, 1305, -604, -483, 0, 156, 0)
        fov, = struct.unpack("<I", struct.pack("<f", 90))
        start, last, count = g.address("memory"), [None], [0]

        def read(_uc, _kind, address, _size, _value, _):
            if address >> 3 != last[0]:
                last[0] = address >> 3
                count[0] += 1
        for i in range(4):
            if i == 3:
                hook = g.uc.hook_add(UC_HOOK_MEM_READ, read, begin=start, end=start + 5 * 1024 * 1024)
                g.uc.ctl_flush_tb()
            g.call("world_draw", at, at + 12, fov, g.address("nothing") | 1)
        g.uc.hook_del(hook)
        faces = sum(bin(word).count("1") for word in struct.unpack("<512I", g.uc.mem_read(g.address("world_faces"), 2048)))
        self.assertGreater(faces, 700)
        self.assertLess(count[0] / faces, 5)

    def test_surfaces_are_made_quickly(self):
        """A step into another room takes hundreds of new ones: the time for each texel is what the player waits for."""
        spent = texels = made = 0
        for face in range(200, 700):
            self.game.call("surf_begin_frame", 48 * 1024)
            got, cost = self.cost("surf_get", face, 0, self.room)
            across, down = struct.unpack("<2f", self.game.uc.mem_read(self.room + 28, 8))
            if got & 1 and cost > 3000 and across * down >= 1024:
                spent, texels, made = spent + cost, texels + across * down, made + 1
        self.assertGreater(made, 20)
        self.assertLess(spent / texels, 52)

    def test_light_of_a_surface_that_waits(self):
        """Until its surface is made, a wall is lit at its corners, a thousand of them after a step into another room."""
        costs = []
        for face in range(200, 400):
            s, t = struct.unpack("<2I", struct.pack("<2f", 40, 40))
            costs.append(self.cost("surf_light_near", face, s, t)[1])
        self.assertLess(sum(costs) / len(costs), 200)

    def test_box_of_a_turned_part(self):
        """Fans that nothing collides with turn too. Their box decides whether they are drawn, so it holds them at any angle."""
        part = next(t for t in self.game.things("func_door_rotating"))
        kept = {name: self.game.uc.mem_read(part.at + FIELDS[name], size) for name, size in (("solid", 4), ("angles", 12), ("absmin", 12), ("absmax", 12))}
        reach = max(abs(v) for v in (*part.vector("mins")[:2], *part.vector("maxs")[:2]))
        part.put("solid", struct.pack("<i", 0))
        part.put("angles", struct.pack("<3f", 0, 137, 0))
        self.game.call("SV_LinkEdict", part.at, 0)
        self.assertTrue(self.game.call("link_box", part.number, self.room, self.room + 12)[0])
        low, high = (struct.unpack("<3f", self.game.uc.mem_read(self.room + at, 12)) for at in (0, 12))
        middle_of = part.vector("origin")
        for name, data in kept.items():
            part.put(name, bytes(data))
        self.game.call("SV_LinkEdict", part.at, 0)
        for k in range(2):
            self.assertLessEqual(low[k], middle_of[k] - reach)
            self.assertGreaterEqual(high[k], middle_of[k] + reach)

    def lines_read(self, *call):
        """For each entity, how often the call goes from one 8 byte line of the records to one of its own: a wait for slow memory."""
        g, last, count = self.game, [None], [0] * 900
        start = Thing(g, 0).at

        def read(_uc, _kind, address, _size, _value, _):
            if address >> 3 != last[0]:
                last[0] = address >> 3
                count[(address - start) // EDICT_BYTES] += 1
        hook = g.uc.hook_add(UC_HOOK_MEM_READ, read, begin=start, end=start + 900 * EDICT_BYTES)
        g.uc.ctl_flush_tb()                             # what ran before has no hook in it
        g.call(*call)
        g.uc.hook_del(hook)
        entities, = struct.unpack("<i", g.uc.mem_read(g.address("server") + 4, 4))
        return sorted(count[:entities])

    def test_things_at_rest(self):
        """Most of a map's entities wait for something. A frame must not read through them all."""
        step, = struct.unpack("<I", struct.pack("<f", 0.05))
        self.game.call("physics_frame", step)
        for reads, call in (3, ("physics_frame", step)), (2, ("scene_update",)):
            lines = self.lines_read(*call)
            self.assertGreater(len(lines), 450)
            self.assertLessEqual(lines[len(lines) // 2], reads, call)


if __name__ == "__main__":
    unittest.main()
