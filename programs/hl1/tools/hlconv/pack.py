"""Files that stay in flash with the program, read in place: src/core/assets.h finds them by name."""
import struct


def build_pack(files):
    """files: {name: bytes}. Names are sorted, so the board can search by halves."""
    names = sorted(n.lower().encode("latin-1") for n in files)
    by_name = {n.lower().encode("latin-1"): data for n, data in files.items()}
    text, places = bytearray(), {}
    for n in names:
        places[n] = len(text)
        text += n + b"\0"
    first = 8 + 12 * len(names)
    out = bytearray(b"HLPK" + struct.pack("<I", len(names)) + bytes(12 * len(names)) + text)
    for i, n in enumerate(names):
        out += bytes(-len(out) % 8)
        struct.pack_into("<3I", out, 8 + 12 * i, first + places[n], len(out), len(by_name[n]))
        out += by_name[n] + b"\0"              # text files end like strings
    return bytes(out + bytes(-len(out) % 8))
