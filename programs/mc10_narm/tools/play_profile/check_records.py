"""Check every record of every pass in a trace (mc10_play.py, g.trace)
against the wire format: the length its contents call for, points on the
screen, depth functions, effects. The GPU stops at the first wrong one.

    python check_records.py trace.bin [...]
"""
import collections, struct, sys
import numpy as np


def record(w):
    """What is wrong with these words, or None; and the kind of record."""
    head = w[0]; kind = head >> 24 & 3; two, textured, key, scissor, colors, depth = (head >> b & 1 for b in range(26, 32)); at = 1
    if scissor:
        x0, y0, x1, y1 = w[at] & 0xffff, w[at] >> 16, w[at + 1] & 0xffff, w[at + 1] >> 16; at += 2
        if x1 > 640 or y1 > 480: return 'scissor', None
    if textured: at += 1
    if key: at += 1
    n = (4 if two else 3) if kind == 0 else 2; p = w[at:at + n]; at += n
    if len(p) < n: return 'short', None
    for i, v in enumerate(p):
        if i > 1 and v & 0xc000c000: return 'spare bits of a point', None
        if (v & 0x3fff) > 16375 or (v >> 16 & 0x3fff) > 16375: return 'point', None
        if kind == 0 and ((v & 0x3fff) > 10240 or (v >> 16 & 0x3fff) > 7680): return 'point off the screen', None
    if (p[1] >> 14 & 3) == 3: return 'depth function', None
    effect = p[1] >> 31; mode = None
    if effect:
        if at >= len(w): return 'short', None
        mode = w[at] >> 29 & 3
        if w[at] >> 31 or (w[at] >> 24 & 31) > 16: return 'effects', None
        at += 1
    if (p[0] >> 15 & 1 or p[0] >> 30 & 1) and not depth: return 'depth without depth words', None
    if depth: at += 1 if kind else 3 if textured else n
    if colors:
        if kind: return 'corner colors of a 2D kind', None
        at += n
    if textured and kind == 0: at += 9
    if kind == 3 or (kind and textured): at = max(at, len(w))  # sprites: only the length of the reference
    return (f'{len(w)} words where {at} are due' if at != len(w) else None), (('triangle', 'rectangle', 'line', 'sprite')[kind], bool(textured), bool(colors), bool(depth), mode)


def check(path):
    raw = open(path, 'rb').read(); heap = np.zeros(1 << 23, np.uint8); at = passes = 0; kinds = collections.Counter(); bad = []; most = [0, 0]
    while at < len(raw):
        k, x, y = struct.unpack_from('<3I', raw, at); at += 12
        if k in (3, 0x10B): heap[x:x + y] = np.frombuffer(raw, np.uint8, y, at); at += y
        elif k == 5: at += 56
        elif k == 4:
            passes += 1; words = heap.view('<u4'); d = words[x >> 2:(x >> 2) + 8]; table = words[d[5] >> 2:(d[5] >> 2) + 600].reshape(300, 2); refs = []
            if d[0] != 0x3153504E or d[6] != 300: bad.append((passes, 'descriptor')); continue
            for a, n in table:
                if n: refs.append(words[a >> 2:(a >> 2) + n])
            unique = np.unique(np.concatenate(refs)) if refs else []; total = 0
            for r in unique:
                r = int(r); n = r >> 24; a = r & 0x7fffff; total += n * 4
                if r >> 29 or r & 0x800003 or not 3 <= n <= 26: bad.append((passes, 'reference', hex(r))); continue
                wrong, what = record([int(v) for v in words[a >> 2:(a >> 2) + n]]); kinds[what] += 1
                if wrong: bad.append((passes, wrong, [hex(int(v)) for v in words[a >> 2:(a >> 2) + n]]))
            most = [max(most[0], len(unique)), max(most[1], total)]
    return passes, kinds, bad, most


if __name__ == '__main__':
    failed = 0
    for path in sys.argv[1:]:
        passes, kinds, bad, most = check(path); failed += bool(bad)
        print(('FAIL ' if bad else 'PASS ') + path, passes, 'passes, most in one:', most[0], 'records,', most[1], 'bytes;', len(bad), 'wrong', bad[:3])
        for what, n in kinds.most_common(14): print('   ', n, what)
    sys.exit(bool(failed))
