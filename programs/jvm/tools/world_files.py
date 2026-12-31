"""Reads the worlds that Minecraft 1.0 saves: level.dat and the region files."""
import gzip
import struct
import zlib
from pathlib import Path

GRASS, AIR = 2, 0


def tags(data):
    """The content of a compound of named values, as Python's own types."""
    at = 0

    def number(kind):
        nonlocal at
        value = struct.unpack_from(">" + kind, data, at)[0]
        at += struct.calcsize(kind)
        return value

    def piece(length):
        nonlocal at
        at += length
        return data[at - length:at]

    def value(kind):
        if kind <= 6:
            return number("bhiqfd"[kind - 1])
        if kind == 7:
            return piece(number("i"))
        if kind == 8:
            return piece(number("H")).decode("utf-8")
        if kind == 9:
            inner = number("b")
            return [value(inner) for _ in range(number("i"))]
        if kind != 10:
            raise ValueError(f"kind {kind} at {at}")
        found = {}
        while inner := number("b"):
            name = piece(number("H")).decode("utf-8")
            found[name] = value(inner)
        return found

    kind = number("b")
    piece(number("H"))
    return value(kind)


def level(world):
    """level.dat: the time, the player and so on."""
    return tags(gzip.decompress((Path(world) / "level.dat").read_bytes()))["Data"]


def chunks(world):
    for path in sorted((Path(world) / "region").glob("*.mcr")):
        data = path.read_bytes()
        for i in range(1024):
            at = int.from_bytes(data[4 * i:4 * i + 3], "big") * 4096
            if at:
                length = int.from_bytes(data[at:at + 4], "big")
                yield tags(zlib.decompress(data[at + 5:at + 4 + length]))["Level"]


def blocks(world):
    """{(x, y, z): number} of the nine chunks around the player."""
    x, _, z = level(world)["Player"]["Pos"]
    middle, found = (int(x // 16), int(z // 16)), {}
    for chunk in chunks(world):
        cx, cz = chunk["xPos"], chunk["zPos"]
        if abs(cx - middle[0]) <= 1 and abs(cz - middle[1]) <= 1:
            for i, number in enumerate(chunk["Blocks"]):
                found[cx * 16 + (i >> 11), i & 127, cz * 16 + (i >> 7 & 15)] = number
    return found


def waiting(world):
    """How many blocks wait for an update: fresh sand and gravel by the ten thousand, and saving searches them all for each chunk."""
    return sum(len(chunk.get("TileTicks", ())) for chunk in chunks(world))
