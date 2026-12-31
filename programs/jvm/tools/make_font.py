"""Copies the 8x16 letters of the IDE's console into src/board/font.h: python tools/make_font.py"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT.parents[1] / "NARM_IDE/lib/con_font.h").read_text("utf-8")
rows = re.findall(r"^ +((?:0x\w\w,){16})(.*)$", source, re.M)
assert len(rows) == 95
(ROOT / "src/board/font.h").write_text(
    "// Made by tools/make_font.py from NARM_IDE/lib/con_font.h: space to ~, 16 rows each, the left pixel in bit 7.\n"
    "static const unsigned char font[95][16] = {\n" + "".join(f"    {{{r[:-1]}}},{c}\n" for r, c in rows) + "};\n", "utf-8", newline="\n")
