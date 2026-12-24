import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

from hlconv.soundconv import BLOCK, MOVES, STEPS, build_sounds, pack, read_wav, slower
from hlconv.soundscan import animation_events, read_sentences


def unpack(data):
    """Written from the format's description, not from pack()."""
    out = []
    for at in range(0, len(data), BLOCK):
        value, index = struct.unpack_from("<hB", data, at)
        for byte in data[at + 4:at + BLOCK]:
            for code in (byte & 15, byte >> 4):
                step = STEPS[index]
                change = (step >> 3) + (step if code & 4 else 0) + (step >> 1 if code & 2 else 0) + (step >> 2 if code & 1 else 0)
                value = max(-32768, min(32767, value + (-change if code & 8 else change)))
                index = max(0, min(88, index + MOVES[code & 7]))
                out.append(value)
    return np.array(out)


def wav(samples, rate=11025, cue=None):
    body = b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate, 1, 8) + b"data" + struct.pack("<I", len(samples)) + bytes(samples)
    body += bytes(len(samples) % 2)
    if cue is not None:
        body += b"cue " + struct.pack("<II", 28, 1) + struct.pack("<II4sIII", 1, 0, b"data", 0, 0, cue)
    return b"RIFF" + struct.pack("<I", len(body)) + body


class SoundTest(unittest.TestCase):
    def test_packing_keeps_the_sound(self):
        t = np.arange(5000) / 11025
        wave = 9000 * np.sin(2 * np.pi * 440 * t) + 3000 * np.sin(2 * np.pi * 1700 * t)
        got = unpack(pack(wave))[:5000]
        noise = np.sqrt(np.mean((got - wave) ** 2)) / np.sqrt(np.mean(wave ** 2))
        self.assertLess(noise, 0.06)

    def test_wav_with_loop(self):
        samples, rate, loop = read_wav(wav([128, 255, 0], cue=1))
        self.assertEqual((samples.tolist(), rate, loop), ([0, 32512, -32768], 11025, 1))

    def test_half_the_rate(self):
        t = np.arange(4410) / 22050
        samples, rate, loop = slower(1000 * np.sin(2 * np.pi * 300 * t), 22050, 2000)
        self.assertEqual((len(samples), rate, loop), (2205, 11025, 1000))
        self.assertLess(np.abs(samples[50:-50] - 1000 * np.sin(2 * np.pi * 300 * np.arange(2205) / 11025)[50:-50]).max(), 15)

    def test_sentences(self):
        text = "// note\nA0 hgrunt/(t30) squad!, we!(e80 p90) go\n\nB1\n1X no\nC one(s5). two\n"
        self.assertEqual(read_sentences(text), [
            ("A0", [("hgrunt/squad!.wav", {"t": 30}), ("vox/_comma.wav", {}), ("hgrunt/we!.wav", {"t": 30, "e": 80, "p": 90}),
                    ("hgrunt/go.wav", {"t": 30})]),
            ("C", [("vox/one.wav", {"s": 5}), ("vox/_period.wav", {}), ("vox/two.wav", {})])])

    def test_animation_events(self):
        data = bytearray(400 + 76)
        data[:4] = b"IDST"
        struct.pack_into("<2i", data, 164, 1, 200)
        struct.pack_into("<2i", data, 248, 1, 400)
        data[412:412 + 9] = b"*a/b.wav\0"
        self.assertEqual(animation_events(bytes(data)), {"*a/b.wav"})

    def test_what_goes_to_the_card(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            for name, size in (("a.wav", 3000), ("short.wav", 256), ("long.wav", 9000)):
                (folder / name).write_bytes(wav([128 + i % 7 for i in range(size)]))
            (folder / "bad.wav").write_bytes(b"no")
            table, flash, card, sentences, bad = build_sounds(folder, {"a.wav"}, {"short.wav", "long.wav", "bad.wav"},
                                                              [("S", [("long.wav", {"p": 120}), ("bad.wav", {})])], 12 * BLOCK + BLOCK)
        self.assertEqual(bad, ["bad.wav"])
        self.assertEqual(struct.unpack_from("<4sI", table), (b"HLSN", 3))
        rows = {table[r[0]:table.index(b"\0", r[0])].decode(): r[1:] for r in struct.iter_unpack("<3IiHH", table[12:72])}
        self.assertEqual({n: r[-1] for n, r in rows.items()}, {"a.wav": 0, "short.wav": 0, "long.wav": 1})
        self.assertEqual(len(flash), 13 * BLOCK)
        self.assertEqual(len(card), BLOCK + 36 * BLOCK)
        self.assertEqual(card[4:8], table[8:12])
        at, = struct.unpack_from("<I", sentences, 8)
        self.assertEqual(struct.unpack_from("<I", sentences, at + 4)[0], 1)
        self.assertEqual(struct.unpack_from("<H6B", sentences, at + 8), (1, 120, 100, 0, 100, 0, 0))


if __name__ == "__main__":
    unittest.main()
