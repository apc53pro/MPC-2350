"""Sounds for the board: 4 bits a sample (IMA ADPCM), 11 kHz at most. src/engine/sound.c plays them.

A block is 132 bytes: the value before it (int16), the step index, a zero, then 256 samples, low half of a byte first.
sounds.tab: magic, count, card id, then for each sound, sorted by name: name place, first block, samples, loop start or
-1, rate and 1 if its blocks are on the card; then the names.
sentences.tab: magic, count, places of the sentences; each is name place, words, then 8 bytes a word; then the names.
"""
import struct
import zlib
from functools import lru_cache

import numpy as np

BLOCK, SAMPLES, RATE = 132, 256, 11025
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
         130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166,
         1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845,
         8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
MOVES = [-1, -1, -1, -1, 2, 4, 6, 8]


def read_wav(data):
    """(16-bit samples, rate, loop start or -1)"""
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV")
    at, form, samples, loop = 12, None, None, -1
    while at + 8 <= len(data):
        kind, size = struct.unpack_from("<4sI", data, at)
        body = data[at + 8:at + 8 + size]
        if kind == b"fmt ":
            form = struct.unpack_from("<HHIIHH", body)
        elif kind == b"data" and form:
            if form[0] != 1 or form[5] not in (8, 16):
                raise ValueError("not plain samples")
            raw = (np.frombuffer(body, "u1").astype(int) - 128) * 256 if form[5] == 8 else \
                np.frombuffer(body[:len(body) & ~1], "<i2").astype(int)
            samples = raw[:len(raw) // form[1] * form[1]].reshape(-1, form[1]).mean(axis=1)
        elif kind == b"cue " and len(body) >= 28 and struct.unpack_from("<I", body)[0]:
            loop, = struct.unpack_from("<I", body, 24)
        at += 8 + size + size % 2
    if samples is None or not len(samples):
        raise ValueError("no samples")
    return samples, form[2], loop if loop < len(samples) else -1


def slower(samples, rate, loop):
    """At most RATE samples a second: a low-pass filter, then every step-th sample."""
    if rate <= RATE:
        return samples, rate, loop
    step = rate / RATE
    n = np.arange(-24, 25)
    kernel = np.sinc(n / step) * np.hamming(len(n))
    smooth = np.convolve(np.pad(samples, 24, mode="edge"), kernel / kernel.sum(), "valid")
    at = np.arange(int(len(samples) / step)) * step
    return np.interp(at, np.arange(len(smooth)), smooth), RATE, int(loop / step) if loop >= 0 else -1


def pack(samples):
    """IMA ADPCM in blocks that can each be read alone."""
    values = np.clip(np.round(samples), -32768, 32767).astype(int).tolist()
    values += [values[-1]] * (-len(values) % SAMPLES)
    # Begin with a step that fits, or a sudden sound loses its attack.
    jump = sum(abs(a - b) for a, b in zip(values, values[1:16])) / 15
    out, index = bytearray(), min(range(89), key=lambda i: abs(STEPS[i] - jump))
    for start in range(0, len(values), SAMPLES):
        value = values[start]
        out += struct.pack("<hBB", value, index, 0)
        half = None
        for target in values[start:start + SAMPLES]:
            step, code = STEPS[index], 0
            rest = target - value
            if rest < 0:
                code, rest = 8, -rest
            change = step >> 3
            for bit, part in ((4, step), (2, step >> 1), (1, step >> 2)):
                if rest >= part:
                    code |= bit
                    rest -= part
                    change += part
            value = max(-32768, min(32767, value - change if code & 8 else value + change))
            index = max(0, min(88, index + MOVES[code & 7]))
            if half is None:
                half = code
            else:
                out.append(half | code << 4)
                half = None
    return bytes(out)


@lru_cache(maxsize=None)
def convert_sound(path):
    samples, rate, loop = slower(*read_wav(path.read_bytes()))
    return pack(samples), len(samples), rate, loop


AT_ONCE = ("weapons/", "player/", "items/", "common/", "buttons/", "debris/")


def build_sounds(folder, direct, words, sentences, budget):
    """(sounds.tab, blocks for flash, blocks for the card, sentences.tab, unreadable names).

    Flash takes `budget` bytes: sounds that answer the player at once first, then loops and other sounds named by the game,
    then words, each group short ones first."""
    sounds, bad = {}, []
    for name in sorted(direct | words):
        try:
            sounds[name] = convert_sound(folder / name)
        except (ValueError, struct.error, OSError):
            bad.append(name)
    order = sorted(sounds, key=lambda n: (0 if n in direct and n.startswith(AT_ONCE) else 1 if n in direct or sounds[n][3] >= 0 else 2, len(sounds[n][0])))
    flash, card, places = bytearray(), bytearray(), {}
    for name in order:
        to_card = len(flash) + len(sounds[name][0]) > budget
        part = card if to_card else flash
        places[name] = len(part) // BLOCK, to_card
        part += sounds[name][0]
    names = sorted(sounds)
    number = {n: i for i, n in enumerate(names)}
    text, at = bytearray(), 12 + 20 * len(names)
    table = bytearray(struct.pack("<4sII", b"HLSN", len(names), zlib.crc32(card)))
    for n in names:
        _, count, rate, loop = sounds[n]
        table += struct.pack("<3IiHH", at + len(text), places[n][0], count, loop, rate, places[n][1])
        text += n.encode("latin-1") + b"\0"

    head, body, text2 = bytearray(struct.pack("<4sI", b"HLSE", len(sentences))), bytearray(), bytearray()
    first = 8 + 4 * len(sentences)
    lists = [[(number[f], s) for f, s in spoken if f in number] for _, spoken in sentences]
    names_at = first + sum(8 + 8 * len(spoken) for spoken in lists)
    for (name, _), spoken in zip(sentences, lists):
        head += struct.pack("<I", first + len(body))
        body += struct.pack("<II", names_at + len(text2), len(spoken))
        text2 += name.encode("latin-1") + b"\0"
        for file, s in spoken:
            limit = lambda k, default: min(255, s.get(k, default))
            body += struct.pack("<H6B", file, limit("p", 100), limit("v", 100), min(100, limit("s", 0)), min(100, limit("e", 100)),
                                min(90, limit("t", 0)), 0)
    return bytes(table + text), bytes(flash), struct.pack("<4sI", b"HLSP", zlib.crc32(card)) + bytes(BLOCK - 8) + bytes(card), \
        bytes(head + body + text2), bad
