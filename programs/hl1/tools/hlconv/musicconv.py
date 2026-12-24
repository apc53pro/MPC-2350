"""The game's music for the card: 22,050 Hz, two sides, 4 bits a sample. src/sound/sound.c plays it. Needs ffmpeg."""
import struct
import subprocess

# The numbers are those of the tracks on the game's CD, which the maps name.
TRACKS = dict(enumerate((
    "Half-Life01", "Prospero01", "Half-Life12", "Half-Life07", "Half-Life10", "Suspense01", "Suspense03", "Half-Life09",
    "Half-Life02", "Half-Life13", "Half-Life04", "Half-Life15", "Half-Life14", "Half-Life16", "Suspense02", "Half-Life03",
    "Half-Life08", "Prospero02", "Half-Life05", "Prospero04", "Half-Life11", "Half-Life06", "Prospero03", "Half-Life17",
    "Prospero05", "Suspense05", "Suspense07"), 2))
BLOCK = 1024


def convert_track(path):
    """The blocks of an IMA ADPCM WAV file, without its head."""
    data = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-map", "0:a:0", "-ar", "22050", "-ac", "2", "-c:a", "adpcm_ima_wav",
                           "-block_size", str(BLOCK), "-f", "wav", "-"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, check=True).stdout
    at, channels, align = 12, 0, 0
    while at + 8 <= len(data):
        kind, size = struct.unpack_from("<4sI", data, at)
        if kind == b"fmt ":
            channels, align = struct.unpack_from("<H", data, at + 10)[0], struct.unpack_from("<H", data, at + 20)[0]
        if kind == b"data":
            if (channels, align) != (2, BLOCK):
                raise ValueError(f"{path.name}: unexpected blocks")
            body = data[at + 8:]                # written to a pipe, so the size is not filled in
            return body[:len(body) // BLOCK * BLOCK]
        at += 8 + size + size % 2
    raise ValueError(f"{path.name}: no samples")
