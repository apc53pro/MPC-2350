"""Disassemble one function of a NARMCC image using its NARMCC_MAP file.
  python tools/device_bench/disasm.py out/bench/demo.narm out/bench/demo.map gd_plane_fast
"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "Compiler_For_NARM" / "tools"))
import narm_image  # noqa: E402

OBJDUMP = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.3 rel1\bin\arm-none-eabi-objdump.exe"


def main():
    narm, fmap, name = sys.argv[1:4]
    image = narm_image.NarmImage(Path(narm).read_bytes())
    sections = {name: image.section(kind).contents for name, kind in narm_image.MAP_SECTIONS.items()
                if kind in narm_image.CODE_SECTIONS}
    entries = {name: [] for name in sections}
    for line in Path(fmap).read_text().splitlines():
        p = line.split()
        if len(p) == 3 and p[0] in entries:
            entries[p[0]].append((int(p[1], 16), p[2]))
    for sec, lst in entries.items():
        lst.sort()
        for i, (addr, fn) in enumerate(lst):
            if fn != name:
                continue
            end = lst[i + 1][0] if i + 1 < len(lst) else len(sections[sec])
            with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
                f.write(sections[sec])
            out = subprocess.run([OBJDUMP, "-D", "-b", "binary", "-m", "arm", "-M", "force-thumb",
                                  f"--start-address={addr}", f"--stop-address={end}", f.name],
                                 capture_output=True, text=True).stdout
            lines = [l for l in out.splitlines() if ":\t" in l]
            print(f"{sec} {addr:#x}..{end:#x} {name}: {len(lines)} instructions")
            print("\n".join(lines))
            Path(f.name).unlink()


if __name__ == "__main__":
    main()
