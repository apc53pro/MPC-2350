"""Packed data for tests/unit/test_zip.c, made and checked by Python's zlib.

case-N.txt says: raw (1) or wrapped (0). case-N.in is packed, case-N.out is what must come out. The C test may leave back-N.z, its own packing of case-N.out."""
import random
import zlib


def samples():
    r = random.Random(1)
    text = " ".join(r.choice(["the", "class", "java", "a", "swap", "page", "MPC-2350", "\n"]) for _ in range(40000)).encode()
    far = r.randbytes(32768)
    return [b"", b"a", bytes(200_000), text[:200_000], r.randbytes(70_000), far + far[:500] + far, bytes(r.choice(b"ab") for _ in range(30_000)), blocks(r)]


def blocks(r):
    """Like a chunk of the game: layers of a few kinds, columns that end at different heights, half bytes of light."""
    tops = [60 + int(3 * r.random()) + (i // 16) % 5 for i in range(256)]
    kinds = b"".join(bytes(7 if y < 1 + r.random() * 3 else 1 + (r.random() < .01) * 13 if y < t - 4 else 3 if y < t else 2 if y == t else 0 for y in range(128)) for t in tops)
    light = b"".join(bytes(0 if y < t // 2 else 0xff if y > t // 2 else 0xf0 for y in range(64)) for t in tops)
    return kinds + bytes(16384) + light + bytes(16384)


def before(folder):
    n = 0
    for data in samples():
        for level in (0, 1, 6, 9):
            for raw in (0, 1):
                z = zlib.compressobj(level, zlib.DEFLATED, -15 if raw else 15, 9 if level != 1 else 1, zlib.Z_FIXED if n % 5 == 4 else zlib.Z_DEFAULT_STRATEGY)
                packed = z.compress(data[:len(data) // 2]) + (z.flush(zlib.Z_SYNC_FLUSH) if n % 3 == 0 else b"") + z.compress(data[len(data) // 2:]) + z.flush()
                (folder / f"case-{n}.txt").write_text(str(raw))
                (folder / f"case-{n}.in").write_bytes(packed)
                (folder / f"case-{n}.out").write_bytes(data)
                n += 1


def after(folder):
    for path in sorted(folder.glob("back-*.z")):
        number = path.stem.split("-")[1]
        raw = (folder / f"case-{number}.txt").read_text() == "1"
        want = (folder / f"case-{number}.out").read_bytes()
        z = zlib.decompressobj(-15 if raw else 15)
        try:
            got = z.decompress(path.read_bytes())
        except zlib.error as error:
            return f"{path.name}: {error}"
        if got != want or not z.eof or z.unused_data:
            return f"{path.name}: {len(got)} bytes, wanted {len(want)}; ended: {z.eof}, {len(z.unused_data)} bytes behind it"
        level, way = (0, 1, 6, 9)[int(number) // 2 % 7 % 4], int(number) // 2 % 4
        if level and way in (0, 2):                 # the other ways flush now and then
            z = zlib.compressobj(level, zlib.DEFLATED, -15 if raw else 15)
            real, ours = len(z.compress(want) + z.flush()), path.stat().st_size
            if ours > real * 1.12 + 20:         # newer Pythons have zlib-ng, which is up to 8 % better than the zlib in Java 8
                return f"{path.name}: {ours} bytes at level {level}, zlib needs {real}"
        if len(want) > 100_000 and want.count(want[:1]) == len(want) and path.stat().st_size > len(want) // 50 and path.stat().st_size < len(want):
            return f"{path.name}: {path.stat().st_size} bytes for {len(want)} equal ones"
    return None
