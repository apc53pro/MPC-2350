"""Read the GPU's compact drawing records (GPU_CONTROL.md, section 6)."""
import struct
from fractions import Fraction

TRIANGLE, RECTANGLE, LINE, SPRITE = range(4)
COLOR, DEPTH_TEST, DEPTH_WRITE, KEYED = 1 << 14, 1 << 15, 1 << 30, 1 << 31


def reference(word):
    """A tile's entry: the record's address and its length in words."""
    assert not word & 0xE0800003 and 3 <= word >> 24 <= 25, hex(word)
    return word & 0x7FFFFF, word >> 24


def scaled(word):
    """The value of a scaled word, in units of its mantissa."""
    assert word & 15 <= 11
    return (word >> 4 if word < 1 << 31 else (word >> 4) - (1 << 28)) << (word & 15)


class Record:
    """One decoded record. Points are in 1/16 pixel; planes hold (value at the third point, step x, step y)."""

    def __init__(self, words):
        words = list(words)
        length, at = len(words), 0

        def take(count):
            nonlocal at
            at += count
            assert at <= length, 'record too short'
            return words[at - count:at]
        header, = take(1)
        self.kind, self.color, self.strip = header >> 24 & 3, header & 0xFFFFFF, header >> 26 & 1
        assert not header & 1 << 30, 'corner colors are not used by Minecraft'
        self.scissor = take(2) if header & 1 << 29 else None
        self.texture = self.key = None
        if header & 1 << 27:
            word, = take(1)
            self.texture = (word & 0x1FFFFF) * 4
            self.width, self.height = 1 << (word >> 21 & 15), 1 << (word >> 25 & 15)
            self.repeat = word >> 29 & 3
            self.pitch = self.width * 2
        if header & 1 << 28:
            word, = take(1)
            self.key, self.pitch = word & 0xFFFF, (word >> 16) * 4
        points = take(3 + self.strip if self.kind in (TRIANGLE, SPRITE) else 2)
        self.state = points[0] & (COLOR | DEPTH_TEST | DEPTH_WRITE | KEYED)
        self.function = points[1] >> 14 & 3
        self.points = [(p & 0x3FFF, p >> 16 & 0x3FFF) for p in points]
        self.depth = None
        plane = lambda: (lambda w: (w[0], scaled(w[1]), scaled(w[2])))(take(3))
        if header >> 31:
            assert self.kind == TRIANGLE and self.texture is not None
            self.depth = plane()
        self.q = self.u = self.v = None
        if self.kind == TRIANGLE and self.texture is not None:
            self.q, self.u, self.v = ((scaled(w[0]), scaled(w[1]), scaled(w[2])) for w in (take(3), take(3), take(3)))
        assert at == length, ('record too long', at, length)

    def triangles(self):
        return [self.points[:3]] + ([self.points[1:]] if self.strip else [])

    def box(self):
        """Pixels [x0, x1) x [y0, y1) that can be covered."""
        points = self.points[1:] if self.kind == SPRITE else self.points
        xs, ys = zip(*points)
        if self.kind == TRIANGLE:
            return (min(xs) + 7) >> 4, (min(ys) + 7) >> 4, min(640, (max(xs) + 8) >> 4), min(480, (max(ys) + 8) >> 4)
        return min(xs) >> 4, min(ys) >> 4, min(640, max(xs) >> 4), min(480, max(ys) >> 4)

    def covers(self, x, y):
        """Whether the center of the pixel is inside; the borders of triangles count as inside."""
        if self.kind != TRIANGLE:
            x0, y0, x1, y1 = self.box()
            return x0 <= x < x1 and y0 <= y < y1
        px, py = x * 16 + 8, y * 16 + 8
        for t in self.triangles():
            sides = [(bx - ax) * (py - ay) - (by - ay) * (px - ax) for (ax, ay), (bx, by) in zip(t, t[1:] + t[:1])]
            if min(sides) >= 0 or max(sides) <= 0:
                return True
        return False

    def plane(self, name, x, y):
        """The attribute at a pixel center: depth in D24 codes, others in mantissa units."""
        value, dx, dy = getattr(self, name)
        ax, ay = self.points[2]
        step = Fraction((x * 16 + 8 - ax) * dx + (y * 16 + 8 - ay) * dy, 16)
        return Fraction(value, 256) + step / 4096 if name == 'depth' else value + step

    def texel(self, x, y):
        """Unwrapped texture coordinates of a pixel."""
        if self.kind == SPRITE:
            (sx, sy), (x0, y0) = self.points[:2]
            return (sx - x0) // 16 + x, (sy - y0) // 16 + y
        q = self.plane('q', x, y)
        return self.plane('u', x, y) * 1024 / q, self.plane('v', x, y) * 1024 / q


def records_of(memory, address):
    """The pass at an address: its 8 words, the references of each tile and the decoded records."""
    head = struct.unpack_from('<8I', memory, address)
    assert head[0] == 0x3153504E and head[6:] == (300, 0), head
    bins, records = [], {}
    for tile in range(300):
        at, count = struct.unpack_from('<2I', memory, head[5] + tile * 8)
        assert (at == 0) == (count == 0)
        bins.append(struct.unpack_from(f'<{count}I', memory, at))
        for word in bins[-1]:
            if word not in records:
                start, length = reference(word)
                records[word] = Record(struct.unpack_from(f'<{length}I', memory, start))
    return head, bins, records
