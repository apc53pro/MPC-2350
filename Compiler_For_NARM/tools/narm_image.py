#!/usr/bin/env python3
"""Read, load and build NARM format 2 images (MPC-2350_Firmware/native_image.h).

Library use:
    image = NarmImage(path.read_bytes())       # parse and check the CRC
    loaded = load_unicorn(uc, image, text=..., data=...)

Command line:
    narm_image.py inspect program.narm
    narm_image.py build manifest.json -o program.narm   (for GCC-built programs)
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import zlib
from dataclasses import dataclass, field
from pathlib import Path


HEADER_BYTES = 0x64
FORMAT_MAJOR = 2
FORMAT_MINOR = 0
MACHINE_ARMV8M_MAIN_THUMB2 = 0x00080001
CRC_OFFSET = 0x48
SECTION_BYTES = 16
RELOCATION_BYTES = 12
IMPORT_BYTES = 8

CODE_FLASH = 1
CODE_PSRAM = 2
CODE_SRAM = 3
CODE_SRAM_PREFER = 4
RODATA = 5
DATA = 6
FAST_DATA = 7
SECTION_NAMES = {
    CODE_FLASH: "code_flash", CODE_PSRAM: "code_psram", CODE_SRAM: "code_sram",
    CODE_SRAM_PREFER: "code_sram_prefer", RODATA: "rodata", DATA: "data", FAST_DATA: "fast_data",
}
CODE_SECTIONS = (CODE_FLASH, CODE_PSRAM, CODE_SRAM, CODE_SRAM_PREFER)
SECTION_FLAG_PREFER = 1

RELOC_ADDRESS = 1
RELOC_THUMB_FUNC = 2

FLAGS = {
    "position_independent": 1 << 0,
    "uses_fpu": 1 << 1,
    "cooperative_safepoints": 1 << 2,
    "has_crc32": 1 << 3,
    "trusted_privileged": 1 << 4,
    "background_default": 1 << 5,
}
REQUIRED_FLAGS = {"position_independent", "cooperative_safepoints", "has_crc32", "trusted_privileged"}


class ImageError(Exception):
    pass


def align_up(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def crc_of(image: bytes) -> int:
    copy = bytearray(image)
    copy[CRC_OFFSET:CRC_OFFSET + 4] = b"\0\0\0\0"
    return zlib.crc32(copy) & 0xFFFFFFFF


@dataclass
class Section:
    type: int
    flags: int
    file_offset: int
    file_bytes: int
    memory_bytes: int
    contents: bytes

    @property
    def name(self) -> str:
        return SECTION_NAMES[self.type]


@dataclass
class Relocation:
    patch_offset: int
    target_addend: int
    patch_section: int
    target_section: int
    kind: int


class NarmImage:
    """A parsed format 2 image. Missing sections read as empty."""

    def __init__(self, raw: bytes, check_crc: bool = True):
        if len(raw) < HEADER_BYTES or raw[:4] != b"NARM":
            raise ImageError("not a NARM image")
        u32 = lambda o: struct.unpack_from("<I", raw, o)[0]
        self.raw = raw
        self.header_bytes, self.format_major, self.format_minor = struct.unpack_from("<HBB", raw, 4)
        if (self.format_major, self.format_minor) != (FORMAT_MAJOR, FORMAT_MINOR) or \
                self.header_bytes != HEADER_BYTES:
            raise ImageError(f"NARM format {self.format_major}.{self.format_minor}; "
                             f"this tool reads {FORMAT_MAJOR}.{FORMAT_MINOR} (recompile the program)")
        self.machine = u32(0x0C)
        self.flags = u32(0x10)
        self.file_bytes = u32(0x14)
        self.entry_offset = u32(0x18)
        self.stack_bytes = u32(0x1C)
        self.heap_bytes = u32(0x20)
        self.api_major, self.api_minor = struct.unpack_from("<HH", raw, 0x3C)
        self.capabilities_low = u32(0x40)
        self.capabilities_high = u32(0x44)
        self.crc32 = u32(CRC_OFFSET)
        name_offset, name_bytes = u32(0x4C), u32(0x50)
        self.name = raw[name_offset:name_offset + name_bytes].decode("utf-8")
        self.build_id = raw[0x54:0x64]
        if self.file_bytes != len(raw):
            raise ImageError(f"file_bytes {self.file_bytes} != {len(raw)}")
        if check_crc and crc_of(raw) != self.crc32:
            raise ImageError("CRC mismatch")

        self.sections: dict[int, Section] = {}
        table, count = u32(0x24), u32(0x28)
        for i in range(count):
            kind, flags, zero, offset, file_bytes, memory_bytes = struct.unpack_from(
                "<BBHIII", raw, table + i * SECTION_BYTES)
            if kind not in SECTION_NAMES or kind in self.sections or zero:
                raise ImageError(f"bad section entry {i}")
            self.sections[kind] = Section(kind, flags, offset, file_bytes, memory_bytes,
                                          bytes(raw[offset:offset + file_bytes]))
        if CODE_FLASH not in self.sections:
            raise ImageError("no flash code section")

        reloc_offset, reloc_count = u32(0x2C), u32(0x30)
        self.relocations = []
        for i in range(reloc_count):
            patch, addend, patch_section, target_section, kind, zero = struct.unpack_from(
                "<IIBBBB", raw, reloc_offset + i * RELOCATION_BYTES)
            self.relocations.append(Relocation(patch, addend, patch_section, target_section, kind))
        import_offset, import_count = u32(0x34), u32(0x38)
        self.imports = [struct.unpack_from("<IH", raw, import_offset + i * IMPORT_BYTES)
                        for i in range(import_count)]

    def section(self, kind: int) -> Section:
        return self.sections.get(kind) or Section(kind, 0, 0, 0, 0, b"")

    def size(self, kind: int) -> int:
        return self.section(kind).memory_bytes

    @property
    def fast_data_prefer(self) -> bool:
        return bool(self.section(FAST_DATA).flags & SECTION_FLAG_PREFER)

    @property
    def heap_offset(self) -> int:
        """Offset of the heap in the data block: after data and bss."""
        return align_up(self.size(DATA), 8)

    @property
    def data_block_bytes(self) -> int:
        return self.heap_offset + self.heap_bytes


@dataclass
class Placement:
    """Runtime address of every section, as the firmware loader would choose."""
    base: dict = field(default_factory=dict)

    def __getitem__(self, kind: int) -> int:
        return self.base[kind]


def place(image: NarmImage, text: int, data: int, fast: int | None = None,
          code_psram: int | None = None, code_sram: int | None = None,
          prefer_in_sram: bool = True) -> Placement:
    """Chooses section addresses.

    text is the flash block: flash code, then (if not prefer_in_sram)
    preferred code, then read-only data. code_psram and code_sram default to
    following the flash block; fast defaults to following the data block.
    """
    p = Placement()
    flash_end = image.size(CODE_FLASH)
    p.base[CODE_FLASH] = text
    prefer = image.size(CODE_SRAM_PREFER)
    if prefer and not prefer_in_sram:
        p.base[CODE_SRAM_PREFER] = text + align_up(flash_end, 16)
        flash_end = align_up(flash_end, 16) + prefer
    p.base[RODATA] = text + align_up(flash_end, 8)
    after = align_up(p.base[RODATA] + image.size(RODATA), 4096)
    if code_psram is None:
        code_psram, after = after, align_up(after + image.size(CODE_PSRAM), 4096)
    p.base[CODE_PSRAM] = code_psram
    if code_sram is None:
        code_sram = after
    p.base[CODE_SRAM] = code_sram
    if prefer and prefer_in_sram:
        p.base[CODE_SRAM_PREFER] = code_sram + align_up(image.size(CODE_SRAM), 16)
    p.base.setdefault(CODE_SRAM_PREFER, code_sram)
    p.base[DATA] = data
    p.base[FAST_DATA] = fast if fast is not None else align_up(data + image.data_block_bytes, 4096)
    return p


def materialize(image: NarmImage, placement: Placement) -> list[tuple[int, bytes]]:
    """Section contents at their addresses (zero filled), relocations applied."""
    blocks = {}
    for kind, section in image.sections.items():
        blocks[kind] = bytearray(section.contents) + bytes(section.memory_bytes - section.file_bytes)
    for r in image.relocations:
        value = (placement[r.target_section] + r.target_addend) & 0xFFFFFFFF
        if r.kind == RELOC_THUMB_FUNC:
            value |= 1
        elif r.kind != RELOC_ADDRESS:
            raise ImageError(f"relocation kind {r.kind}")
        struct.pack_into("<I", blocks[r.patch_section], r.patch_offset, value)
    return [(placement[kind], bytes(block)) for kind, block in blocks.items() if block]


# Section names in NARMCC_MAP symbol maps ("<section> <hex offset> <name>", then size and
# bss/init for globals).
MAP_SECTIONS = {"flash": CODE_FLASH, "psram": CODE_PSRAM, "sram": CODE_SRAM,
                "prefer": CODE_SRAM_PREFER, "rodata": RODATA, "data": DATA, "fdata": FAST_DATA}

# Addresses the emulator harnesses use (mc10_play.py, player_arm.py, filemgr).
HARNESS_TEXT, HARNESS_DATA, HARNESS_SRAM_CODE, HARNESS_SRAM_DATA = 0x100000, 0x2000000, 0x20000000, 0x20040000


def harness_placement(image: NarmImage) -> Placement:
    return place(image, HARNESS_TEXT, HARNESS_DATA, HARNESS_SRAM_DATA, code_sram=HARNESS_SRAM_CODE)


def code_segments(image: NarmImage, placement: Placement) -> dict:
    """{map name: (runtime base, file offset, bytes)} for each code section present."""
    return {name: (placement[kind], image.section(kind).file_offset, image.section(kind).file_bytes)
            for name, kind in MAP_SECTIONS.items() if kind in CODE_SECTIONS and image.size(kind)}


@dataclass
class Loaded:
    image: NarmImage
    placement: Placement
    entry: int          # Thumb address of narm_entry
    r8: int             # read-only data base
    r9: int             # data base
    r11: int            # fast data base
    heap: int           # heap start
    data_bytes: int     # data block bytes, heap included
    regions: list = field(default_factory=list)   # (address, bytes) mapped by load_unicorn


def _map(uc, address: int, size: int, regions: list) -> None:
    """Maps the pages of [address, address + size) that are not mapped yet."""
    page = address & ~0xFFF
    end = align_up(address + max(size, 1), 4096)
    mapped = [(begin, last) for begin, last, _ in uc.mem_regions()]
    while page < end:
        if any(begin <= page <= last for begin, last in mapped):
            page += 4096
            continue
        run = page
        while run < end and not any(begin <= run <= last for begin, last in mapped):
            run += 4096
        uc.mem_map(page, run - page)
        regions.append((page, run - page))
        page = run


def load_unicorn(uc, image: NarmImage | bytes, text: int, data: int, fast: int | None = None,
                 code_psram: int | None = None, code_sram: int | None = None,
                 prefer_in_sram: bool = True, map_memory: bool = True,
                 set_registers: bool = True, protect_flash: bool = True) -> Loaded:
    """Maps (unless already mapped), writes and relocates an image in Unicorn.

    Sets r8, r9 and r11. The caller still sets r10 (context), sp and the entry
    call, which differ between harnesses.
    """
    if not isinstance(image, NarmImage):
        image = NarmImage(image)
    p = place(image, text, data, fast, code_psram, code_sram, prefer_in_sram)
    loaded = Loaded(image, p, (p[CODE_FLASH] + image.entry_offset) | 1, p[RODATA], p[DATA],
                    p[FAST_DATA], p[DATA] + image.heap_offset, image.data_block_bytes)
    if map_memory:
        _map(uc, text, p[RODATA] + image.size(RODATA) - text, loaded.regions)
        for kind in (CODE_PSRAM, CODE_SRAM, CODE_SRAM_PREFER, FAST_DATA):
            if image.size(kind):
                _map(uc, p[kind], image.size(kind), loaded.regions)
        _map(uc, data, image.data_block_bytes, loaded.regions)
    for address, block in materialize(image, p):
        uc.mem_write(address, block)
    if protect_flash:
        # The flash block is read-only on the board (flash, or the MPU for now).
        from unicorn import UC_PROT_READ, UC_PROT_EXEC
        uc.mem_protect(text, align_up(p[RODATA] + image.size(RODATA) - text, 4096),
                       UC_PROT_READ | UC_PROT_EXEC)
    if set_registers:
        from unicorn.arm_const import UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R11
        uc.reg_write(UC_ARM_REG_R8, loaded.r8)
        uc.reg_write(UC_ARM_REG_R9, loaded.r9)
        uc.reg_write(UC_ARM_REG_R11, loaded.r11)
    return loaded


# ---------------------------------------------------------------- builder

def checked_u32(name: str, value) -> int:
    if not isinstance(value, int) or value < 0 or value > 0xFFFFFFFF:
        raise ImageError(f"{name} must fit an unsigned 32-bit integer")
    return value


def manifest_bytes(manifest: dict, manifest_dir: Path, name: str) -> bytes:
    keys = [k for k in (f"{name}_file", f"{name}_hex", f"{name}_words") if k in manifest]
    if len(keys) > 1:
        raise ImageError(f"use only one of {', '.join(keys)}")
    if f"{name}_file" in manifest:
        return (manifest_dir / manifest[f"{name}_file"]).read_bytes()
    if f"{name}_hex" in manifest:
        return bytes.fromhex(manifest[f"{name}_hex"])
    if f"{name}_words" in manifest:
        return b"".join(struct.pack("<I", checked_u32(name, w)) for w in manifest[f"{name}_words"])
    return b""


def write_image(sections: list[tuple[int, int, bytes, int]], relocations: list[Relocation],
                imports: list[tuple[int, int]], *, name: str, entry_offset: int = 0,
                stack_bytes: int = 4096, heap_bytes: int = 0, flags: int | None = None,
                api_minor: int = 0, capabilities_low: int = 0, capabilities_high: int = 0,
                build_id: bytes | None = None) -> bytes:
    """Builds a format 2 image. sections: (type, flags, contents, zero_fill_bytes)."""
    if flags is None:
        flags = sum(FLAGS[n] for n in REQUIRED_FLAGS)
    name_bytes = name.encode("utf-8")
    image = bytearray(HEADER_BYTES)

    def append(payload: bytes, alignment: int = 4) -> int:
        if not payload:
            return 0
        offset = align_up(len(image), alignment)
        image.extend(bytes(offset - len(image)))
        image.extend(payload)
        return offset

    table = append(bytes(len(sections) * SECTION_BYTES))
    reloc_offset = append(b"".join(struct.pack("<IIBBBB", r.patch_offset, r.target_addend,
                                               r.patch_section, r.target_section, r.kind, 0)
                                   for r in relocations))
    import_offset = append(b"".join(struct.pack("<IHH", s, v, 0) for s, v in imports))
    name_offset = append(name_bytes, 1)
    for i, (kind, section_flags, contents, zero) in enumerate(sections):
        offset = append(contents)
        struct.pack_into("<BBHIII", image, table + i * SECTION_BYTES, kind, section_flags, 0,
                         offset, len(contents), len(contents) + zero)
    if build_id is None:
        build_id = hashlib.sha256(b"".join(s[2] for s in sections) + name_bytes).digest()[:16]
    image[0:4] = b"NARM"
    struct.pack_into("<HBBHHII", image, 0x04, HEADER_BYTES, FORMAT_MAJOR, FORMAT_MINOR, 1, 0,
                     MACHINE_ARMV8M_MAIN_THUMB2, flags)
    struct.pack_into("<IIIIIIIIIIHHII", image, 0x14, len(image), entry_offset, stack_bytes,
                     heap_bytes, table, len(sections), reloc_offset, len(relocations),
                     import_offset, len(imports), 1, api_minor, capabilities_low,
                     capabilities_high)
    struct.pack_into("<II", image, 0x4C, name_offset, len(name_bytes))
    image[0x54:0x64] = build_id
    struct.pack_into("<I", image, CRC_OFFSET, crc_of(image))
    return bytes(image)


def build_image(manifest_path: Path, output_path: Path) -> None:
    """Builds an image from a GCC build's manifest.

    GCC code reaches everything through r9 at offsets fixed when it was
    linked: read-only data at offset 0, then data, then bss. That block stays
    whole as the data section, so these programs keep their constants in RAM.
    """
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    manifest_dir = manifest_path.parent
    text = manifest_bytes(manifest, manifest_dir, "text")
    rodata = manifest_bytes(manifest, manifest_dir, "rodata")
    data = manifest_bytes(manifest, manifest_dir, "data")
    if not text or len(text) & 1:
        raise ImageError("text must contain a nonzero, even number of bytes")
    bss_bytes = checked_u32("bss_bytes", manifest.get("bss_bytes", 0))
    data_offset = align_up(len(rodata), manifest.get("data_alignment", 4))
    bss_offset = align_up(data_offset + len(data), manifest.get("bss_alignment", 4))
    block = rodata + bytes(data_offset - len(rodata)) + data
    block_bytes = bss_offset + bss_bytes

    relocations = []
    for index, entry in enumerate(manifest.get("relocations", [])):
        kind = entry.get("type")
        patch = checked_u32("patch_data_offset", entry.get("patch_data_offset"))
        addend = checked_u32("target_addend", entry.get("target_addend", 0))
        if patch & 3 or patch < data_offset or patch + 4 > block_bytes:
            raise ImageError(f"relocation {index}: patch must be in data or bss")
        if kind == "data_ptr32":
            if addend > block_bytes:
                raise ImageError(f"relocation {index}: target outside the data block")
            relocations.append(Relocation(patch, addend, DATA, DATA, RELOC_ADDRESS))
        elif kind == "text_ptr32":
            relocations.append(Relocation(patch, addend, DATA, CODE_FLASH, RELOC_ADDRESS))
        elif kind == "thumb_func32":
            relocations.append(Relocation(patch, addend, DATA, CODE_FLASH, RELOC_THUMB_FUNC))
        elif kind != "none":
            raise ImageError(f"relocation {index}: unsupported type {kind!r}")

    imports = [(checked_u32("service_id", e["service_id"]), e.get("minimum_version", 1))
               for e in manifest.get("imports", [])]
    flag_names = set(manifest.get("flags", sorted(REQUIRED_FLAGS)))
    if REQUIRED_FLAGS - flag_names or flag_names - FLAGS.keys():
        raise ImageError(f"bad flags {sorted(flag_names)}")
    sections = [(CODE_FLASH, 0, text, 0)]
    if block_bytes:
        sections.append((DATA, 0, block, block_bytes - len(block)))
    build_id = bytes.fromhex(manifest["build_id"]) if "build_id" in manifest else None
    image = write_image(
        sections, relocations, imports, name=manifest.get("name", manifest_path.stem),
        entry_offset=checked_u32("entry_text_offset", manifest.get("entry_text_offset", 0)),
        stack_bytes=checked_u32("stack_bytes", manifest.get("stack_bytes", 4096)),
        heap_bytes=align_up(checked_u32("heap_bytes", manifest.get("heap_bytes", 0)), 8),
        flags=sum(FLAGS[n] for n in flag_names), api_minor=manifest.get("api_minor", 0),
        capabilities_low=manifest.get("capabilities_low", 0),
        capabilities_high=manifest.get("capabilities_high", 0), build_id=build_id)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(image)
    print(f"wrote {output_path} ({len(image)} bytes; flash code {len(text)}, "
          f"data {len(block)} (read-only {len(rodata)} included), bss {bss_bytes})")


def inspect_image(path: Path) -> None:
    image = NarmImage(path.read_bytes())
    info = {
        "name": image.name,
        "file_bytes": image.file_bytes,
        "flags": f"0x{image.flags:08x}",
        "api": f"{image.api_major}.{image.api_minor}",
        "stack_bytes": image.stack_bytes,
        "heap_bytes": image.heap_bytes,
        "sections": {s.name: {"file": s.file_bytes, "memory": s.memory_bytes,
                              **({"prefer": True} if s.flags & SECTION_FLAG_PREFER else {})}
                     for s in image.sections.values()},
        "relocations": len(image.relocations),
        "imports": len(image.imports),
        "crc_ok": True,
    }
    print(json.dumps(info, indent=2))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build", help="build a NARM image from a GCC build manifest")
    build.add_argument("manifest", type=Path)
    build.add_argument("-o", "--output", type=Path, required=True)
    inspect = sub.add_parser("inspect", help="inspect and CRC-check a NARM image")
    inspect.add_argument("image", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "build":
            build_image(args.manifest, args.output)
        else:
            inspect_image(args.image)
    except (ImageError, OSError, json.JSONDecodeError, KeyError) as exc:
        print(f"narm_image: error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
