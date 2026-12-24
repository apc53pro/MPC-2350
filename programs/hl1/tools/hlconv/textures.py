"""Map textures: WAD lookup, mip selection and RGB565 palettes."""
import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from .bsp import FormatError

MIP_LEVELS = 4
GAME_WADS = ("halflife.wad", "liquids.wad", "xeno.wad", "decals.wad")


@dataclass
class Texture:
    name: str
    width: int            # of the original, before mips are dropped
    height: int
    first_mip: int
    mips: list
    palette: np.ndarray   # 256 RGB565 values


def rgb565(rgb):
    c = np.asarray(rgb, dtype=np.uint16)
    return ((c[..., 0] >> 3) << 11 | (c[..., 1] >> 2) << 5 | c[..., 2] >> 3).astype("<u2")


def _name(raw):
    return raw.split(b"\0")[0].decode("latin-1")


class WadSet:
    """Textures of several WADs. The first WAD that has a name wins."""

    def __init__(self, paths):
        self._textures = {}
        for path in paths:
            data = Path(path).read_bytes()
            if len(data) < 12 or data[:4] != b"WAD3":
                raise FormatError(f"{path}: not a WAD3 file")
            count, table = struct.unpack_from("<ii", data, 4)
            if count < 0 or table < 12 or table + 32 * count > len(data):
                raise FormatError(f"{path}: damaged directory")
            for i in range(count):
                offset, size, _, kind, packed, _, name = struct.unpack_from("<iiibbh16s", data, table + 32 * i)
                if kind == 0x43 and not packed:
                    if offset < 0 or size < 0 or offset + size > len(data):
                        raise FormatError(f"{path}: {_name(name)} runs past the end of the file")
                    self._textures.setdefault(_name(name).lower(), data[offset:offset + size])

    @classmethod
    def for_game(cls, valve):
        return cls([Path(valve) / name for name in GAME_WADS])

    def find(self, name):
        return self._textures.get(name.lower())


def _decode(name, raw, first_mip, where):
    try:
        width, height, *offsets = struct.unpack_from("<6I", raw, 16)
        if not (0 < width <= 1024 and 0 < height <= 1024) or width % 16 or height % 16:
            raise FormatError(f"{where}: texture {name} has size {width}x{height}")
        mips = []
        for level in range(first_mip, MIP_LEVELS):
            size = (width >> level) * (height >> level)
            mips.append(raw[offsets[level]:offsets[level] + size])
            if len(mips[-1]) != size:
                raise FormatError(f"{where}: texture {name} is cut short")
        at = offsets[3] + (width >> 3) * (height >> 3)
        count, = struct.unpack_from("<H", raw, at)
    except struct.error:
        raise FormatError(f"{where}: texture {name} is cut short") from None
    colors = np.frombuffer(raw[at + 2:at + 2 + 3 * min(count, 256)], np.uint8)
    if len(colors) != 3 * min(count, 256):
        raise FormatError(f"{where}: texture {name} has a short palette")
    palette = np.zeros((256, 3), np.uint8)
    palette[:len(colors) // 3] = colors.reshape(-1, 3)
    return Texture(name, width, height, first_mip, mips, rgb565(palette))


def _gray(name, first_mip):
    mips = [bytes((16 >> level) ** 2) for level in range(first_mip, MIP_LEVELS)]
    return Texture(name, 16, 16, first_mip, mips, rgb565(np.full((256, 3), 128)))


def load_textures(bsp, wads, first_mip=1):
    """All textures in BSP order, and a warning for each one not found."""
    raw, textures, warnings = bsp.textures, [], []
    count, = struct.unpack_from("<i", raw) if len(raw) >= 4 else (0,)
    if count < 0 or 4 + 4 * count > len(raw):
        raise FormatError(f"{bsp.name}: damaged texture list")
    for offset in struct.unpack_from(f"<{count}i", raw, 4) if count else ():
        if offset < 0:                       # the map compiler dropped this entry
            textures.append(_gray("", first_mip))
            continue
        if offset + 40 > len(raw):
            raise FormatError(f"{bsp.name}: damaged texture list")
        name = _name(raw[offset:offset + 16])
        embedded = struct.unpack_from("<I", raw, offset + 24)[0] != 0
        source = raw[offset:] if embedded else wads.find(name)
        if source is None:
            warnings.append(f"{bsp.name}: texture {name} not found")
            textures.append(_gray(name, first_mip))
        else:
            textures.append(_decode(name, source, first_mip, bsp.name))
    return textures, warnings
