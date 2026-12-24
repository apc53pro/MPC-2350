"""Build a relocatable MPC-2350 NARM app from the SMB ROM and disassembly."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from translate import generate


ROOT = Path(__file__).resolve().parent
TEXT_BASE, DATA_BASE = 0x10000000, 0x20000000
LINKER = """
ENTRY(main)
SECTIONS {
  . = 0x10000000;
  .text : { *(.text .text.*) }
  . = 0x20000000;
  .narm_data : {
    *(.got.plt) *(.got)
    _got_end = .;
    *(.rodata .rodata.*) *(.data .data.*)
    . = ALIGN(4);
  }
  .bss (NOLOAD) : {
    *(.bss .bss.*) *(COMMON)
    _bss_end = .;
  }
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--asm", type=Path, required=True, help="SMBDIS.ASM or its ZIP")
    parser.add_argument("--rom", type=Path, required=True, help="Super Mario Bros. (World).nes or its ZIP")
    parser.add_argument("--toolchain", type=Path, required=True, help="Arm GNU Toolchain bin directory")
    parser.add_argument("--image-tool", type=Path, required=True, help="Compiler_For_NARM/tools/narm_image.py")
    parser.add_argument("--output", type=Path, default=Path("SuperMarioBros.narm"))
    parser.add_argument("--symbols", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="build-", dir=ROOT) as temp:
        stage = Path(temp)
        env = dict(os.environ, TMP=str(stage), TEMP=str(stage), TMPDIR=str(stage))

        def arm(tool, *arguments, capture=False):
            binary = args.toolchain.resolve() / ("arm-none-eabi-" + tool)
            if binary.with_suffix(".exe").exists():
                binary = binary.with_suffix(".exe")
            return subprocess.run([str(binary), *map(str, arguments)], check=True, text=True,
                                  capture_output=capture, env=env).stdout

        generate(args.asm, args.rom, stage)
        elf, script = stage / "game.elf", stage / "narm.ld"
        script.write_text(LINKER)
        arm("gcc", "-O2", "-std=gnu11", "-mcpu=cortex-m33", "-mthumb", "-mfloat-abi=soft",
            "-ffreestanding", "-fno-builtin", "-fPIC", "-msingle-pic-base", "-mpic-register=r9",
            "-mno-pic-data-is-text-relative", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
            "-ffunction-sections", "-fdata-sections", "-nostdlib", "-Wl,--gc-sections",
            "-I", stage, "-T", script, ROOT / "main.c", "-o", elf)

        symbols = {parts[2]: int(parts[0], 16)
                   for line in arm("nm", "--defined-only", elf, capture=True).splitlines()
                   if len(parts := line.split()) == 3}
        text, data = stage / "text.bin", stage / "data.bin"
        arm("objcopy", "--dump-section", f".text={text}", "--dump-section", f".narm_data={data}", elf)
        payload = bytearray(data.read_bytes())
        bss_end = symbols["_bss_end"]
        if symbols["_GLOBAL_OFFSET_TABLE_"] != DATA_BASE:
            raise ValueError("GOT must start at the NARM data base")
        bss_bytes = bss_end - DATA_BASE - len(payload)
        relocations = []
        for offset in range(0, symbols["_got_end"] - DATA_BASE, 4):
            target, = struct.unpack_from("<I", payload, offset)
            if not target:
                continue
            if not DATA_BASE <= target < bss_end:
                raise ValueError(f"Unexpected GOT entry at {offset:#x}: {target:#x}")
            relocations.append({"type": "data_ptr32", "patch_data_offset": offset,
                                "target_addend": target - DATA_BASE})
            struct.pack_into("<I", payload, offset, 0)
        data.write_bytes(payload)
        manifest = stage / "game.json"
        manifest.write_text(json.dumps({
            "name": "Super Mario Bros.", "text_file": text.name, "data_file": data.name,
            "entry_text_offset": symbols["main"] - TEXT_BASE,
            "bss_bytes": bss_bytes, "stack_bytes": 8192, "heap_bytes": 4096,
            "api_minor": 22, "capabilities_low": 70,
            "imports": [{"service_id": svc, "minimum_version": 2 if svc in (0x500, 0x700) else 1}
                        for svc in (0, 2, 4, 9, 12, 0x100, 0x500, 0x700)],
            "relocations": relocations,
        }))
        subprocess.run([sys.executable, str(args.image_tool), "build", str(manifest),
                        "-o", str(args.output.resolve())], check=True, env=env)
        if args.symbols:
            args.symbols.write_text(json.dumps({n: x - DATA_BASE for n, x in symbols.items()
                                                if DATA_BASE <= x < bss_end}))
        print(f"{args.output}: {text.stat().st_size:,} bytes of Thumb-2 code, "
              f"{len(payload) + bss_bytes:,} bytes of data and BSS")


if __name__ == "__main__":
    main()
