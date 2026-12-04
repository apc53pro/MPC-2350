"""Checks of make_hud.py: piece sizes, the atlas, and the generated header.

  python programs/car_sim/tools/test_make_hud.py
"""
import re
from pathlib import Path

import make_hud
from make_hud import KEY, build, header

HERE = Path(__file__).resolve().parent
HEADER = HERE.parent / "cs_hud_art.tch"


def main():
    before = {p.name for p in HERE.parent.rglob("*") if p.is_file() and "__pycache__" not in str(p)}
    atlas, places, glyphs = build()
    width, height = atlas.size
    assert width == 256 and height <= 256, atlas.size
    sizes = dict(PANEL_L=(122, 64), PANEL_R=(200, 64), KEY_OFF=(28, 36), KEY_ON=(28, 36), KEY_START=(28, 36),
                 GAPS=(136, 9), TYRES=(27, 41))
    for name, size in sizes.items():
        assert places[name][2:] == size, (name, places[name])
    assert len({places[f"KNOB_{n}"][2:] for n in ("N", "LOOSE", "IN")}) == 1
    for group, count in (("BIG", 8), ("SPEED", 10), ("RPM", 10)):
        cells = {v[2:] for k, v in places.items() if k.startswith(group + "_")}
        assert len(cells) == 1 and sum(k.startswith(group + "_") for k in places) == count, (group, cells)
    for name in ["CAR1", "CAR2", "RWD", "FWD", "AWD", "FPS", "LOCK"] + [f"CAM{i}" for i in range(5)]:
        assert places[f"CHIP_{name}"][3] == 20, name
    # Inside the atlas, and no two pieces overlap.
    used = {}
    boxes = dict(places) | {f"glyph {c}": (x, y, w, make_hud.GLYPH_H) for c, (x, y, w, _adv) in glyphs.items()}
    for name, (x, y, w, h) in boxes.items():
        assert x >= 0 and y >= 0 and x + w <= width and y + h <= height, name
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                assert (xx, yy) not in used, (name, used[(xx, yy)])
                used[(xx, yy)] = name
    for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-.:%+":
        assert c in glyphs, c
    # Only the pieces drawn with the key use its colour, and only where the
    # picture shows through.
    keyed = {"PANEL_L", "PANEL_R", "GAPS", "TYRES", "CAP_L", "CAP_R", "KNOB_N", "KNOB_LOOSE", "KNOB_IN", "KNOB_HELD"}
    pixels = atlas.load()
    for name, (x, y, w, h) in boxes.items():
        through = [(xx - x, yy - y) for yy in range(y, y + h) for xx in range(x, x + w) if pixels[xx, yy] == KEY]
        if name.startswith("CHIP_") or name in keyed:
            assert through, (name, "nothing shows through")
            if name.startswith("PANEL") or name.startswith("CHIP"):
                r = 9 if name.startswith("PANEL") else 5
                hole = name in ("CHIP_CAR1", "CHIP_CAR2")
                for px, py in through:
                    corner = min(px, w - 1 - px) < r and min(py, h - 1 - py) < r
                    assert corner or (hole and 6 < px < 17), (name, px, py)
        else:
            assert not through, (name, through[:3])
    # The same output twice, and the header on disk is it.
    again = build()
    assert again[0].tobytes() == atlas.tobytes() and again[1:] == (places, glyphs)
    text = header(atlas, places, glyphs)
    assert HEADER.read_text(encoding="ascii") == text, "cs_hud_art.tch is not what make_hud.py makes"
    words = re.search(r"csHudArt\[\w+ \* \w+\] = \{(.*?)\};", text, re.S).group(1).split(",")
    assert len([w for w in words if w.strip()]) == width * height
    after = {p.name for p in HERE.parent.rglob("*") if p.is_file() and "__pycache__" not in str(p)}
    assert after == before and not [n for n in after if n.endswith((".ttf", ".otf", ".pil"))]
    print(f"PASS: {len(places)} pieces and {len(glyphs)} glyphs in {width} x {height}")


if __name__ == "__main__":
    main()
