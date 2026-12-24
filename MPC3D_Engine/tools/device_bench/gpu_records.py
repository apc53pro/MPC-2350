"""The Nano GPU's compact draw records (protocol 0.4), as far as the trace tools
need them. Format: Nano-20K-GPU/docs/hardware/compact-records.md."""

TRIANGLE, RECTANGLE, LINE, SPRITE = range(4)
STRIP, TEXTURED, KEY, SCISSOR = 1 << 26, 1 << 27, 1 << 28, 1 << 29
UPLOADS = (3, 0x10B)            # WRITE_HEAP, WRITE_HEAP_DURING_PASS


def reference(word):
    """(record address, length in words) of a tile-list entry."""
    return word & 0x7FFFFF, word >> 24 & 31


def kind(header):
    return header >> 24 & 3


def texture_word(header):
    """Index of the texture word in a textured record."""
    return 3 if header & SCISSOR else 1


def texture(word):
    """(base address, width, height) of a texture word."""
    return (word & 0x1FFFFF) * 4, 1 << (word >> 21 & 15), 1 << (word >> 25 & 15)
