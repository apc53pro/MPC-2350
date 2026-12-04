"""Validate the region files and level.dat a profiling run left on its SD copy.

    python check_regions.py ROOT [ROOT ...]

For every region file: header offsets inside the file and not overlapping,
each record's length and compression, a full zlib/gzip decode, an NBT parse
of the whole tree, and Level.xPos/zPos matching the header entry. level.dat
must gunzip and parse. Exits 1 on any problem.
"""
import gzip, struct, sys, zlib
from pathlib import Path


def nbt_skip(d, at, t):
    if t == 1: return at + 1
    if t == 2: return at + 2
    if t in (3, 5): return at + 4
    if t in (4, 6): return at + 8
    if t == 7: return at + 4 + struct.unpack_from('>i', d, at)[0]
    if t == 8: return at + 2 + struct.unpack_from('>H', d, at)[0]
    if t == 9:
        et = d[at]; n = struct.unpack_from('>i', d, at + 1)[0]; at += 5
        for _ in range(n): at = nbt_skip(d, at, et)
        return at
    if t == 10:
        while True:
            tt = d[at]; at += 1
            if tt == 0: return at
            at += 2 + struct.unpack_from('>H', d, at)[0]; at = nbt_skip(d, at, tt)
    if t == 11: return at + 4 + 4 * struct.unpack_from('>i', d, at)[0]
    raise ValueError(f'tag type {t}')


def find(d, at, path):
    """Value offset of a named tag path inside the compound at `at`."""
    name, rest = path[0], path[1:]
    while True:
        t = d[at]; at += 1
        if t == 0: return None, None
        n = struct.unpack_from('>H', d, at)[0]; key = d[at + 2:at + 2 + n].decode(); at += 2 + n
        if key == name: return (find(d, at, rest) if rest else (t, at))
        at = nbt_skip(d, at, t)


def check_root(root):
    problems = []; chunks = 0
    for region in sorted(Path(root).rglob('region/*.mcr')):
        data = region.read_bytes()
        rx, rz = map(int, region.stem.split('.')[1:3])
        if len(data) < 8192 or len(data) % 4096: problems.append(f'{region}: size {len(data)}'); continue
        sectors = len(data) // 4096; used = {}
        for i in range(1024):
            loc = struct.unpack_from('>I', data, i * 4)[0]
            if not loc: continue
            off, cnt = loc >> 8, loc & 255
            if off < 2 or off + cnt > sectors: problems.append(f'{region}#{i}: sectors {off}+{cnt} of {sectors}'); continue
            for s in range(off, off + cnt):
                if s in used: problems.append(f'{region}#{i}: sector {s} shared with #{used[s]}')
                used[s] = i
            length, comp = struct.unpack_from('>IB', data, off * 4096)
            if length < 1 or length > cnt * 4096 - 4: problems.append(f'{region}#{i}: length {length}'); continue
            payload = data[off * 4096 + 5:off * 4096 + 4 + length]
            try:
                raw = zlib.decompress(payload) if comp == 2 else gzip.decompress(payload)
                assert raw[0] == 10
                at = 3 + struct.unpack_from('>H', raw, 1)[0]
                if nbt_skip(raw, at, 10) != len(raw): problems.append(f'{region}#{i}: trailing NBT bytes')
                tx, ax = find(raw, at, ['Level', 'xPos']); tz, az = find(raw, at, ['Level', 'zPos'])
                x, z = struct.unpack_from('>i', raw, ax)[0], struct.unpack_from('>i', raw, az)[0]
                if (x - rx * 32, z - rz * 32) != (i % 32, i // 32): problems.append(f'{region}#{i}: holds chunk {x},{z}')
                chunks += 1
            except Exception as e:
                problems.append(f'{region}#{i}: {type(e).__name__} {e}')
    for level in Path(root).rglob('level.dat'):
        try:
            raw = gzip.decompress(level.read_bytes()); nbt_skip(raw, 3 + struct.unpack_from('>H', raw, 1)[0], 10)
        except Exception as e: problems.append(f'{level}: {e}')
    return chunks, problems


if __name__ == '__main__':
    bad = 0
    for root in sys.argv[1:]:
        n, problems = check_root(root)
        print(f'{root}: {n} chunk records OK' if not problems else f'{root}: {len(problems)} problems')
        for p in problems[:20]: print('  ', p)
        bad += len(problems)
    sys.exit(1 if bad else 0)
