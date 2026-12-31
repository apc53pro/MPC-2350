"""What the running game shows as see-through, and by how much."""
import math
import struct

from tests.test_figure import FIGURE
from tests.test_game import middle, GameCase, Thing

SPRITE, BRUSH, STREAK = struct.Struct("<2i7f3BxI"), struct.Struct("<HBb2B2x6fI"), struct.Struct("<9f2i3BxI")
SOLID, OVER, ADD = range(3)


def rows(game, table, form):
    names = {"figures": "figure_count", "sprites_shown": "sprite_count", "brushes": "brush_count", "streaks": "streak_count"}
    count, = struct.unpack("<i", game.uc.mem_read(game.address(names[table]), 4))
    return list(form.iter_unpack(game.uc.mem_read(game.address(table), form.size * count))) if count else []


def mixes(game):
    """(mix, amount) of the figures, the player's own hands left out."""
    return [(f[-3], f[-2]) for f in rows(game, "figures", FIGURE) if not f[-5]]


def put(thing, **values):
    for name, value in values.items():
        thing.put(name, struct.pack("<f" if name == "renderamt" else "<i", value))


class SeeThroughTest(GameCase):
    def test_holograms(self):
        """Added light, weaker from afar and gone at 500 units."""
        seen = {}

        def go(far):
            def move(game):
                holo = game.holo = next(t for t in game.things("monster_generic", targetname="breakboxholo"))
                x, y, z = holo.vector("origin")
                turn = math.radians(holo.vector("angles")[1])
                game.put_player((x + far * math.cos(turn), y + far * math.sin(turn), z + 40), yaw=math.degrees(turn) + 180, fly=True)
            return move

        def look(game):
            seen[game.frame] = [a for m, a in mixes(game) if m == ADD]
        self.start("t0a0b", frames=16, script={4: go(70), 8: look, 9: go(250), 13: look})
        self.assertTrue(any(140 <= a <= 212 for a in seen[8]), seen)
        self.assertTrue(any(70 <= a <= 150 for a in seen[13]), seen)

    def test_a_body_fades(self):
        """As the game sets it, and by itself when it is told to."""
        seen = {}

        def look(game):
            seen[game.frame] = mixes(game)

        def fade(fx, amount):
            def set_all(game):
                for t in game.things():
                    if t.string("classname").startswith("monster_"):
                        put(t, rendermode=2, renderamt=amount, renderfx=fx)
            return set_all
        self.start("c1a0", frames=24, script={4: look, 5: fade(0, 100), 7: look, 8: fade(6, 150), 9: look, 11: look, 15: look, 22: look})
        self.assertIn((SOLID, 255), seen[4])
        self.assertIn((OVER, 100), seen[7])
        self.assertNotIn((SOLID, 255), seen[7])
        fast = [max((a for m, a in seen[i] if m == OVER), default=0) for i in (9, 11, 15, 22)]
        self.assertTrue(fast[0] > fast[1] > fast[2] > 0, fast)
        self.assertLess(fast[0] - fast[1], 60)              # 240 a second, at 20 frames a second
        self.assertEqual(fast[3], 0)

    def test_glass(self):
        """At the strength the map gives; walls with holes stay solid. Only what may be in view is listed, so go to a pane."""
        def go(game):
            pane = next(t for t in game.things() if t.whole("rendermode") == 2 and 0 < t.number_of("renderamt") < 255 and t.string("model").startswith("*"))
            game.put_player(middle(pane), fly=True)
        game = self.start("c1a0", frames=9, script={5: go})
        found = {(b[3], b[4]) for b in rows(game, "brushes", BRUSH) if b[1] & 8}
        self.assertIn((SOLID, 255), found)
        self.assertTrue(any(m == OVER and 0 < a < 255 for m, a in found), found)

    def test_messages(self):
        """Explosions and rings add light; smoke and blood cover."""
        game = self.start("c1a0", frames=5)
        at = game.address("game_log")
        eye = [int(v * 8) for v in game.floats("view_eye", 3)]

        def send(kind, rest):
            data = struct.pack("<B", kind) + rest
            game.uc.mem_write(at, data)
            game.uc.mem_write(game.address("sprite_count"), bytes(4))
            game.uc.mem_write(game.address("streak_count"), bytes(4))
            game.call("effects_message", at, len(data))
            game.call("effects_show")
            return rows(game, "sprites_shown", SPRITE)[-1:], rows(game, "streaks", STREAK)
        place = struct.pack("<3h", *eye)
        (boom,), dots = send(12, place)                     # TE_EXPLOSION2
        self.assertEqual(boom[9:12], (ADD, 180, 0))
        self.assertEqual({d[11] for d in dots}, {OVER})
        (spark,), dots = send(9, place)                     # TE_SPARKS
        self.assertEqual(spark[9:11], (ADD, 200))
        self.assertIn(ADD, {d[11] for d in dots})
