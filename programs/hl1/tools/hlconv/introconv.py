"""Valve's film before the menu, for the card: Cinepak, as the game's first releases had it. src/intro.c plays it. Needs ffmpeg."""
import struct
import subprocess

CROP = 336, 256, 152, 112       # width, height, left and top of what is not black in its 640x480
RATE = 15


def convert_film(path):
    """A head of 16 bytes, then the frames; each starts with its own size."""
    wide, high, x, y = CROP
    data = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-an", "-vf", f"crop={wide}:{high}:{x}:{y}", "-r", str(RATE),
                           "-c:v", "cinepak", "-q:v", "1", "-f", "rawvideo", "-"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, check=True).stdout
    at = frames = 0
    while at < len(data):
        size = int.from_bytes(data[at + 1:at + 4], "big")
        if size < 10 or at + size > len(data) or struct.unpack_from(">2H", data, at + 4) != (wide, high):
            raise ValueError(f"{path.name}: unexpected frame {frames}")
        at, frames = at + size, frames + 1
    return struct.pack("<4s4HI", b"HLV1", wide, high, RATE, frames, len(data)) + data
