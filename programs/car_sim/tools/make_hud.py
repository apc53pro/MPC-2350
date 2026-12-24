"""Draws DRIVE LAB's HUD art into one image and writes it as cs_hud_art.tch.

  python programs/car_sim/tools/make_hud.py [--png atlas.png]

The game uploads the image to the GPU once and draws its pieces as sprites.
Nothing on the GPU blends, so every edge is blended here, onto the panel's
colour. Where the picture must show through (panel corners, the gaps of the
rpm bar) the piece holds the key colour. The font is Aileron (CC0), which
comes with Pillow; only its pictures are written.

Look and positions: docs/superpowers/specs/2026-12-04-drive-lab-hud-B.png.
"""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent.parent / "cs_hud_art.tch"
S = 4                       # everything is drawn 4 times larger, then scaled down
PANEL, LINE, DIM, WHITE = (20, 23, 28), (58, 64, 74), (120, 128, 140), (236, 240, 244)
GREEN, YELLOW, ORANGE = (64, 214, 96), (250, 200, 50), (255, 140, 40)
OFF, RAIL, NEUTRAL = (44, 49, 58), (96, 104, 116), (150, 156, 166)
KEY = (248, 0, 248)         # 0xF81F
WIDTH = 256
GLYPH_H = 12
GLYPHS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-.:%+"
CHIP_H = 20

# Where things are on the panels (pixels from a panel's corner); the header
# gives the game the same numbers.
LAYOUT = dict(KEY_X=10, KEY_Y=12, GATE_X=53, GATE_Y=31, GATE_DX=17, GATE_TRAVEL=10, GEAR_UP_Y=5, GEAR_DOWN_Y=47,
              BIG_X=12, BIG_Y=10, SPEED_X1=94, SPEED_Y=10, RPM_X1=148, RPM_Y=11, BAR_X=12, BAR_Y=47,
              TYRES_X=165, TYRES_Y=10, SEGMENTS=34, SEGMENT_W=4, TYRE_DX=17, TYRE_DY=23, TYRE_W=10, TYRE_H=18)
L = LAYOUT
GEAR_W, GEAR_H = 11, 11
COLUMNS = [("R", None), ("1", "2"), ("3", "4"), ("5", "6")]


def quantize(c):
    return c[0] & 0xF8, c[1] & 0xFC, c[2] & 0xF8


def font(px):
    return ImageFont.load_default(px * S)


class Piece:
    """A w x h picture, drawn at S times the size."""

    def __init__(self, w, h, fill=PANEL):
        self.w, self.h = w, h
        self.image = Image.new("RGB", (w * S, h * S), fill)
        self.draw = ImageDraw.Draw(self.image)
        self.mask = None

    def box(self, x, y, w, h, fill, radius=0.0):
        self.draw.rounded_rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], radius * S, fill=fill)

    def frame(self, radius):
        """The panel's border; outside it, the key."""
        area = [0, 0, self.w * S - 1, self.h * S - 1]
        self.draw.rounded_rectangle(area, radius * S, fill=PANEL, outline=LINE, width=S)
        self.mask = Image.new("L", self.image.size, 0)
        ImageDraw.Draw(self.mask).rounded_rectangle(area, radius * S, fill=255)

    def through(self, x, y, w, h, radius):
        """A hole through the piece."""
        ImageDraw.Draw(self.mask).rounded_rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], radius * S, fill=0)

    def dot(self, cx, cy, r, fill, outline=None, width=0.0):
        self.draw.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=fill, outline=outline,
                          width=int(width * S))

    def line(self, x0, y0, x1, y1, fill, width=1):
        self.draw.line([(x0 * S, y0 * S), (x1 * S, y1 * S)], fill=fill, width=int(width * S))

    def text(self, x, y, t, px, fill=WHITE, anchor="la", stroke=0):
        self.draw.text((x * S, y * S), t, font=font(px), fill=fill, anchor=anchor, stroke_width=stroke,
                       stroke_fill=fill)

    def done(self):
        small = self.image.resize((self.w, self.h), Image.LANCZOS)
        out = Image.new("RGB", small.size)
        a, b = small.load(), out.load()
        m = self.mask.resize(small.size, Image.BOX).load() if self.mask else None
        for y in range(self.h):
            for x in range(self.w):
                b[x, y] = KEY if m is not None and m[x, y] < 128 else quantize(a[x, y])
        return out


def key_switch(p, x, y, state):
    """The ignition: the key turned to its place, and three dots below."""
    colour = dict(OFF=DIM, ON=GREEN, START=ORANGE)[state]
    size = 26
    cx, cy = x + size / 2, y + size / 2
    if state == "START":            # a starter gear's teeth around the switch
        wheel = Image.new("L", p.image.size, 0)
        for i in range(12):
            tooth = Image.new("L", p.image.size, 0)
            ImageDraw.Draw(tooth).rectangle([(cx - 1.6) * S, (cy - 13.5) * S, (cx + 1.6) * S, cy * S], fill=255)
            wheel.paste(255, (0, 0), tooth.rotate(i * 30, center=(cx * S, cy * S)))
        p.image.paste(colour, (0, 0), wheel)
        p.dot(cx, cy, 11.5, OFF, colour, 1.8)
    else:
        p.dot(cx, cy, 12.5, OFF, colour, 1.6)
    k = Image.new("RGBA", (size * S, size * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(k)
    m = size * S / 2
    d.ellipse([m - 4.2 * S, m - 9.0 * S, m + 4.2 * S, m - 0.6 * S], fill=colour + (255,))
    d.ellipse([m - 1.5 * S, m - 7.3 * S, m + 1.5 * S, m - 4.3 * S], fill=OFF + (255,))
    d.rectangle([m - 1.4 * S, m - 2 * S, m + 1.4 * S, m + 9.0 * S], fill=colour + (255,))
    d.rectangle([m, m + 3.8 * S, m + 4 * S, m + 5.8 * S], fill=colour + (255,))
    d.rectangle([m, m + 7.2 * S, m + 3 * S, m + 9.0 * S], fill=colour + (255,))
    k = k.rotate(-dict(OFF=0, ON=35, START=70)[state], resample=Image.BICUBIC)
    p.image.paste(k, (int(x * S), int(y * S)), k)
    for i, name in enumerate(("OFF", "ON", "START")):
        p.dot(x + 5 + i * 8, y + size + 6, 2, colour if name == state else OFF)


def left_panel(lit=None, key=None):
    p = Piece(122, 64)
    p.frame(9)
    if key:
        key_switch(p, L["KEY_X"] + 1, L["KEY_Y"] + 1, key)
    cy = L["GATE_Y"]
    for i, (up, down) in enumerate(COLUMNS):
        cx = L["GATE_X"] + i * L["GATE_DX"]
        p.line(cx, cy - 12, cx, cy + 12 if down else cy, RAIL, 3)
        for g, y, anchor in ((up, 6, "mt"), (down, 56, "mb")):
            if g:
                p.text(cx, y, g, 10, GREEN if g == lit else DIM, anchor, 1 if g == lit else 0)
    p.line(L["GATE_X"] - 1.5, cy, L["GATE_X"] + 3 * L["GATE_DX"] + 1.5, cy, RAIL, 3)
    return p


def gear_place(g):
    """The corner of a gear's small letter on the left panel."""
    for i, pair in enumerate(COLUMNS):
        if g in pair:
            return L["GATE_X"] + i * L["GATE_DX"] - GEAR_W // 2, L["GEAR_UP_Y"] if pair[0] == g else L["GEAR_DOWN_Y"]


def tyre_boxes(p, x, y, colour):
    for w in range(4):
        p.box(x + (w & 1) * L["TYRE_DX"], y + (w >> 1) * L["TYRE_DY"], L["TYRE_W"], L["TYRE_H"], colour, 3)


def right_panel():
    p = Piece(200, 64)
    p.frame(9)
    p.text(L["SPEED_X1"] + 4, 31, "km/h", 10, DIM, "lm")
    p.text(L["RPM_X1"], 33, "rpm", 9, DIM, "rm")
    for i in range(L["SEGMENTS"]):
        p.box(L["BAR_X"] + i * L["SEGMENT_W"], L["BAR_Y"], L["SEGMENT_W"] - 1, 9, OFF)
    p.line(156.5, 9, 156.5, 55, LINE)
    tyre_boxes(p, L["TYRES_X"], L["TYRES_Y"], OFF)
    return p


def chip(text, paint=False, space=0, width=0):
    """A small label; paint leaves a hole for the car's colour, space room for a number."""
    w = width or 16 + (12 if paint else 0) + space + round(font(11).getlength(text) / S)
    p = Piece(w, CHIP_H)
    p.frame(5)
    if paint:
        p.through(7, 5, 9, 10, 2)
    p.text(8 + (12 if paint else 0) + space, CHIP_H / 2, text, 11, WHITE, "lm")
    return p


def digits(group, names, px, w, h, colour, stroke):
    out = {}
    for n in names:
        p = Piece(w, h)
        p.text(w / 2, h / 2, n, px, colour(n), "mm", stroke)
        out[f"{group}_{n}"] = p
    return out


def pieces():
    out = {"PANEL_L": left_panel(), "PANEL_R": right_panel()}
    for state in ("OFF", "ON", "START"):
        p = Piece(28, 36)
        key_switch(p, 1, 1, state)
        out[f"KEY_{state}"] = p
    for name, colour in (("N", NEUTRAL), ("LOOSE", YELLOW), ("IN", GREEN)):
        p = Piece(13, 13)
        p.dot(6.5, 6.5, 5.9, colour, (10, 12, 14), 1)
        p.mask = Image.new("L", p.image.size, 0)
        ImageDraw.Draw(p.mask).ellipse([0.5 * S, 0.5 * S, 12.5 * S, 12.5 * S], fill=255)
        out[f"KNOB_{name}"] = p
    p = Piece(17, 17, WHITE)
    p.mask = Image.new("L", p.image.size, 0)
    d = ImageDraw.Draw(p.mask)
    d.ellipse([0, 0, 17 * S - 1, 17 * S - 1], fill=255)
    d.ellipse([2 * S, 2 * S, 15 * S - 1, 15 * S - 1], fill=0)
    out["KNOB_HELD"] = p
    out |= digits("BIG", "NR123456", 32, 23, 27, lambda n: DIM if n == "N" else GREEN, 2)
    out |= digits("SPEED", "0123456789", 28, 17, 23, lambda _n: WHITE, 2)
    out |= digits("RPM", "0123456789", 12, 8, 11, lambda _n: WHITE, 0)
    # Over the lit parts of the bar and the tyres: the panel between them.
    p = Piece(136, 9)
    p.mask = Image.new("L", p.image.size, 255)
    for i in range(L["SEGMENTS"]):
        p.through(i * L["SEGMENT_W"], 0, L["SEGMENT_W"] - 1, 9, 0)
    out["GAPS"] = p
    p = Piece(L["TYRE_DX"] + L["TYRE_W"], L["TYRE_DY"] + L["TYRE_H"])
    p.mask = Image.new("L", p.image.size, 255)
    for w in range(4):
        p.through((w & 1) * L["TYRE_DX"], (w >> 1) * L["TYRE_DY"], L["TYRE_W"], L["TYRE_H"], 3)
    out["TYRES"] = p
    for i in (1, 2):
        out[f"CHIP_CAR{i}"] = chip(f"CAR {i}", paint=True)
    for t in ("RWD", "FWD", "AWD"):
        out[f"CHIP_{t}"] = chip(t)
    for i, t in enumerate(("CHASE", "FAR CHASE", "BONNET", "WHEEL", "TRACKSIDE")):
        out[f"CHIP_CAM{i}"] = chip(t)
    out["CHIP_FPS"] = chip("FPS", space=22)
    out["CHIP_LOCK"] = chip("30 LOCK")
    for name, x0 in (("CAP_L", 0), ("CAP_R", 8)):      # a chip's ends, for texts made in the game
        p = chip("", width=16)
        whole = p.done()
        out[name] = whole.crop((x0, 0, x0 + 8, CHIP_H))
    return out


def glyph_pieces():
    out = {}
    for c in GLYPHS:
        advance = round(font(11).getlength(c) / S)
        p = Piece(advance, GLYPH_H)
        p.text(advance / 2, 9.5, c, 11, WHITE, "ms")
        out[c] = p
    return out


def build():
    """The atlas, {piece: (x, y, w, h)} and {character: (x, y, w, advance)}."""
    images = {name: p if isinstance(p, Image.Image) else p.done() for name, p in pieces().items()}
    for g in "R123456":
        x, y = gear_place(g)
        images[f"GEAR_{g}"] = left_panel(lit=g).done().crop((x, y, x + GEAR_W, y + GEAR_H))
    images |= {"glyph " + c: p.done() for c, p in glyph_pieces().items()}
    order = sorted(images, key=lambda n: (-images[n].height, -images[n].width, n))
    places, shelves = {}, []        # shelves: [y, height, x used]
    for name in order:
        w, h = images[name].size
        for shelf in shelves:
            if h <= shelf[1] and shelf[2] + w <= WIDTH:
                break
        else:
            shelf = [sum(s[1] for s in shelves), h, 0]
            shelves.append(shelf)
        places[name] = (shelf[2], shelf[0], w, h)
        shelf[2] += w
    atlas = Image.new("RGB", (WIDTH, sum(s[1] for s in shelves)), (0, 0, 0))
    for name, (x, y, _w, _h) in places.items():
        atlas.paste(images[name], (x, y))
    glyphs = {n[6:]: (x, y, w, w) for n, (x, y, w, _h) in places.items() if n.startswith("glyph ")}
    return atlas, {n: v for n, v in sorted(places.items()) if not n.startswith("glyph ")}, dict(sorted(glyphs.items()))


def header(atlas, places, glyphs):
    out = ["// cs_hud_art.tch - DRIVE LAB's HUD art, made by tools/make_hud.py. Do not edit.", "//",
           "// One RGB565 image and where each piece is in it. 0xF81F shows through.", "",
           f"#define CS_ART_W {atlas.width}", f"#define CS_ART_H {atlas.height}", "#define CS_ART_KEY 0xf81fu",
           f"#define CS_ART_PANEL 0x{PANEL[2]:02x}{PANEL[1]:02x}{PANEL[0]:02x}u",
           f"#define CS_ART_LINE 0x{LINE[2]:02x}{LINE[1]:02x}{LINE[0]:02x}u", "",
           "// Places on the panels."]
    out += [f"#define CS_LAY_{k} {v}" for k, v in LAYOUT.items()]
    out += [f"#define CS_LAY_GLYPH_H {GLYPH_H}", "", "// Pieces."]
    for name, (x, y, w, h) in places.items():
        out += [f"#define CS_ART_{name}_{k} {v}" for k, v in zip("XYWH", (x, y, w, h))]
    out += ["", "// Every piece's place, size: x, y, w, h; CS_ART_<NAME> * 4 is where it starts."]
    out += [f"#define CS_ART_{name} {i}" for i, name in enumerate(places)]
    out += [f"unsigned char csArt[{len(places)} * 4] = {{"]
    out += ["    " + ", ".join(map(str, place)) + "," for place in places.values()] + ["};"]
    out += ["", "// Where the numbers and gears are: x, y each. Gears: N, R, 1 to 6 (the small letters have no N)."]
    for array, names in (("csArtBig", [f"BIG_{n}" for n in "NR123456"]), ("csArtGear", ["GEAR_R"] + [f"GEAR_{n}" for n in "R123456"]),
                         ("csArtSpeed", [f"SPEED_{n}" for n in range(10)]), ("csArtRpm", [f"RPM_{n}" for n in range(10)])):
        values = ", ".join(f"{places[n][0]}, {places[n][1]}" for n in names)
        out.append(f"unsigned char {array}[{len(names) * 2}] = {{ {values} }};")
    out += ["", "// The chips' font, by character from '%' (0x25) to 'Z': x, y, width. 0: no such character.",
            "unsigned char csArtGlyphs[54 * 3] = {"]
    for code in range(0x25, 0x5B):
        x, y, w, _advance = glyphs.get(chr(code), (0, 0, 0, 0))
        out.append(f"    {x}, {y}, {w},")
    out += ["};", "", "const unsigned short csHudArt[CS_ART_W * CS_ART_H] = {"]
    pixels = list(atlas.get_flattened_data() if hasattr(atlas, "get_flattened_data") else atlas.getdata())
    words = [f"0x{(r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3:x}" for r, g, b in pixels]
    for i in range(0, len(words), 16):
        out.append("    " + ", ".join(words[i:i + 16]) + ",")
    out += ["};", ""]
    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--png", type=Path, help="also write the atlas as a picture")
    args = parser.parse_args()
    atlas, places, glyphs = build()
    OUT.write_text(header(atlas, places, glyphs), encoding="ascii", newline="\n")
    if args.png:
        atlas.save(args.png)
    print(f"{OUT.name}: {len(places)} pieces, {len(glyphs)} glyphs, {atlas.width} x {atlas.height}")


if __name__ == "__main__":
    main()
