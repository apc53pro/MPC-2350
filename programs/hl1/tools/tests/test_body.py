"""Hits on parts of a body: which of a model's boxes a shot meets, and what the game makes of it."""
import math
import random
import struct
import unittest

from build_hl1 import INSTALL
from tests.test_game import FIELDS, GameCase, Thing

MAGNUM = 3                      # BULLET_PLAYER_357: 40 points


def hit_boxes(model):
    """[(bone, group, low, high)] from Valve's file."""
    data = (INSTALL / f"models/{model}.mdl").read_bytes()
    count, at = struct.unpack_from("<2i", data, 156)
    rows = [struct.unpack_from("<2i6f", data, at + 32 * i) for i in range(count)]
    return [(r[0], r[1], r[2:5], r[5:8]) for r in rows]


def first_box(boxes, bones, start, end):
    """(group, fraction) of the box that a line meets first, or None."""
    best = None
    for bone, group, low, high in boxes:
        m = bones[bone]
        a, b = ([sum((p[r] - m[r][3]) * m[r][c] for r in range(3)) for c in range(3)] for p in (start, end))
        enter, leave = 0.0, 1.0
        for k in range(3):
            d = b[k] - a[k]
            if abs(d) < 1e-9:
                if not low[k] < a[k] < high[k]:
                    leave = -1
                continue
            t = sorted(((low[k] - a[k]) / d, (high[k] - a[k]) / d))
            enter, leave = max(enter, t[0]), min(leave, t[1])
        if enter < leave and (best is None or enter < best[1]):
            best = group, enter
    return best


class BodyCase(GameCase):
    def bones(self, game, thing):
        game.call("scene_bone", thing.at, 0, game.address("staging"))
        raw = struct.unpack(f"<{128 * 12}f", game.uc.mem_read(game.address("figure_bone"), 128 * 48))
        return [[raw[i + 4 * r:i + 4 * r + 4] for r in range(3)] for i in range(0, len(raw), 12)]

    def lines(self, boxes, bones, seed=1, many=60):
        """Lines of 300 units through points in random boxes, from outside all of them, and what they meet first."""
        rng = random.Random(seed)
        for _ in range(many):
            bone, _, low, high = rng.choice(boxes)
            p = [rng.uniform(0.7 * a + 0.3 * b, 0.3 * a + 0.7 * b) for a, b in zip(low, high)]
            m = bones[bone]
            at = [sum(m[r][c] * p[c] for c in range(3)) + m[r][3] for r in range(3)]
            turn, rise = rng.uniform(0, 2 * math.pi), rng.uniform(-0.6, 0.6)
            way = math.cos(turn) * math.cos(rise), math.sin(turn) * math.cos(rise), math.sin(rise)
            start, end = ([at[k] + s * 150 * way[k] for k in range(3)] for s in (-1, 1))
            met = first_box(boxes, bones, start, end)
            if met[1] > 0:                          # not from inside another box
                yield start, end, way, met

    def whole_of(self, *numbers):
        return struct.unpack(f"<{len(numbers)}I", struct.pack(f"<{len(numbers)}f", *numbers))

    def trace(self, game, thing, start, end, half=(0, 0, 0)):
        """(group, fraction, hit) of the engine's move against one entity."""
        at = game.address("staging")
        game.uc.mem_write(at, struct.pack("<12f", *start, *(-h for h in half), *half, *end))
        game.call("SV_ClipMoveToEntity", thing.at, at, at + 12, at + 24, at + 36, at + 64)
        t = struct.unpack("<4i f 3f 4f I i", game.uc.mem_read(at + 64, 56))
        return t[13], t[4], t[4] < 1 or t[1] != 0

    def shoot(self, game, start, way):
        """The player's magnum, by the game's own function."""
        player = Thing(game, 1)
        private, = struct.unpack("<I", game.uc.mem_read(player.at + FIELDS["pvPrivateData"], 4))
        at = game.address("staging")            # the vectors go by address
        game.uc.mem_write(at, struct.pack("<9f", *start, *way, 0, 0, 0))
        game.call("_ZN11CBaseEntity17FireBulletsPlayerEj6VectorS0_S0_fiiiP9entvars_si", at + 64, private, 1,
                  at, at + 12, at + 24, *self.whole_of(8192), MAGNUM, 0, 0, player.at + FIELDS["classname"], 0)


class BodyTest(BodyCase):
    def agrees(self, game, name, model):
        thing = next(game.things(name))
        boxes, bones = hit_boxes(model), self.bones(game, thing)
        groups = set()
        for start, end, _, expected in self.lines(boxes, bones):
            group, fraction, hit = self.trace(game, thing, start, end)
            self.assertTrue(hit)
            self.assertAlmostEqual(fraction, expected[1], delta=0.003)
            if group != expected[0]:                # two boxes at the same place
                self.assertLess(abs(fraction - expected[1]), 0.001)
            else:
                groups.add(group)
        return groups

    def test_people(self):
        game = self.start("c1a0d", frames=8)
        groups = self.agrees(game, "monster_scientist", "scientist")
        self.assertTrue({1, 2} <= groups, "head and chest")
        # A line past the body but inside its box meets nothing; a wide mover still meets the box.
        thing = next(game.things("monster_scientist"))
        x, y, z = thing.vector("origin")
        start, end = (x - 40, y - 15, z + 71), (x - 13, y + 15, z + 71)
        self.assertIsNone(first_box(hit_boxes("scientist"), self.bones(game, thing), start, end))
        self.assertFalse(self.trace(game, thing, start, end)[2])
        self.assertTrue(self.trace(game, thing, (x - 100, y, z + 36), (x, y, z + 36), (16, 16, 36))[2])

    def test_gonarch(self):
        game = self.start("c4a2", frames=8)
        self.agrees(game, "monster_bigmomma", "big_mom")
        thing = next(game.things("monster_bigmomma"))
        thing.put("takedamage", struct.pack("<f", 2))
        lost = {}
        for start, _, way, (group, _) in self.lines(hit_boxes("big_mom"), self.bones(game, thing), many=200):
            if group in lost:
                continue
            before = thing.number_of("health")
            self.shoot(game, start, way)
            lost[group] = before - thing.number_of("health")
            if len(lost) == 2:
                break
        self.assertGreaterEqual(lost[1], 30, "a shot in the sack")
        self.assertLess(lost[0], 1, "a shot in a leg")

    def test_nihilanth(self):
        """With his head open, only a shot into it kills him."""
        game = self.start("c4a3", frames=8)
        self.agrees(game, "monster_nihilanth", "nihilanth")
        thing = next(game.things("monster_nihilanth"))
        thing.put("takedamage", struct.pack("<f", 2))
        private, = struct.unpack("<I", game.uc.mem_read(thing.at + FIELDS["pvPrivateData"], 4))
        rows = game.address("_ZN10CNihilanth10m_SaveDataE")
        state = next(private + at for _, name, at, _ in (struct.unpack("<iIih2x", game.uc.mem_read(rows + 16 * i, 16)) for i in range(20))
                     if game.cstring(name) == "m_irritation")
        game.uc.mem_write(state, struct.pack("<i", 2))
        shots = {}
        for start, _, way, (group, _) in self.lines(hit_boxes("nihilanth"), self.bones(game, thing), many=400):
            shots.setdefault(group, (start, way))
        thing.put("health", struct.pack("<f", 20))
        self.shoot(game, *shots[1])
        self.assertEqual(thing.number_of("health"), 1)
        self.shoot(game, *shots[2])
        self.assertLessEqual(thing.number_of("health"), 0)

    def test_tentacle(self):
        """Its body is between its boxes' ends, not one large box: the player can stand near it, and it strikes them."""
        game = self.start("c1a4i", frames=9)
        bones = self.bones(game, next(game.things("monster_tentacle")))
        bone, _, low, high = next(b for b in hit_boxes("tentacle2") if b[1] >= 3)
        m, p = bones[bone], [(a + b) / 2 for a, b in zip(low, high)]
        at = [sum(m[r][c] * p[c] for c in range(3)) + m[r][3] for r in range(3)]
        game = self.start("c1a4i", frames=16, script={8: lambda g: g.put_player(at)})
        self.assertLess(Thing(game, 1).number_of("health"), 100)


if __name__ == "__main__":
    unittest.main()
