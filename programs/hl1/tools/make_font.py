"""Write src/render/font_data.h from the firmware's font.cpp, whose table starts at the space character."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def rows():
    values = [int(v, 2) for v in re.findall(r"0b([01]+)", (ROOT.parents[1] / "font.cpp").read_text())]
    return [values[i * 16:i * 16 + 16] for i in range(95)]


if __name__ == "__main__":
    lines = ["  {" + ",".join(f"0x{v:04x}" for v in row) + "}," for row in rows()]
    (ROOT / "src/render/font_data.h").write_text(
        "// Characters 32 to 126 of the firmware font, 16 rows each, leftmost pixel in bit 15. Made by tools/make_font.py.\n"
        "static const unsigned short font_rows[95][16] = {\n" + "\n".join(lines) + "\n};\n", newline="\n")
