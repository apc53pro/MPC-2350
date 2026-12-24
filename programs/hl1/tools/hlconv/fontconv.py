"""The game's fonts and menu pictures. src/render/type.c and src/menu.c draw them.

The current Half-Life asks Windows for most of its fonts (resource/TrackerScheme.res names them), so this does the same. The
font of the messages on the screen comes from gfx.wad.

fonts.bin: "HLFN", fonts, width and height of the sheet; for each font its line height and 95 letters from space to ~: x, y,
width, height in the sheet, left and top of the picture from the pen, advance, zero (8 int16); then the sheet, 4 bits a
pixel, low half of a byte first.
"""
import ctypes
import re
import struct
import sys
from pathlib import Path

import numpy as np

WIDTH, LETTERS = 512, range(32, 127)
# Order as in src/render/type.h: (name in TrackerScheme.res), None is the font from gfx.wad.
FONTS = ("MenuLarge", "MenuHintSmall", "Default", "DefaultBold", None)


def scheme_fonts(valve):
    """{name: (face, height, weight, smooth edges)} from the game's scheme."""
    text = (Path(valve) / "resource/TrackerScheme.res").read_text("latin-1")
    fonts = re.sub(r"//[^\n]*", "", text)
    out = {}
    for name, body in re.findall(r'"(\w+)"\s*\{\s*"1"\s*\{([^}]*)\}', fonts):
        values = dict(re.findall(r'"(\w+)"\s+"([^"]*)"', body))
        if "name" in values and "tall" in values:
            out[name] = values["name"], int(values["tall"]), int(values.get("weight", 0)), values.get("antialias") == "1"
    return out


class Matrix(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ("a", "b", "c", "d")]


class Metrics(ctypes.Structure):
    _fields_ = [("width", ctypes.c_uint32), ("height", ctypes.c_uint32), ("x", ctypes.c_int32), ("y", ctypes.c_int32),
                ("advance", ctypes.c_int16), ("down", ctypes.c_int16)]


def windows_font(face, height, weight, smooth):
    """(line height, {letter: (left, top, advance, brightness 0 to 255)}), drawn by Windows as for the game."""
    if sys.platform != "win32":
        raise OSError("the menu fonts are drawn by Windows")
    gdi = ctypes.WinDLL("gdi32")
    for name in ("CreateCompatibleDC", "CreateFontW", "SelectObject"):
        getattr(gdi, name).restype = ctypes.c_void_p
    gdi.CreateFontW.argtypes = [ctypes.c_int] * 5 + [ctypes.c_uint32] * 8 + [ctypes.c_wchar_p]
    gdi.SelectObject.argtypes = [ctypes.c_void_p] * 2
    gdi.CreateCompatibleDC.argtypes = gdi.DeleteDC.argtypes = gdi.DeleteObject.argtypes = [ctypes.c_void_p]
    gdi.GetTextFaceW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
    gdi.GetTextMetricsW.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    gdi.GetGlyphOutlineW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint32,
                                     ctypes.c_void_p, ctypes.c_void_p]
    gdi.GetGlyphOutlineW.restype = ctypes.c_uint32
    dc = gdi.CreateCompatibleDC(None)
    font = gdi.CreateFontW(height, 0, 0, 0, weight, 0, 0, 0, 0, 0, 0, 4 if smooth else 3, 0, face)
    gdi.SelectObject(dc, font)
    try:
        used = ctypes.create_unicode_buffer(64)
        gdi.GetTextFaceW(dc, 64, used)
        if used.value.lower() != face.lower():
            raise OSError(f"Windows has no font {face}")
        text = (ctypes.c_int32 * 20)()
        gdi.GetTextMetricsW(dc, text)
        line, ascent = text[0], text[1]
        letters, kind = {}, 6 if smooth else 1             # 65 grays, or a bit a pixel
        for c in LETTERS:
            m, unit = Metrics(), Matrix(0x10000, 0, 0, 0x10000)
            size = gdi.GetGlyphOutlineW(dc, c, kind, ctypes.byref(m), 0, None, ctypes.byref(unit))
            if size == 0xFFFFFFFF:
                raise OSError(f"cannot draw {chr(c)} in {face}")
            image = np.zeros((1, 1), np.uint8)
            if size:
                data = ctypes.create_string_buffer(size)
                gdi.GetGlyphOutlineW(dc, c, kind, ctypes.byref(m), size, data, ctypes.byref(unit))
                rows = np.frombuffer(data, np.uint8, size).reshape(m.height, -1)
                rows = rows.astype(int) * 255 // 64 if smooth else np.unpackbits(rows, axis=1).astype(int) * 255
                image = rows[:, :m.width].clip(0, 255).astype(np.uint8)
            letters[c] = m.x, ascent - m.y, m.advance, image
        return line, letters
    finally:
        gdi.DeleteDC(dc)
        gdi.DeleteObject(font)


def wad_place(path, name):
    """The bytes of a WAD file, and where in them an entry starts."""
    data = Path(path).read_bytes()
    count, at = struct.unpack_from("<2i", data, 4)
    for entry in range(at, at + 32 * count, 32):
        if data[entry + 16:entry + 32].split(b"\0")[0].decode("latin-1").upper() == name:
            return data, struct.unpack_from("<i", data, entry)[0]
    raise ValueError(f"{path} has no {name}")


def loading_picture(valve):
    """The 320 x 200 picture shown while a map loads: 256 RGB565 colors, then a byte a pixel."""
    data, place = wad_place(Path(valve) / "cached.wad", "LOADING")
    size = struct.unpack_from("<2i", data, place)
    if size != (320, 200):
        raise ValueError(f"the loading picture is {size}")
    r, g, b = np.frombuffer(data, np.uint8, 768, place + 8 + 64000 + 2).reshape(-1, 3).astype(np.uint16).T
    return (r >> 3 << 11 | g >> 2 << 5 | b >> 3).astype("<u2").tobytes() + data[place + 8:place + 8 + 64000]


def wad_font(path, name):
    """The same from a font in a WAD file."""
    data, place = wad_place(path, name)
    _, height, _, line = struct.unpack_from("<4i", data, place)
    pixels = place + 16 + 1024
    colors = np.frombuffer(data, np.uint8, 768, pixels + 256 * height + 2).reshape(-1, 3).max(axis=1).copy()
    colors[255] = 0                         # not drawn
    sheet = colors[np.frombuffer(data, np.uint8, 256 * height, pixels).reshape(height, 256)]
    letters = {}
    for c in LETTERS:
        offset, width = struct.unpack_from("<2h", data, place + 16 + 4 * c)
        y, x = divmod(offset, 256)
        letters[c] = 0, 0, width, sheet[y:y + line, x:x + width]
    return line, letters


def crop(image):
    """(left, top, the part that is not black)"""
    rows, columns = np.nonzero(image.any(axis=1))[0], np.nonzero(image.any(axis=0))[0]
    if not len(rows):
        return 0, 0, image[:1, :1]
    return columns[0], rows[0], image[rows[0]:rows[-1] + 1, columns[0]:columns[-1] + 1]


def build_fonts(valve):
    valve = Path(valve)
    named = scheme_fonts(valve)
    fonts = [windows_font(*named[n]) if n else wad_font(valve / "gfx.wad", "CREDITSFONT") for n in FONTS]
    table, rows, x, y, shelf = bytearray(), [], 0, 0, 0
    for line, letters in fonts:
        table += struct.pack("<2h", line, 0)
        for c in LETTERS:
            left, top, advance, image = letters[c]
            dx, dy, part = crop(np.round(image / 17).astype(np.uint8))
            h, w = part.shape
            if x + w > WIDTH:
                x, y, shelf = 0, y + shelf, 0
            rows.append((x, y, part))
            table += struct.pack("<8h", x, y, w, h, left + dx, top + dy, advance, 0)
            x, shelf = x + w, max(shelf, h)
    sheet = np.zeros((y + shelf, WIDTH), np.uint8)
    for x, y, part in rows:
        sheet[y:y + part.shape[0], x:x + part.shape[1]] = part
    return struct.pack("<4s3I", b"HLFN", len(fonts), WIDTH, len(sheet)) + bytes(table) + (sheet[:, ::2] | sheet[:, 1::2] << 4).tobytes()


# ---- Pictures of the main menu, added to the display's.

# The entries, in the order of ENTRY_... in src/menu.c, by their names in gameui_english.txt.
ENTRIES = ("ResumeGame", "NewGame", "SaveGame", "LoadGame", "Options", "LeaveGame", "Quit")
POINTER = """
#
##
#.#
#..#
#...#
#....#
#.....#
#......#
#.......#
#........#
#.........#
#......#####
#...#..#
#..# #..#
#.#  #..#
##    #..#
#     #..#
       ##"""


def blur(image, sigma):
    reach = int(3 * sigma) + 1
    kernel = np.exp(-np.arange(-reach, reach + 1) ** 2 / (2 * sigma * sigma))
    kernel /= kernel.sum()
    for axis in (0, 1):
        image = np.apply_along_axis(np.convolve, axis, image, kernel, "same")
    return image


def words(valve):
    text = (Path(valve) / "resource/gameui_english.txt").read_text("utf-16")
    return dict(re.findall(r'"([^"\n]+)"\s+"([^"]*)"', text))


def read_tga(path):
    """Brightness times opacity of an uncompressed picture with opacity."""
    data = Path(path).read_bytes()
    width, height, bits, flags = struct.unpack_from("<2H2B", data, 12)
    if data[2] != 2 or bits != 32:
        raise ValueError(f"{path} is of another kind")
    image = np.frombuffer(data, np.uint8, width * height * 4, 18 + data[0]).reshape(height, width, 4).astype(float)
    image = image[..., :3].max(axis=2) * image[..., 3] / 255
    return image if flags & 32 else image[::-1]


def menu_pictures(valve):
    """[(name, color, brightness)]: glow_<entry> behind the chosen entry, big_<n> the large blurred letters at a fourth of the
    size of a screen 1280 wide, pointer."""
    valve, out, text = Path(valve), [], words(valve)
    line, letters = windows_font(*scheme_fonts(valve)["MenuBlurLarge"])
    for i, entry in enumerate(ENTRIES):
        label = text["GameUI_GameMenu_" + entry]
        canvas, pen = np.zeros((line + 24, sum(letters[ord(c)][2] for c in label) + 32)), 16
        for c in label:
            left, top, advance, image = letters[ord(c)]
            y, x = top + 12, pen + left
            canvas[y:y + image.shape[0], x:x + image.shape[1]] = np.maximum(canvas[y:y + image.shape[0], x:x + image.shape[1]], image)
            pen += advance
        out.append((f"glow_{i}", 3, (blur(canvas, 3.4) * 1.3).clip(0, 255)))
    for i in range(4):
        image = read_tga(valve / f"resource/logo_big_blurred_{i}.tga")          # made for a screen 800 wide
        h, w = int(image.shape[0] * 0.4), int(image.shape[1] * 0.4)
        y, x = np.arange(h) * 5 // 2, np.arange(w) * 5 // 2
        out.append((f"big_{i}", 4, blur(image, 1.2)[np.ix_(y, x)] * 1.8))       # color 4 is as much darker
    rows = POINTER.strip("\n").split("\n")
    out.append(("pointer", 2, np.array([[{"#": 17, ".": 255}.get(c, 0) for c in r.ljust(12)] for r in rows], float)))
    return out
