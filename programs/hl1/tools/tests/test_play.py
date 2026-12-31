"""The menu, the display, weapons, travel between maps and saved games, played through keys on the finished program."""
import shutil
import struct

from build_hl1 import copy_card_files
from tests.fixtures import TempCase
from tests.test_game import Game, Thing, middle, program

ENTER, ESCAPE, DOWN, UP, RIGHT, W, F6, F7, ONE, TWO, THREE, Q, R, F = 0x28, 0x29, 0x51, 0x52, 0x4F, 0x1A, 0x3F, 0x40, 0x1E, 0x1F, 0x20, 0x14, 0x15, 0x09
FIRE = 1
MUSIC_MAP, MUSIC_TRACK = "c1a1c", 6
# From the menu to the Office Complex chapter, medium. There by frame 25, with every weapon.
OFFICE = {DOWN: [(5, 5), (9, 9), (11, 11), (13, 13)], ENTER: [(3, 3), (7, 7), (17, 17)]}


def also(keys, more):
    return {k: keys.get(k, []) + more.get(k, []) for k in keys | more}


class PlayCase(TempCase):
    def play(self, maps, start=None, kind=Game, frame_us=50000, **options):
        image, symbols = program()
        shutil.rmtree(self.tmp / "hl", ignore_errors=True)
        copy_card_files(self.tmp / "hl", maps)
        values = {"first_map": start.encode() + b"\0"} if start else {}
        game = kind(image, root=self.tmp, symbols=symbols, frame_us=frame_us, values=values, **options)
        game.run(9_000_000_000)
        return game

    def whole(self, game, symbol, at=0):
        return struct.unpack("<i", game.uc.mem_read(game.address(symbol) + at, 4))[0]

    def time(self, game):
        """The game's own seconds."""
        return struct.unpack("<f", game.uc.mem_read(self.whole(game, "server", 8), 4))[0]


class MenuTest(PlayCase):
    def test_new_game(self):
        """New game, difficult: the train ride."""
        seen = {}
        game = self.play(["c0a0"], frames=24, keys={ENTER: [(3, 3), (15, 15)], UP: [(5, 5), (7, 7)], RIGHT: [(9, 9)], DOWN: [(11, 11), (13, 13)]},
                         script={8: lambda g: seen.update(before=g.words("current_map"))})
        self.assertEqual((seen["before"].strip(), game.words("current_map").strip()), ("", "c0a0"))
        self.assertIn("GAME SKILL LEVEL:3", game.words("game_log"))

    def test_pause(self):
        """Nothing moves while the menu is open, and Escape goes back to the game."""
        times = {}
        note = lambda g: times.update({g.frame: self.time(g)})
        self.play(["c1a0"], "c1a0", frames=30, keys={ESCAPE: [(8, 8), (20, 20)]}, script={11: note, 18: note, 28: note})
        self.assertEqual(times[11], times[18])
        self.assertGreater(times[28], times[18])

    def test_options_are_kept(self):
        self.play(["c1a0"], frames=24, keys={UP: [(3, 3), (5, 5)], ENTER: [(7, 7), (15, 15)], DOWN: [(9, 9), (11, 11)], RIGHT: [(13, 13)]})
        _, mouse, volume, music, invert, speed = struct.unpack("<I5i", (self.tmp / "hl/options.dat").read_bytes())
        self.assertEqual((mouse, volume, music, invert, speed), (6, 8, 8, 0, 0))

    def test_mouse(self):
        """The pointer starts in the middle. Options, then the volume pulled to its end, then OK."""
        game = self.play(["c1a0"], frames=30, mouse={3: (-250, 168), 9: (90, -128), 14: (200, 0), 19: (20, 132)},
                         buttons={FIRE: [(5, 6), (11, 16), (21, 22)]})
        _, mouse, volume, music, invert, speed = struct.unpack("<I5i", (self.tmp / "hl/options.dat").read_bytes())
        self.assertEqual((mouse, volume, music, invert, speed), (5, 10, 8, 0, 0))

    def test_save_leave_and_load(self):
        """Save from the menu, leave the game, load it again."""
        seen = {}
        look = lambda g: seen.update({g.frame: (g.words("current_map").strip(), self.whole(g, "menu"))})
        text = lambda g: seen.update(text=bytes(g.uc.mem_read(g.address("shown_texts"), 5 * 552)))
        self.play(["c1a0"], "c1a0", frames=66, script={18: look, 17: text, 32: look, 64: look},
                  keys={ESCAPE: [(6, 6), (22, 22)], DOWN: [(8, 8), (10, 10), (36, 36), (42, 42), (44, 44)], ENTER: [(12, 12), (15, 15), (28, 28), (38, 38), (46, 46)],
                        UP: [(24, 24), (26, 26)]})
        self.assertEqual(seen[18], ("c1a0", 0), "back in the game after saving")
        self.assertIn(b"Saved...", seen["text"])
        self.assertEqual(seen[32], ("", 1), "the main menu")
        self.assertEqual(seen[64], ("c1a0", 0), "loaded")
        self.assertTrue((self.tmp / "hl/save2.sav").exists())


class WeaponTest(PlayCase):
    def test_choose_and_fire(self):
        seen = {}

        def look(game):
            seen[game.frame] = Thing(game, 1).string("viewmodel"), self.whole(game, "current")

        def shot(game):
            seen["shot"] = self.whole(game, "held_weapon")
        game = self.play(["c1a2"], frames=76, keys=also(OFFICE, {THREE: [(34, 34)], ONE: [(60, 60)]}),
                         buttons={FIRE: [(38, 39), (50, 51), (64, 65)]}, script={33: look, 47: look, 53: shot, 74: look})
        self.assertIn("9mmAR", seen[47][0])
        self.assertNotEqual(seen[33][0], seen[47][0])
        self.assertIn(seen["shot"], (5, 6, 7), "its firing movements")
        self.assertIn("crowbar", seen[74][0])

    def test_new_model_overlaps_drawing(self):
        """The next weapon's texture does not wait until the GPU has drawn the frame before."""
        sent = {0x10B: 0, 3: 0}

        class Watch(Game):
            def _do_gpu(self, command, pointer, words):
                if command in sent and self.frame > 33:
                    address, _, size = self._args(pointer, words)
                    sent[command] += size if 0x580000 <= address < 0x680000 else 0
                return super()._do_gpu(command, pointer, words)
        self.play(["c1a2"], kind=Watch, frames=48, keys=also(OFFICE, {THREE: [(34, 34)]}), buttons={FIRE: [(38, 39)]})
        self.assertGreater(sent[0x10B], 0)
        self.assertEqual(sent[3], 0)

    def test_last_weapon_and_light(self):
        seen = {}
        game = self.play(["c1a2"], frames=62, keys=also(OFFICE, {THREE: [(34, 34)], Q: [(48, 48)], F: [(54, 54)]}), buttons={FIRE: [(38, 39)]},
                         script={i: lambda g: seen.update({g.frame: Thing(g, 1).string("viewmodel")}) for i in (33, 46, 60)})
        self.assertEqual(seen[33], seen[60])
        self.assertNotEqual(seen[33], seen[46])
        self.assertEqual(self.whole(game, "light_on"), 1)

    def test_no_suit_no_display(self):
        game = self.play(["c1a0"], "c1a0", frames=12)
        self.assertEqual(self.whole(game, "shelves"), 0)


class EffectsTest(PlayCase):
    def marks(self, game):
        """The decals that shots left: {(face, texture)}."""
        count = self.whole(game, "decal_count")
        rows = game.uc.mem_read(game.address("decals"), 8 * count) if count else b""
        return [struct.unpack_from("<HBB2h", rows, i) for i in range(0, len(rows), 8) if not rows[i + 3]]

    def surfaces(self, game):
        return struct.unpack("<8I", game.uc.mem_read(game.address("surf_stats"), 32))

    def test_shots_leave_marks_and_flash(self):
        """Marks are on the wall, there are flashes, and a saved game keeps the marks."""
        seen, flashes = {}, []
        marks = lambda g: seen.update({g.frame: self.marks(g)})
        game = self.play(["c1a2"], frames=80, keys=also(OFFICE, {TWO: [(32, 32)], F6: [(58, 58)], F7: [(66, 66)]}),
                         buttons={FIRE: [(35, 36), (44, 54)]},
                         script={i: lambda g: flashes.append(self.whole(g, "sprite_count")) for i in range(40, 57)} | {34: marks, 57: marks, 78: marks})
        self.assertEqual(seen[34], [])
        self.assertGreater(len(seen[57]), 1)
        self.assertGreater(max(flashes), 0)
        self.assertEqual(seen[78], seen[57])

    def test_flashlight_lights_the_wall(self):
        """The wall in front is lit in place: nothing is made from the start again."""
        seen = {}
        look = lambda g: seen.update({g.frame: self.surfaces(g)})
        self.play(["c1a2"], frames=44, keys=also(OFFICE, {F: [(36, 36)]}), script={i: look for i in range(33, 44)})
        self.assertEqual(sum(seen[i][4] for i in range(33, 36)), 0)
        self.assertGreater(sum(seen[i][4] for i in range(36, 44)), 0)


class MusicPlayTest(PlayCase):
    def test_a_place_starts_its_music(self):
        """Walking into it, with the track on the card."""
        def go(game):
            game.put_player(middle(next(game.things("trigger_cdaudio"))))
        image, symbols = program()
        shutil.rmtree(self.tmp / "hl", ignore_errors=True)
        copy_card_files(self.tmp / "hl", [MUSIC_MAP])
        (self.tmp / "hl/music").mkdir()
        for track in range(2, 29):
            (self.tmp / f"hl/music/{track:02}.adp").write_bytes(bytes(1024 * 200))
        game = Game(image, root=self.tmp, symbols=symbols, frame_us=50000, values={"first_map": MUSIC_MAP.encode() + b"\0"}, frames=16, script={6: go})
        game.run(9_000_000_000)
        self.assertEqual(self.whole(game, "music"), MUSIC_TRACK)


class ChapterTest(PlayCase):
    def test_equipment_survives_death(self):
        """Chapters start with weapons, and so does the game that dying leads back to."""
        seen = {}
        look = lambda g: seen.update({g.frame: Thing(g, 1).whole("weapons")})

        def die(game):
            game.uc.mem_write(game.address("game_events"), struct.pack("<i", 1))
        self.play(["c1a2"], frames=54, keys=OFFICE, script={34: look, 36: die, 52: look})
        self.assertLess(seen[34], 0, "no suit")
        self.assertGreater(bin(seen[34] & 0x7FFFFFFF).count("1"), 10)
        self.assertEqual(seen[34], seen[52])

    def test_suit_after_the_disaster(self):
        keys = {DOWN: [(5, 5), (9, 9), (11, 11)], ENTER: [(3, 3), (7, 7), (15, 15)]}
        game = self.play(["c1a1"], frames=36, keys=keys)
        self.assertEqual(game.words("current_map").strip(), "c1a1")
        self.assertEqual(Thing(game, 1).whole("weapons"), -2 ** 31)


class TravelTest(PlayCase):
    def test_there_and_back(self):
        """Through an exit and back again: the player keeps the place, and the first map is as it was left."""
        seen = {}

        def leave(game):
            exit_ = next(e for e in game.things("trigger_changelevel") if e.whole("solid") == 1)
            if game.frame == 4:
                Thing(game, 1).put("health", struct.pack("<f", 61))
                people = list(game.things("monster_scientist"))
                people[0].put("health", struct.pack("<f", 7))
            game.put_player(middle(exit_))
        def look(game):
            seen[game.frame] = game.words("current_map").strip(), Thing(game, 1).number_of("health")
        game = self.play(["c1a0d", "c1a0a"], "c1a0d", frames=34, script={4: leave, 14: look, 18: leave, 32: look})
        self.assertEqual(seen, {14: ("c1a0a", 61), 32: ("c1a0d", 61)})
        self.assertEqual(sum(t.number_of("health") == 7 for t in game.things("monster_scientist")), 1)
        self.assertEqual(len(list(game.things("player"))), 1)


class SaveTest(PlayCase):
    def test_quick_save(self):
        where = {}
        note = lambda g: where.update({g.frame: (Thing(g, 1).vector("origin"), len(list(g.things())))})
        self.play(["c1a0"], "c1a0", frames=34, keys={F6: [(8, 8)], W: [(12, 20)], F7: [(23, 23)]}, script={7: note, 21: note, 32: note})
        apart = lambda a, b: max(abs(x - y) for x, y in zip(where[a][0], where[b][0]))
        self.assertGreater(apart(7, 21), 30)
        self.assertLess(apart(7, 32), 2)
        self.assertLessEqual(abs(where[7][1] - where[32][1]), 2)

    def test_weapons_are_saved(self):
        seen = {}
        look = lambda g: seen.update({g.frame: (Thing(g, 1).whole("weapons"), Thing(g, 1).string("viewmodel"), g.uc.mem_read(g.address("ammo"), 128))})
        self.play(["c1a2"], frames=62, keys=also(OFFICE, {F6: [(34, 34)], F7: [(42, 42)]}), script={33: look, 60: look})
        self.assertEqual(seen[33], seen[60])

    def test_death_goes_back(self):
        """The game asks for the last save when a dead player fires."""
        def die(game):
            Thing(game, 1).put("health", struct.pack("<f", 50))
            game.uc.mem_write(game.address("game_events"), struct.pack("<i", 1))
        game = self.play(["c1a0"], "c1a0", frames=26, script={10: die})
        self.assertEqual(Thing(game, 1).number_of("health"), 100)

    def test_cut_file_is_not_used(self):
        def cut(game):
            path = self.tmp / "hl/save1.sav"
            path.write_bytes(b"\0" * 4 + path.read_bytes()[4:])
        game = self.play(["c1a0"], "c1a0", frames=24, keys={F6: [(6, 6)], F7: [(14, 14)]}, script={12: cut})
        self.assertGreater(self.time(game), 0.5)
        self.assertEqual(game.words("current_map").strip(), "c1a0")
