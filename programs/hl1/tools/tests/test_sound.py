"""Sound on the ARM build: what the firmware's mixer would play, compared with the unpacked files."""
import struct
import unittest

import numpy as np

from build_hl1 import INSTALL, sounds
from hlconv.soundconv import MOVES, STEPS
from hlconv.soundscan import read_sentences
from tests.test_game import GameCase
from tests.test_soundconv import unpack


def original(name):
    """A sound as the pack holds it, from flash or card."""
    files, card = sounds()
    table = files["sounds.tab"]
    count, = struct.unpack_from("<I", table, 4)
    for i in range(count):
        at, first, samples, loop, rate, on_card = struct.unpack_from("<3IiHH", table, 12 + 20 * i)
        if table[at:table.index(b"\0", at)].decode("latin-1") == name:
            data = card[132 * (first + 1):] if on_card else files["sounds.bin"][132 * first:]
            return unpack(data[:(samples + 255) // 256 * 132])[:samples].astype(float), rate, loop, on_card
    raise KeyError(name)


def best_match(heard, sound, rate):
    """How alike they are at the best delay, 0 to 1, and the loudness."""
    at = np.arange(int(len(sound) * 48000 / rate) - 48) * rate / 48000
    wanted = np.interp(at, np.arange(len(sound)), sound)
    size = 1 << (len(heard) + len(wanted)).bit_length()
    match = np.fft.irfft(np.fft.rfft(heard, size) * np.conj(np.fft.rfft(wanted, size)), size)[:len(heard)]
    shift = int(match.argmax())
    part = heard[shift:shift + len(wanted)]
    wanted = wanted[:len(part)]
    return float(part @ wanted / np.sqrt((part @ part) * (wanted @ wanted) + 1)), float(part @ wanted / (wanted @ wanted))


def names(wanted):
    """The first sound for which wanted(samples, loop, on_card) holds."""
    table = sounds()[0]["sounds.tab"]
    for i in range(struct.unpack_from("<I", table, 4)[0]):
        at, _, samples, loop, _, on_card = struct.unpack_from("<3IiHH", table, 12 + 20 * i)
        if wanted(samples, loop, on_card):
            return table[at:table.index(b"\0", at)].decode("latin-1")
    raise KeyError


def in_flash():
    """The sounds that start at once. Those on the card start a little later."""
    table = sounds()[0]["sounds.tab"]
    rows = [struct.unpack_from("<3IiHH", table, 12 + 20 * i) for i in range(struct.unpack_from("<I", table, 4)[0])]
    return {table[at:table.index(b"\0", at)].decode("latin-1") for at, *_, on_card in rows if not on_card}


class SoundTest(GameCase):
    EYE, RIGHT = (100.0, 200.0, 50.0), (0.0, -1.0, 0.0)     # looking along x

    def setUp(self):
        super().setUp()
        self.game = self.start("c1a0d", frames=4)
        self.game.call("sound_quiet")
        self.place = self.game.address("game_log")          # memory the test may use
        self.pass_time(4)
        self.game.heard.clear()

    def play(self, entity, channel, name, place=None, volume=1.0, falloff=0.8, flags=0, pitch=100):
        bits = lambda f: struct.unpack("<I", struct.pack("<f", f))[0]
        self.game.uc.mem_write(self.place, name.encode() + b"\0")
        if place:
            self.game.uc.mem_write(self.place + 128, struct.pack("<3f", *place))
        self.game.call("sound_play", entity, channel, self.place, self.place + 128 if place else 0, bits(volume), bits(falloff), flags, pitch)

    def pass_time(self, frames):
        for _ in range(frames):
            self.game.uc.mem_write(self.place + 200, struct.pack("<6f", *self.EYE, *self.RIGHT))
            self.game.call("sound_update", self.place + 200, self.place + 212, 1, self.game.address("sound_place") | 1)
            self.game.frame += 1
            self.game._mix()

    def heard(self):
        return np.concatenate(self.game.heard)

    def test_plain_sound_is_the_original(self):
        sound, rate, _, on_card = original("buttons/button1.wav")
        self.assertFalse(on_card)
        self.play(1, 3, "buttons/button1.wav")
        self.pass_time(30)
        out = self.heard()
        alike, loud = best_match(out[:, 0], sound, rate)
        self.assertGreater(alike, 0.99)
        self.assertAlmostEqual(loud, 0.7, delta=0.02)
        np.testing.assert_allclose(out[:, 0], out[:, 1])
        self.assertEqual(np.abs(out[-2400:]).max(), 0)

    def test_side_and_distance(self):
        self.play(0, 0, "buttons/button1.wav", (100.0, -100.0, 50.0), falloff=1.0)      # 300 to the right
        self.pass_time(30)
        out = self.heard()
        self.assertEqual(np.abs(out[:, 0]).max(), 0)
        self.assertAlmostEqual(best_match(out[:, 1], *original("buttons/button1.wav")[:2])[1], 0.7 * 0.7 * 2, delta=0.02)

    def test_too_far(self):
        self.play(0, 0, "buttons/button1.wav", (2000.0, 200.0, 50.0), falloff=1.0)
        self.pass_time(5)
        self.assertEqual(np.abs(self.heard()).max(), 0)

    def test_long_speech_from_the_card(self):
        name = names(lambda samples, loop, on_card: on_card and 30000 < samples < 40000)
        self.play(1, 2, name)
        self.pass_time(80)
        self.assertGreater(best_match(self.heard()[:, 0], *original(name)[:2])[0], 0.99, name)

    def test_loop_goes_on_and_stops(self):
        name = names(lambda samples, loop, on_card: loop == 0 and 4000 < samples < 16000)
        sound, rate, *_ = original(name)
        self.play(1, 6, name)
        self.pass_time(60)
        twice = np.concatenate([sound, sound])
        self.assertGreater(best_match(self.heard()[:, 0], twice, rate)[0], 0.99, name)
        self.play(1, 6, name, flags=1 << 5)
        self.pass_time(4)
        self.assertEqual(np.abs(np.concatenate(self.game.heard[-3:])).max(), 0)

    def test_pitch_and_volume_change(self):
        name = names(lambda samples, loop, on_card: loop == 0 and samples > 4000)
        self.play(1, 6, name, volume=0.5, pitch=150)
        self.pass_time(3)
        rate, left, _ = struct.unpack("<3f", self.game.uc.mem_read(self.voice() + 20, 12))
        self.assertAlmostEqual(rate, original(name)[1] * 1.5 / 48000, places=4)
        self.assertAlmostEqual(left, 0.35, places=3)
        self.play(1, 6, name, volume=1.0, flags=1 << 6)
        self.play(1, 6, name, flags=1 << 7, pitch=80)
        self.pass_time(1)
        rate, left, _ = struct.unpack("<3f", self.game.uc.mem_read(self.voice() + 20, 12))
        self.assertAlmostEqual(rate, original(name)[1] * 0.8 / 48000, places=4)
        self.assertAlmostEqual(left, 0.7, places=3)

    def voice(self):
        table, count = self.game.voices
        return next(table + 72 * i for i in range(count) if struct.unpack("<I", self.game.uc.mem_read(table + 72 * i + 44, 4))[0] == 1)

    def test_new_sound_replaces_old_on_the_same_channel(self):
        self.play(1, 3, "buttons/button1.wav")
        self.play(1, 3, "buttons/button2.wav")
        self.pass_time(30)
        self.assertGreater(best_match(self.heard()[:, 0], *original("buttons/button2.wav")[:2])[0], 0.99)

    def test_sentence_is_its_words(self):
        table = sounds()[0]["sounds.tab"]
        packed = set(table[12 + 20 * struct.unpack_from("<I", table, 4)[0]:].decode("latin-1").split("\0"))
        spoken = read_sentences((INSTALL / "sound/sentences.txt").read_text("latin-1"))
        number, (name, words) = next((i, s) for i, s in enumerate(spoken) if len(s[1]) >= 3 and all(f in packed and not o for f, o in s[1]) and
                                     all(original(f)[1] == 11025 for f, _ in s[1]))
        whole = np.concatenate([original(f)[0] for f, _ in words])
        for ask in ("!" + name, f"!{number}"):
            self.game.heard.clear()
            self.play(1, 2, ask)
            self.pass_time(12 + int(len(whole) / 11025 * 20))
            self.assertGreater(best_match(self.heard()[:, 0], whole, 11025)[0], 0.96, name)     # words from the card leave tiny gaps

    def test_word_pitch(self):
        """hgrunt/clik(p120) is spoken a fifth faster."""
        packed = in_flash()
        spoken = dict(read_sentences((INSTALL / "sound/sentences.txt").read_text("latin-1")))
        name = next(n for n, words in spoken.items() if words and words[0][1] == {"p": 120} and words[0][0] in packed)
        first = original(spoken[name][0][0])[0]
        self.play(1, 2, "!" + name)
        self.pass_time(10)
        length = int(len(first) / (11025 * 1.2) * 48000)        # the next word is louder and would match better
        self.assertGreater(best_match(self.heard()[:length, 0], first, 11025 * 1.2)[0], 0.93, name)
        self.assertLess(best_match(self.heard()[:length, 0], first, 11025)[0], 0.8, name)

    def test_mouth_follows_speech(self):
        name = names(lambda samples, loop, on_card: on_card and samples > 30000)
        self.play(1, 2, name)
        open_ = []
        for _ in range(30):
            self.pass_time(1)
            open_.append(self.game.call("sound_mouth", 1)[0])
        self.assertGreater(max(open_), 5)
        self.assertLessEqual(max(open_), 64)
        self.assertEqual(self.game.call("sound_mouth", 7)[0], 0)

    def test_sentence_numbers_are_the_games(self):
        game = self.game
        count, = struct.unpack("<i", game.uc.mem_read(game.address("gcallsentences"), 4))
        raw = bytes(game.uc.mem_read(game.address("gszallsentencenames"), count * 16))
        ours = [n for n, _ in read_sentences((INSTALL / "sound/sentences.txt").read_text("latin-1"))]
        self.assertEqual([raw[i * 16:i * 16 + 16].split(b"\0")[0].decode("latin-1").upper() for i in range(count)], ours)

    def test_walking_makes_steps(self):
        loud = {}
        for keys in ({}, {0x1A: [(8, 99)]}):
            game = self.start("c1a0d", frames=40, keys=keys)
            loud[bool(keys)] = sum(np.abs(f).mean() for f in game.heard[10:])
            self.assertEqual(struct.unpack("<3i", game.uc.mem_read(game.address("sound_stats"), 12))[2], 0, "sounds without a file")
        self.assertGreater(loud[True], loud[False] * 1.2 + 10)


if __name__ == "__main__":
    unittest.main()


def encode(target, value, index):
    """One sample as IMA ADPCM: its code, and what the player then has."""
    step, change = STEPS[index], target - value
    code = 8 if change < 0 else 0
    rest, done = abs(change), step >> 3
    for bit, part in ((4, step), (2, step >> 1), (1, step >> 2)):
        if rest >= part:
            code |= bit
            rest -= part
            done += part
    value = max(-32768, min(32767, value - done if code & 8 else value + done))
    return code, value, max(0, min(88, index + MOVES[code & 7]))


class MusicTest(SoundTest):
    """A piece of music from the card, both sides, beside other sounds."""
    BLOCKS = 40

    def blocks(self, sides):
        """Packs samples the way musicconv.py has ffmpeg do it."""
        out = bytearray()
        state = [[0, 0], [0, 0]]
        for b in range(self.BLOCKS):
            packed = []
            for k in range(2):
                part = sides[k][b * 1017:(b + 1) * 1017]
                value, index = int(part[0]), state[k][1]
                out += struct.pack("<hBB", value, index, 0)
                codes = []
                for target in part[1:]:
                    code, value, index = encode(int(target), value, index)
                    codes.append(code)
                state[k] = [value, index]
                packed.append(codes)
            for g in range(127):
                for codes in packed:
                    c = codes[g * 8:g * 8 + 8]
                    out += bytes(c[i] | c[i + 1] << 4 for i in range(0, 8, 2))
        return bytes(out)

    def setUp(self):
        super().setUp()
        t = np.arange(self.BLOCKS * 1017) / 22050
        self.sides = [8000 * np.sin(2 * np.pi * (200 * t + 300 * t * t)), 8000 * np.sin(2 * np.pi * (900 * t - 250 * t * t))]
        (self.tmp / "hl/music").mkdir(exist_ok=True)
        (self.tmp / "hl/music/07.adp").write_bytes(self.blocks(self.sides))

    def track(self):
        return struct.unpack("<i", self.game.uc.mem_read(self.game.address("music"), 4))[0]

    def test_both_sides(self):
        self.game.call("music_play", 7, 0)
        self.pass_time(60)
        out = self.heard()
        for k in range(2):
            alike, loud = best_match(out[:, k], self.sides[k], 22050)
            self.assertGreater(alike, 0.98)
            self.assertAlmostEqual(loud, 0.45, delta=0.03)
        self.assertEqual(self.track(), 0)      # it ended
        self.assertEqual(np.abs(out[-2400:]).max(), 0)

    def test_goes_on_after_a_pause(self):
        self.game.call("music_play", 7, 1)
        self.pass_time(12)
        self.game.call("sound_pause")
        self.game.heard.clear()
        self.pass_time(12)
        out = self.heard()
        half = self.sides[0][int(0.45 * 22050):int(1.0 * 22050)]
        self.assertGreater(best_match(out[:, 0], half, 22050)[0], 0.9)
        self.pass_time(40)
        self.assertEqual(self.track(), 7)      # and starts again


for _name in dir(SoundTest):                    # only its own tests
    if _name.startswith("test_"):
        setattr(MusicTest, _name, None)
