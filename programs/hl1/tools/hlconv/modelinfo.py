"""The part of a studio model the game code reads: sequences, their events, controllers, body parts and hit boxes.

The result is again a studio header with tables, at new offsets, so the game code reads it unchanged.
Bones, meshes, textures and animation are left out and their counts are zero.
"""
import struct

from .bsp import FormatError

HEADER, SEQUENCE, EVENT = 244, 176, 76
# Header field offsets: count, index, bytes per entry.
CONTROLLERS, BOXES, SEQUENCES, PARTS, ATTACHMENTS = (148, 152, 24), (156, 160, 32), (164, 168, SEQUENCE), (204, 208, 76), (212, 216, 88)
TRANSITIONS = (236, 240)
EVENTS, PIVOTS, ANIMATION = (48, 52), (60, 64), 124      # in a sequence


def model_info(data):
    if len(data) < HEADER or data[:4] != b"IDST" or struct.unpack_from("<i", data, 4)[0] != 10:
        raise FormatError("not a studio model")
    out = bytearray(data[:HEADER])
    out[140:HEADER] = bytes(HEADER - 140)

    def take(at, size):
        if at < 0 or size < 0 or at + size > len(data):
            raise FormatError("a table lies outside the file")
        return data[at:at + size]

    def add(chunk):
        out.extend(bytes(-len(out) % 4))
        at = len(out)
        out.extend(chunk)
        return at

    for count_at, index_at, size in (CONTROLLERS, BOXES, PARTS, ATTACHMENTS):
        count, index = (struct.unpack_from("<i", data, a)[0] for a in (count_at, index_at))
        struct.pack_into("<i", out, count_at, count)
        struct.pack_into("<i", out, index_at, add(take(index, count * size)) if count else 0)
    count, index = (struct.unpack_from("<i", data, a)[0] for a in SEQUENCES[:2])
    first = add(take(index, count * SEQUENCE))
    struct.pack_into("<2i", out, SEQUENCES[0], count, first)
    for i in range(count):
        at = first + i * SEQUENCE
        events, where = struct.unpack_from("<2i", out, at + EVENTS[0])
        struct.pack_into("<i", out, at + EVENTS[1], add(take(where, events * EVENT)) if events else 0)
        struct.pack_into("<2i", out, at + PIVOTS[0], 0, 0)
        struct.pack_into("<i", out, at + ANIMATION, 0)
    nodes, index = struct.unpack_from("<2i", data, TRANSITIONS[0])
    struct.pack_into("<2i", out, TRANSITIONS[0], nodes, add(take(index, nodes * nodes)) if nodes else 0)
    out.extend(bytes(-len(out) % 4))
    struct.pack_into("<i", out, 72, len(out))
    return bytes(out)


def convert_models(valve, out):
    """Writes OUT/<name>.hls for each model with sequences. Returns (files, bytes, warnings)."""
    out.mkdir(parents=True, exist_ok=True)
    files, total, warnings = 0, 0, []
    for source in sorted((valve / "models").glob("*.mdl")):
        data = source.read_bytes()
        if data[:4] != b"IDST" or struct.unpack_from("<i", data, SEQUENCES[0])[0] == 0:
            continue                    # texture and sequence companions
        try:
            info = model_info(data)
        except FormatError as error:
            warnings.append(f"{source.name}: {error}")
            continue
        (out / f"{source.stem.lower()}.hls").write_bytes(info)
        files, total = files + 1, total + len(info)
    return files, total, warnings
