"""Build a NARM program from C or C++ with Arduino-Pico's Arm GCC.

Code reaches data through r9 and the global offset table. Hot functions go to
on-chip SRAM, which is not a fixed distance from flash, so every call between
functions goes through the table too (-mlong-calls).
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(FIRMWARE.parent / "Compiler_For_NARM/tools"))
from narm_image import (CODE_FLASH, CODE_PSRAM, CODE_SRAM, CODE_SRAM_PREFER, DATA, FAST_DATA, FLAGS, RELOC_ADDRESS, RODATA,  # noqa: E402
                        REQUIRED_FLAGS, SECTION_FLAG_PREFER, Relocation, write_image)

TEXT_BASE, HOT_BASE, DATA_BASE, FAST_BASE = 0x10000000, 0x18000000, 0x20000000, 0x28000000
# Link addresses only. The loader relocates pointers into these optional
# executable sections and writes null for any section that could not fit.
RX_SRAM_BASE, RX_PSRAM_BASE = 0x1a000000, 0x1c000000
SECTION_FLAG_OPTIONAL = 2
LINKER_SCRIPT = """
ENTRY(main)
SECTIONS {
  .text 0x10000000 : { *(.text .text.*) . = ALIGN(4); *(.rodata .rodata.*) . = ALIGN(4); }
  .hot 0x18000000 : { *(.hot .hot.*) . = ALIGN(4); }
  .rx_sram 0x1a000000 (NOLOAD) : { *(.bss.rx.sram) . = ALIGN(4); _rx_sram_end = .; }
  .rx_psram 0x1c000000 (NOLOAD) : { *(.bss.rx.psram) . = ALIGN(4); _rx_psram_end = .; }
  .fast 0x28000000 (NOLOAD) : { _fast_start = .; *(.bss.fast) . = ALIGN(4); _fast_end = .; }
  .data 0x20000000 : {
    _got_start = .; *(.got.plt) *(.got) _got_end = .;
    *(.data.rel.ro .data.rel.ro.*)
    _init_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) .init_array)) _init_end = .;
    *(.data .data.*)
    . = ALIGN(4);
  }
  .bss (NOLOAD) : { _bss_start = .; *(.bss .bss.*) *(COMMON) . = ALIGN(4); _bss_end = .; }
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .ARM.attributes .comment .note*) }
}
"""
CPU = ["-mcpu=cortex-m33", "-mthumb", "-mfloat-abi=softfp", "-mfpu=fpv5-sp-d16"]
COMPILE = ["-fsigned-char",           # as on the PC: Valve's packed route tables hold negative chars
           "-fno-short-enums",       # C and C++ code must agree on the size of Valve's qboolean
           *CPU, "-O2", "-fPIC", "-msingle-pic-base", "-mpic-register=r9", "-mno-pic-data-is-text-relative",
           "-ffixed-r10", "-mlong-calls", "-fvisibility=default", "-ffunction-sections", "-fdata-sections",
           "-fno-math-errno", "-ffp-contract=off", "-fno-strict-aliasing", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
           "-fno-common", "-fno-tree-loop-distribute-patterns"]
SERVICES = {**dict.fromkeys((0, 1, 2, 4, 6, 7, 9, 12, 0x100, 0x101, 0x300), 1), 0x500: 2}        # and their versions
CAPABILITIES = 1 << 1 | 1 << 2 | 1 << 3 | 1 << 5 | 1 << 6       # keyboard, audio, files, mouse, GPU
RUNTIME = Path(__file__).resolve().parents[1] / "src/platform/runtime.c"


OBJECTS = Path(__file__).resolve().parents[1] / "data/build"
ENTITY_CLASS = re.compile(r"^[ \t]*LINK_ENTITY_TO_CLASS\s*\(\s*(\w+)\s*,", re.M)
CALLBACKS = (re.compile(r"\bEXPORT\s+(?:\w+\s*::\s*)?(\w+)\s*\("), re.compile(r"\bSet(?:Think|Touch|Use|Blocked|MoveDone)\s*\(\s*&?\s*(?:\w+\s*::\s*)?(\w+)"))


class BuildError(RuntimeError):
    pass


@dataclass
class Library:
    """Someone else's sources, compiled once: objects are kept by content.
    LINK_ENTITY_TO_CLASS functions found in them go to the table game_classes[], and the methods that entities
    can be told to call later (EXPORT, SetThink and so on) to game_methods[], by a hash of their names."""
    sources: list
    flags: list
    header_dirs: list           # a change in any header here compiles everything again
    cpp_flags: list = field(default_factory=list)
    patches: dict = field(default_factory=dict)         # {file name: [(old text, new text)]}; the sources stay as they are

    def text(self, source):
        text = source.read_bytes().decode("latin-1").replace("\r\n", "\n")
        for old, new in self.patches.get(source.name, ()):
            if text.count(old) != 1:
                raise BuildError(f"{source.name}: the text to change is there {text.count(old)} times: {old}")
            text = text.replace(old, new)
        return text

    def objects(self, pool):
        OBJECTS.mkdir(parents=True, exist_ok=True)
        digest = hashlib.sha256(repr((str(toolchain()), COMPILE, CPP, self.flags, self.cpp_flags)).encode())
        for folder in self.header_dirs:
            for header in sorted(Path(folder).glob("*.h")):
                digest.update(header.name.encode() + header.read_bytes())
        jobs = []
        for source in map(Path, self.sources):
            key = digest.copy()
            key.update(str(source).encode() + source.read_bytes())
            flags = [*self.flags, *(self.cpp_flags if source.suffix == ".cpp" else [])]
            name, folder = source, source.parent
            if source.name in self.patches:
                changed = self.text(source).encode("latin-1")
                key.update(changed)
                name = OBJECTS / f"{source.stem}-{key.hexdigest()[:20]}{source.suffix}"
                name.write_bytes(changed)
                flags.append(f"-I{folder}")
            jobs.append((name, OBJECTS / f"{source.stem}-{key.hexdigest()[:20]}.o", flags))
        list(pool.map(_compile_kept, jobs))
        return [job[1] for job in jobs]

    def class_names(self):
        return sorted({n for s in self.sources for n in ENTITY_CLASS.findall(Path(s).read_text("latin-1"))})

    def method_names(self):
        files = [*map(Path, self.sources), *(h for d in self.header_dirs for h in Path(d).glob("*.h"))]
        return {n for f in files for pattern in CALLBACKS for n in pattern.findall(f.read_text("latin-1"))} - {"NULL"}


@dataclass
class BuildInfo:
    flash: int
    sram: int
    data: int
    bss: int
    fast: int
    relocations: int
    symbols: dict = field(repr=False)       # name: (section, offset)
    rx_sram: int = 0                       # zero-filled code, excluded from flash
    rx_psram: int = 0


def toolchain():
    root = Path(os.environ["LOCALAPPDATA"]) / "Arduino15/packages/rp2040/tools/pqt-gcc"
    found = sorted(root.glob("*/bin/arm-none-eabi-gcc.exe"))
    if not found:
        raise BuildError(f"no Arm GCC under {root}: install the Raspberry Pi Pico boards in the Arduino IDE")
    return found[-1].parent


def _run(tool, *args):
    result = subprocess.run([str(toolchain() / f"arm-none-eabi-{tool}.exe"), *map(str, args)],
                            capture_output=True, text=True)
    if result.returncode:
        raise BuildError(result.stderr.strip())
    if result.stderr.strip():
        print(result.stderr.strip(), file=sys.stderr)
    return result.stdout


def _section(address):
    for base, kind in ((FAST_BASE, FAST_DATA), (DATA_BASE, DATA), (RX_PSRAM_BASE, CODE_PSRAM),
                       (RX_SRAM_BASE, CODE_SRAM), (HOT_BASE, CODE_SRAM_PREFER), (TEXT_BASE, CODE_FLASH)):
        if address >= base:
            return kind, address - base
    return None, address


CPP = ["-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics"]


def _compile_kept(job):
    source, out, flags = job
    if not out.exists():
        part = out.with_suffix(f".{os.getpid()}")       # two builds may run at once
        _compile((source, part, flags))
        os.replace(part, out)


def _class_table(names, defined):
    """C source of the name table. A class inside a disabled #if has no function."""
    names = sorted(n for n in names if n in defined)
    lines = [*(f"void {n}(void *);" for n in names),
             "const struct { const char *name; void (*make)(void *); } game_classes[] = {",
             *(f'    {{"{n}", {n}}},' for n in names), "    {0, 0}};",
             f"const int game_class_count = {len(names)};"]
    return "\n".join(lines)


def _method_table(names, objects):
    """C source of the table of methods, sorted by hash. A saved game holds the hashes, so it outlives a new build."""
    symbols = [_run("nm", *how, "--defined-only", *objects).splitlines() for how in ((), ("-C",))]
    found = {}
    for mangled, plain in zip(*symbols):
        match = re.match(r"\S+ [TW] \w+::(\w+)\(", plain)
        if match and match[1] in names:
            symbol = mangled.split()[-1]
            found[zlib.crc32(symbol.encode())] = symbol
    lines = [*(f"void {n}(void);" for n in found.values()),
             "const struct { unsigned hash; void (*method)(void); } game_methods[] = {",
             *(f"    {{{h}u, {n}}}," for h, n in sorted(found.items())), "    {0, 0}};",
             f"const int game_method_count = {len(found)};"]
    return "\n".join(lines)


def _compile(job):
    source, out, flags = job
    cpp = source.suffix in (".cpp", ".cc")
    language = CPP if cpp else ["-std=gnu11"]
    _run("g++" if cpp else "gcc", *COMPILE, *language, *flags, "-c", source, "-o", out)


# The firmware's PSRAM for programs (NARM_PSRAM_ARENA_BYTES), less some for other programs. To install a program it
# first builds everything that goes to flash in one buffer there, so that is limited too, not only by the flash store.
ARENA_BYTES = 8 * 1024 * 1024 - 64 * 1024
INSTALL_BYTES = ARENA_BYTES - 512 * 1024


def check_room(flash, memory):
    """Raises BuildError if the firmware could not install or start such a program (its error -17)."""
    for what, size in (("flash block, which is built in PSRAM first,", flash), ("memory", memory)):
        if size > INSTALL_BYTES:
            raise BuildError(f"the program's {what} takes {size:,} bytes; at most {INSTALL_BYTES:,} fit")


def build(sources, out, *, name, includes=(), defines=(), stack=16384, flags=(), library=None, assets=None):
    """assets: bytes that stay in flash; the program's `asset_pack` points to them.
    Write the image to `out`. Raises BuildError with the compiler's or packer's reason."""
    with tempfile.TemporaryDirectory(prefix="hl1-build-") as temp:
        temp = Path(temp)
        options = [*(f"-I{i}" for i in includes), *(f"-D{d}" for d in defines), *flags]
        jobs = [(Path(s), temp / f"{i}.o", options) for i, s in enumerate([*sources, RUNTIME])]
        with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
            list(pool.map(_compile, jobs))
            objects = [job[1] for job in jobs]
            if library:
                kept = library.objects(pool)
                defined = {line.split()[-1] for line in _run("nm", "--defined-only", *kept).splitlines() if " T " in line}
                (temp / "classes.c").write_text(_class_table(library.class_names(), defined) + "\n" +
                                                _method_table(library.method_names(), kept))
                _compile((temp / "classes.c", temp / "classes.o", ["-w"]))
                objects += [*kept, temp / "classes.o"]
        (temp / "link.ld").write_text(LINKER_SCRIPT)
        elf = temp / "p.elf"
        _run("gcc", *CPU, "-nostdlib", "-Wl,--gc-sections", "-Wl,--emit-relocs", "-Wl,--no-warn-rwx-segments",
             "-T", temp / "link.ld", *objects, "-lgcc", "-o", elf)
        contents = {}
        for section in (".text", ".hot", ".data"):
            path = temp / section[1:]
            _run("objcopy", "-O", "binary", "-j", section, elf, path)
            contents[section] = bytearray(path.read_bytes()) if path.exists() else bytearray()
        symbols = {}
        for line in _run("nm", "--defined-only", elf).splitlines():
            address, _, symbol = line.split()
            symbols[symbol] = int(address, 16)
        relocations = _relocations(elf, contents[".data"], symbols)
        if assets:
            relocations.append(Relocation(symbols["asset_pack"] - DATA_BASE, 0, DATA, RODATA, RELOC_ADDRESS))
            relocations.sort(key=lambda r: r.patch_offset)

        text, hot, data = (bytes(contents[s]) for s in (".text", ".hot", ".data"))
        bss = symbols["_bss_end"] - DATA_BASE - len(data)
        sections = [(CODE_FLASH, 0, text, 0)]
        rx_sram = symbols["_rx_sram_end"] - RX_SRAM_BASE
        rx_psram = symbols["_rx_psram_end"] - RX_PSRAM_BASE
        for kind, size in ((CODE_SRAM, rx_sram), (CODE_PSRAM, rx_psram)):
            if size:
                sections.append((kind, SECTION_FLAG_OPTIONAL, b"", size))
        if hot:
            sections.append((CODE_SRAM_PREFER, 0, hot, 0))
        if assets:
            sections.append((RODATA, 0, assets, 0))
        if data or bss:
            sections.append((DATA, 0, data, bss))
        fast = symbols["_fast_end"] - FAST_BASE
        check_room(len(text) + 16 + len(hot) + 8 + len(assets or b""), len(data) + bss + stack + fast)
        if fast:                            # in PSRAM if another program holds the on-chip memory
            sections.append((FAST_DATA, SECTION_FLAG_PREFER, b"", fast))
        image = write_image(sections, relocations, sorted(SERVICES.items()), name=name,
                            entry_offset=(symbols["main"] & ~1) - TEXT_BASE, stack_bytes=stack,
                            flags=sum(FLAGS[f] for f in REQUIRED_FLAGS | {"uses_fpu"}),
                            api_minor=26 if rx_sram or rx_psram else 22, capabilities_low=CAPABILITIES)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_bytes(image)
    return BuildInfo(len(text), len(hot), len(data), bss, fast, len(relocations),
                     {s: _section(a & ~1 if a < DATA_BASE else a) for s, a in symbols.items() if a >= TEXT_BASE},
                     rx_sram, rx_psram)


def _relocations(elf, data, symbols):
    """Pointers in initialized data. Raises BuildError for code that would break when moved."""
    patches = set(range(symbols["_got_start"], symbols["_got_end"], 4))
    section = ""
    for line in _run("readelf", "-rW", elf).splitlines():
        if line.startswith("Relocation section"):
            section = line.split("'")[1].removeprefix(".rel")
            continue
        parts = line.split()
        if len(parts) < 5 or not parts[2].startswith("R_ARM_"):
            continue
        where, kind, target, symbol = int(parts[0], 16), parts[2], int(parts[3], 16), parts[4]
        if section == ".data" and kind in ("R_ARM_ABS32", "R_ARM_TARGET1"):
            patches.add(where)
        elif section in (".text", ".hot"):
            relative = kind == "R_ARM_REL32" and target >= TEXT_BASE and _section(target)[0] == _section(where)[0]
            if not relative and kind in ("R_ARM_ABS32", "R_ARM_REL32", "R_ARM_MOVW_ABS_NC",
                                         "R_ARM_THM_MOVW_ABS_NC"):
                raise BuildError(f"fixed address of {symbol} in code or constants at {where:#x}")
            if kind == "R_ARM_GOTOFF32" and target >= FAST_BASE:
                raise BuildError(f"{symbol} is in fast memory, so it cannot be static")
            if kind.startswith(("R_ARM_THM_CALL", "R_ARM_THM_JUMP", "R_ARM_THM_PC")) and \
                    target >= TEXT_BASE and _section(target)[0] != _section(where)[0]:
                raise BuildError(f"direct branch between flash and SRAM to {symbol} at {where:#x}")
    relocations = []
    for where in sorted(patches):
        at = where - DATA_BASE
        value, = struct.unpack_from("<I", data, at)
        if not value:
            continue
        kind, offset = _section(value)
        if kind is None:
            raise BuildError(f"pointer to {value:#x} in data at {where:#x}")
        relocations.append(Relocation(at, offset, DATA, kind, RELOC_ADDRESS))
        struct.pack_into("<I", data, at, 0)
    return relocations


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", nargs="+", type=Path)
    parser.add_argument("-o", "--out", type=Path, required=True)
    parser.add_argument("--name")
    parser.add_argument("-I", dest="includes", action="append", default=[])
    parser.add_argument("-D", dest="defines", action="append", default=[])
    args = parser.parse_args()
    print(build(args.sources, args.out, name=args.name or args.out.stem, includes=args.includes,
                defines=args.defines))


if __name__ == "__main__":
    try:
        main()
    except BuildError as error:
        sys.exit(f"build_narm: {error}")
