"""How much memory a map's models, sprites and sounds need after conversion."""
import re
import struct
from dataclasses import dataclass, field
from functools import lru_cache
from pathlib import Path

from .sdkscan import ALWAYS, Needs

STREAM_SECONDS = 2.0
STREAM_BYTES = 4 * 32 * 1024         # buffers shared by all streamed sounds


@dataclass
class Assets:
    model_bytes: int = 0             # includes anim_bytes
    anim_bytes: int = 0
    sprite_bytes: int = 0
    sound_bytes: int = 0
    streamed: set = field(default_factory=set)
    missing: set = field(default_factory=set)     # absent or unreadable


def _mdl_part(data):
    """(converted size, animation bytes) of one .mdl file."""
    if data[:4] == b"IDSQ":
        return len(data), len(data)
    if data[:4] != b"IDST" or len(data) < 244:
        raise ValueError("not a model")
    header = struct.unpack_from("<18i", data, 140)
    sequences, seq_at, textures, tex_at = header[6], header[7], header[10], header[11]
    size = len(data)
    for i in range(textures):
        width, height = struct.unpack_from("<2i", data, tex_at + 80 * i + 68)
        size -= width * height - (width // 2) * (height // 2)
    # Animations of group 0 fill one range, ending where the next table starts.
    starts = [struct.unpack_from("<i", data, seq_at + 176 * i + 124)[0] for i in range(sequences)
              if struct.unpack_from("<i", data, seq_at + 176 * i + 156)[0] == 0]
    if not starts:
        return size, 0
    tables = [header[i] for i in (1, 3, 5, 7, 9, 11, 12, 15, 17)] + [len(data)]
    return size, min(t for t in tables if t > max(starts)) - min(starts)


@lru_cache(maxsize=None)
def _model(path):
    size, anim = _mdl_part(path.read_bytes())
    extras = [path.with_name(path.stem + "t.mdl")] if size and _texture_count(path) == 0 else []
    extras += sorted(p for p in path.parent.glob(path.stem + "[0-9][0-9].mdl"))
    for extra in extras:
        if extra.is_file():
            data = extra.read_bytes()
            more = (len(data), len(data)) if extra.stem != path.stem + "t" else _mdl_part(data)
            size, anim = size + more[0], anim + more[1]
    return size, anim


def _texture_count(path):
    return struct.unpack_from("<i", path.read_bytes(), 180)[0]


@lru_cache(maxsize=None)
def _wav(path):
    """(16-bit PCM bytes, seconds)"""
    data = path.read_bytes()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV")
    at, form = 12, None
    while at + 8 <= len(data):
        kind, size = struct.unpack_from("<4sI", data, at)
        if kind == b"fmt ":
            form = struct.unpack_from("<HHIIHH", data, at + 8)
        elif kind == b"data" and form:
            frames = min(size, len(data) - at - 8) // form[4]
            return frames * form[1] * 2, frames / form[2]
        at += 8 + size + size % 2
    raise ValueError("no samples")


def map_files(bsp, needs):
    """The models, sprites and sounds a map can use."""
    wanted = Needs(set(needs[ALWAYS].models), set(needs[ALWAYS].sounds))
    for entity in bsp.entities:
        spawned = (entity.get("monstertype", ""), "spawnobject:" + entity.get("spawnobject", "").strip())
        for key in (entity.get("classname", ""), *spawned):
            if key in needs:
                wanted.models |= needs[key].models
                wanted.sounds |= needs[key].sounds
        for value in entity.values():
            if re.fullmatch(r"[^\"]+\.(mdl|spr|wav)", value, re.I):
                wanted.add_file(value)
    return wanted


def map_assets(bsp, needs, valve):
    wanted = map_files(bsp, needs)
    result = Assets()
    for name in sorted(wanted.models | wanted.sounds):
        path = Path(valve) / name
        try:
            if ".." in path.parts:
                raise ValueError("outside the install")
            if name.endswith(".mdl"):
                size, anim = _model(path)
                result.model_bytes += size
                result.anim_bytes += anim
            elif name.endswith(".spr"):
                result.sprite_bytes += path.stat().st_size
            else:
                size, seconds = _wav(path)
                if seconds > STREAM_SECONDS:
                    result.streamed.add(name)
                else:
                    result.sound_bytes += size
        except (OSError, ValueError, struct.error, ZeroDivisionError):
            result.missing.add(name)
    if result.streamed:
        result.sound_bytes += STREAM_BYTES
    return result
