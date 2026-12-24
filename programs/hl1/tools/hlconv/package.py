"""The .hlp container: a header, a section table, then 4-byte aligned sections."""
import os
import struct
from pathlib import Path

from .bsp import FormatError

MAGIC, VERSION = b"HLP1", 1
HEADER, ENTRY = struct.Struct("<4sIII"), struct.Struct("<IIII")


def write_package(path, sections):
    """sections: {id: (record count, bytes)}. The final name appears only when complete."""
    path = Path(path)
    at = HEADER.size + ENTRY.size * len(sections)
    table, body = [], []
    for ident, (count, data) in sections.items():
        table.append(ENTRY.pack(ident, at, len(data), count))
        body.append(data + b"\0" * (-len(data) % 4))
        at += len(body[-1])
    temp = path.with_name(path.name + ".tmp")
    try:
        temp.write_bytes(b"".join([HEADER.pack(MAGIC, VERSION, len(sections), at), *table, *body]))
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


def read_package(path):
    data = Path(path).read_bytes()
    if len(data) < HEADER.size:
        raise FormatError(f"{path}: too short")
    magic, version, count, size = HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION or size != len(data) or HEADER.size + ENTRY.size * count > size:
        raise FormatError(f"{path}: damaged or not a version {VERSION} package")
    sections = {}
    for i in range(count):
        ident, offset, length, records = ENTRY.unpack_from(data, HEADER.size + ENTRY.size * i)
        if offset % 4 or offset + length > size:
            raise FormatError(f"{path}: section {ident} is damaged")
        sections[ident] = (records, data[offset:offset + length])
    return sections
