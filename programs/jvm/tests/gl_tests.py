"""Small programs for LWJGL: what their pictures show, and what they print."""
import build_pc
from build_pc import JDK, OUT, ROOT, run

SOURCE, CLASSES = ROOT / "tests/java/gl", OUT / "gl-classes"
RED, GREEN, BLUE, YELLOW, BLACK, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 0, 0), (255, 255, 255)

KEYS = """1 key LSHIFT down
1 key A down
2 mouse 100 50
2 button 0 down
3 key A up
4 key LSHIFT up
4 button 0 up
4 wheel -120
4 text Hi 2!
5 mouse 90 70
6 close
"""


def compile_programs():
    sources = sorted(SOURCE.glob("*.java"))
    mark = CLASSES / "done"
    if not mark.exists() or any(p.stat().st_mtime > mark.stat().st_mtime for p in [*sources, OUT / "overlay.done"]):
        CLASSES.mkdir(exist_ok=True)
        run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-cp", OUT / "overlay", "-d", CLASSES, *sources)
        mark.touch()


def show(folder, name, *settings, frame=1, keys=None):
    """Runs a program. Its picture, and what it printed."""
    import screen
    from run_tests import execute
    if keys:
        (folder / "keys.txt").write_text(keys)
        settings = [*settings, "-Xkeys=keys.txt"]
    code, out, err = execute([build_pc.JAVA, f"-Xscreen={folder.as_posix()}", *settings, "-cp", CLASSES, name], folder)
    text = out.decode("utf-8", "replace")
    if code:
        raise RuntimeError(f"status {code}: {err.decode('utf-8', 'replace')[-1500:]}")
    return screen.picture(folder, frame) if (folder / f"{frame}.bmp").exists() else None, text


def see(picture, points, by=9):
    """points: {(x, y): color}. What is not so."""
    wrong = [f"{at}: {tuple(int(v) for v in picture[at[1], at[0]])}, wanted {color}" for at, color in points.items() if abs(picture[at[1], at[0]] - color).max() > by]
    return "; ".join(wrong[:8]) or None


def triangle(folder, settings):
    first, text = show(folder, "Triangle", *settings)
    second, _ = show(folder, "Triangle", *settings, frame=2)
    if text != "0 1.1 640 x 480 x 0 @0Hz false\n":
        return text
    return see(first, {(101, 378): RED, (496, 378): GREEN, (101, 84): WHITE, (101, 382): BLACK, (300, 200): BLACK, (233, 280): (170, 170, 85)}) or see(second, {(101, 382): BLUE, (101, 378): RED})


def cube(folder, settings):
    first, text = show(folder, "Cube", *settings)
    second, _ = show(folder, "Cube", *settings, frame=2)
    if text != "0 -10 -20 -94\n":
        return text
    # Turned to the left and forward: the front is red, the right side green, the top blue. The second cube stands in the first one's side.
    return (see(first, {(270, 230): RED, (348, 230): GREEN, (300, 170): BLUE, (400, 250): RED, (470, 240): GREEN, (400, 160): BLUE, (100, 100): BLACK, (320, 400): BLACK})
            or see(second, {(270, 230): RED, (400, 230): GREEN, (300, 170): BLUE, (470, 240): BLACK}))


def letters(folder, settings):
    picture, text = show(folder, "Letters", *settings)
    if text != "0 false\n":
        return text
    want = {}
    for column, rows, color in ((0, 0x4242427E42424200, WHITE), (1, 0x7C10101010107C00, WHITE), (2, 0, WHITE), (3, 0x4242427E42424200, YELLOW)):
        for y in range(16):
            for x in range(16):
                on = rows >> (63 - (y // 2 * 8 + x // 2)) & 1
                want[20 + 16 * column + x, 40 + y] = color if on else BLUE
    want[5, 5] = BLUE           # the deleted lists draw nothing
    return see(picture, want, 0)


def glass(folder, settings):
    picture, text = show(folder, "Glass", *settings)
    column = [int(v) for v in picture[:400, 500, 0]]
    if text != "0\n" or any(a < b for a, b in zip(column, column[1:])) or any(abs(v - (255 - 255 * (y + 0.5) / 400)) > 9 for y, v in enumerate(column)):
        return f"{text} {sorted(set(column))}"
    return see(picture, {(50, 50): RED, (120, 120): (128, 128, 0), (250, 250): (0, 128, 0), (160, 50): (255, 0, 255), (160, 250): (0, 128, 255), (500, 2): WHITE, (500, 398): BLACK, (500, 200): (128, 128, 128), (415, 5): (255, 0, 255), (10, 360): (155, 205, 230), (50, 360): (205, 230, 242), (90, 360): (200, 100, 50), (130, 360): (55, 155, 205)}, 7)


def mirror(folder, settings):
    picture, text = show(folder, "Mirror", *settings)
    # Green starts 192 rows above the lowest one, and only black lies above row 255
    if text != "ff00ff00 ff00ff00 ff0000ff ff0000ff \n" * 2 + "ff000000 ff000000 ff000000 ff000000 \n0\n":
        return text
    return see(picture, {(302, 2): GREEN, (362, 30): GREEN, (366, 30): RED, (302, 34): RED, (426, 126): RED, (452, 2): (0, 128, 0), (500, 60): (128, 0, 0), (440, 20): BLACK})


def keys(folder, settings):
    _, text = show(folder, "Keys", *settings, keys=KEYS)
    want = """1 key LSHIFT true 0
1 key A true 65
2 mouse 100 429 button -1 false 0
2 mouse 100 429 button 0 true 0
3 key A false 0
held true false true false 100 429 -220 189 0
4 key LSHIFT false 0
4 key H true 72
4 key H false 0
4 key I true 105
4 key I false 0
4 key SPACE true 32
4 key SPACE false 0
4 key 2 true 50
4 key 2 false 0
4 key 1 true 33
4 key 1 false 0
4 mouse 100 429 button 0 false 0
4 mouse 100 429 button -1 false -120
5 mouse 100 429 button -1 false 0
grabbed 100 429 -10 -20
1 0 null
"""
    return None if text == want else f"printed {text}"


HELD = """plain A true 97
true
repeats A true 97 again
repeats A true 97 again
repeats A false 0
"""


def held(folder, settings):
    _, text = show(folder, "Held", *settings, keys="1 key A down\n1 key A repeat\n2 key A repeat\n2 key A repeat\n2 key A up\n")
    return None if text == HELD else f"printed {text}"


def wrong(folder, settings):
    picture, text = show(folder, "Wrong", *settings)
    small = "java.lang.IllegalArgumentException: Number of remaining buffer elements is"
    want = f"""early: java.lang.RuntimeException: No OpenGL context found in the current thread.
early update: java.lang.IllegalStateException: Display not created
twice: java.lang.IllegalStateException: Only one LWJGL context may be instantiated at any one time., error 0
small: {small} 1023, must be at least 1024, error 0
no texture: nothing thrown, error 502
on the heap: java.lang.IllegalArgumentException: Buffer is not direct, error 0
enough: nothing thrown, error 0
too many: java.lang.IllegalArgumentException: the vertex array has room for 3 vertices, and number 3 is needed, error 0
matrix: {small} 15, must be at least 16, error 0
stack: nothing thrown, error 503
empty stack: nothing thrown, error 504
unknown: nothing thrown, error 500
mode: nothing thrown, error 500
offset: org.lwjgl.opengl.OpenGLException: Cannot use offsets when Array Buffer Object is disabled, error 0
later function: java.lang.IllegalStateException: Function is not supported, error 0
sound: org.lwjgl.LWJGLException: There is no sound device, error 0
end: nothing thrown, error 502
side: nothing thrown, error 501
"""
    return see(picture, {(0, 0): GREEN, (639, 479): GREEN}) if text == want else f"printed {text}"


def window(folder, settings):
    _, text = show(folder, "Window", *settings, keys="3 close\n")
    want = """before false false
shown true 640 x 480 at 0 0 Game
java.awt.Dimension[width=640,height=480]
display 640 x 480
closing true
after false false
vm.awt.ScreenToolkit has no Button
"""
    return None if text == want else f"printed {text}"


def atlas(folder, settings):
    _, text = show(folder, "Atlas", *settings)
    return None if text == "250 60 60 60 130 250 parts\n0 60 later\n250 0 0 copied 0\n" else f"printed {text}"


def clicks(folder, settings):
    way = lambda y: [f"1 mouse {x} {y}" for x in range(100)]
    _, text = show(folder, "Clicks", *settings, keys="\n".join([*way(10), "1 button 0 down", *way(20), "1 button 0 up", *way(30), ""]))
    return None if text == "button true at 99 469\nbutton false at 99 459\nway -221 209 to 99 449\n" else f"printed {text}"


def large(folder, settings):
    picture, text = show(folder, "Large", *settings, keys="1 mouse 600 30\n")
    if text != "1200 898 560\n1280 960 1024 1000 900\n":
        return f"printed {text}"
    return see(picture, {(601, 1): RED, (638, 38): RED, (598, 1): BLACK, (601, 41): BLACK, (1, 478): GREEN, (48, 431): GREEN, (51, 478): BLACK, (1, 428): BLACK})


def extras(folder, settings):
    picture, text = show(folder, "Extras", *settings)
    want = """false 5.0 1 0
504 503
true false 16
ff0000ff ff0000ff
0 4 4
100.0 400.0 0.5 0
"""
    return see(picture, {(10, 10): RED, (40, 10): BLACK, (70, 10): RED, (100, 10): GREEN, (125, 15): (0, 255, 255), (155, 5): RED, (165, 15): RED, (195, 5): GREEN, (205, 15): GREEN, (235, 5): RED, (245, 15): RED}) if text == want else f"printed {text}"


def byte(v):
    return max(0, min(255, v))


def lights(folder, settings):
    picture, text = show(folder, "Lights", *settings)
    want_text = "true false GL_ARB_multitexture 2\ntrue\ntrue\ntrue false\nfalse true\n0\n500\n500\n"
    if text != want_text:
        return f"printed {text}"
    small = {(x, y): (x * 17, y * 17, 255 - 8 * x) for x in range(16) for y in range(16)}

    def light(s, t, texels=small):                  # between the four nearest texels
        x, y = (max(0, min(15, (v + 8) / 16 - 0.5)) for v in (s, t))
        left, top = min(14, int(x)), min(14, int(y))
        fx, fy = x - left, y - top
        return [sum(texels[left + i, top + j][k] * (fx if i else 1 - fx) * (fy if j else 1 - fy) for i in (0, 1) for j in (0, 1)) for k in range(3)]

    changed = {**small, **{(x, y): (255, 255, 255) for x in range(3, 7) for y in (4, 5)}}
    wide = lambda x, y: (x % 2 * 255, y * 32, x * 8)
    want = {(10, 10): light(40, 200), (50, 10): [a * b / 255 for a, b in zip(light(240, 0), (200, 100, 50))], (90, 10): light(100.5, 33.25), (130, 10): light(77, 190), (170, 10): light(77.75, 190.5),
            (210, 10): light(200, 100), (250, 10): light(200, 100), (330, 10): [a * b for a, b in zip(light(160, 160), (0.5, 1, 0.25))], (370, 10): light(-500, 900),
            (10, 50): light(64, 64), (50, 50): light(64, 64, changed), (90, 50): wide(10, 3), (130, 50): wide(10, 3), (170, 50): WHITE, (190, 10): BLACK}
    for i in (1, 6, 13, 18):                        # evenly from corner to corner
        part = (i + 0.5) / 20
        want[280 + i, 10] = [a + (b - a) * part for a, b in zip(light(0, 240), light(240, 0))]
    return see(picture, want, 7)


def fog(folder, settings):
    first, text = show(folder, "Fog", *settings)
    if text != "true 25.0 9729 0\n500\n501\n":
        return f"printed {text}"
    from math import exp
    color, far = (191.25, 127.5, 255), (1, 5, 10, 20, 60)
    amounts = [lambda d: (25 - d) / 20, lambda d: exp(-0.1 * d), lambda d: exp(-(0.05 * d) ** 2)]
    clear = lambda mode, d: max(0, min(1, amounts[mode](d)))
    mix = lambda c, part: [a * part + f * (1 - part) for a, f in zip(c, color)]
    want = {(410, 10): WHITE, (450, 10): mix(WHITE, 0.5)}
    for i, d in enumerate(far):
        for m in range(3):
            want[i * 40 + 10, m * 40 + 10] = mix((255, 127.5, 0), clear(m, d))
            want[i * 40 + 210, m * 40 + 10] = mix((200, 100, 25), clear(m, d))
        want[i * 40 + 10, 130] = mix((200 * 64 / 255, 100, 50 * 128 / 255), clear(0, d))
        want[i * 40 + 210, 130] = [v / 2 for v in mix((200, 100, 50), clear(0, d))]
        want[i * 40 + 410, 130] = [255 - v for v in mix((255, 127.5, 0), clear(0, d))]
    wrong = see(first, want)
    floor, _ = show(folder, "Fog", *settings, frame=2)
    for n in range(40):
        y = 479 - n * 5
        part = max(0, 1 - 1.5 * 240 / (y + 0.5 - 240) / 40)
        wrong = wrong or see(floor, {(200, y): mix((0, 127.5, 0), part), (440, y): mix((200, 100, 50), part), (98, y): BLACK, (542, y): BLACK})
    for frame, clear in (3, lambda d: max(0, 1 - d / 40)), (4, lambda d: exp(-0.05 * d)):
        floor, _ = show(folder, "Fog", *settings, frame=frame)
        for y in range(479, 255, -8):
            part = clear(1.5 * 240 / (y + 0.5 - 240))
            wrong = wrong or see(floor, {(200, y): mix((0, 127.5, 0), part), (440, y): mix((200, 100, 50), part)}, 14)
    return wrong


def normals(folder, settings):
    """Half a normal gives half the lamp's light, whatever type it has, at once and from a list."""
    picture, text = show(folder, "Normals", *settings)
    return see(picture, {(x * 80 + 30, y): [255 * (0.2 * 0.2 + 0.8 * 0.5)] * 3 for x in range(4) for y in (30, 130)}) if text == "0\n" else text


def lamps(folder, settings):
    import numpy as np
    picture, text = show(folder, "Lamps", *settings)
    if text != "true 0\n":
        return f"printed {text}"

    def turn(angle, axis):
        a = np.radians(angle)
        c, s = np.cos(a), np.sin(a)
        return np.array({"x": [[1, 0, 0], [0, c, -s], [0, s, c]], "y": [[c, 0, s], [0, 1, 0], [-s, 0, c]], "z": [[c, -s, 0], [s, c, 0], [0, 0, 1]]}[axis])

    ways = [turn(20, "z") @ np.array(w) / np.sqrt(1.53) for w in ((0.2, 1, -0.7), (-0.2, 1, 0.7))]
    square, normals = turn(30, "x") @ turn(40, "y"), np.array([(0, 0, 1), (1, 0, 0), (0, 1, 0), (-1, 0, 0), (0, -1, 0), (0, 0, -1), (0.6, 0.8, 0)])
    now = np.array([0.8, 0.5, 0.3])

    def lit(normal, ambient=now, diffuse=now, longer=1, lamps=((0, 0), (1, 0))):
        n = square @ np.array(normal) * longer
        c = 0.4 * ambient
        for lamp, more in lamps:
            c = c + more * ambient + max(0, n @ ways[lamp]) * np.array([0.6, 0.6, 0.3]) * diffuse
        return np.minimum(c, 1) * 255

    want = {}
    for i, normal in enumerate(normals):
        x = 20 + 40 * i
        want[x, 20] = lit(normal, np.full(3, 0.2), np.full(3, 0.8))
        want[x, 60] = want[x, 140] = want[x, 180] = lit(normal)
        want[x, 100] = lit(normal, longer=2)
        want[x, 220] = lit(normal, lamps=((1, np.array([0.1, 0.2, 0.3])),))
    want |= {(20, 260): lit(normals[2]), (60, 260): lit(normals[2]), (100, 260): lit(normals[1]), (140, 260): lit(normals[2]), (180, 260): (lit(normals[2]) + lit(normals[4])) / 2, (220, 260): now * 255, (260, 260): lit(normals[2], ambient=np.array([0.3, 0.9, 0.6]))}
    return see(picture, want, 7)


def pace(folder, settings):
    """20 pictures without work are a second for the program, or as long as they take."""
    slow, quick = (show(folder, "Pace", *settings, *more)[1].split() for more in (("-Xclock=1000", "-Xpicture=50"), ()))
    if not (all(950 <= int(v) <= 1050 for v in slow[:2]) and slow[2] == quick[2] == "false" and all(int(v) < 900 for v in quick[:2]) or "-Xgc-always" in settings and slow[2] == "false"):
        return f"{slow}, without {quick}"


LATCH = """1 key SCROLL down
2 key SCROLL up
3 key W down
3 key W repeat
4 key W up
6 key W down
6 key W repeat
7 key W up
8 button 0 down
9 button 0 up
10 button 0 down
10 button 0 up
11 key A down
11 key A up
11 button 0 down
11 button 0 up
12 key SCROLL down
13 key SCROLL up
14 key A down
15 key SCROLL down
15 key SCROLL up
16 key A up
16 key W down
16 key W up
17 lost
18 key W down
18 key W up
19 key SCROLL down
19 key SCROLL up
19 key W down
19 key W up
21 key W down
21 key W up
"""


def latch(folder, settings):
    def lines(more):
        return {k: v for k, v in enumerate(["" for _ in range(24)])} | more

    held = lines({1: " SCROLL+ |", 2: " SCROLL- |", 3: " W+ | W", 4: " | W", 5: " | W", 6: " W- |", 8: " button+ | button", 9: " | button", 10: " button- |", 11: " A+ button+ | A button",
                  12: " SCROLL+ A- button- |", 13: " SCROLL- |", 14: " A+ | A", 15: " SCROLL+ SCROLL- | A", 16: " A- W+ | W", 17: " | W", 18: " W- W+ W- |", 19: " SCROLL+ SCROLL- W+ | W", 21: " W+ W- |"})
    plain = lines({1: " SCROLL+ |", 2: " SCROLL- |", 3: " W+ | W", 4: " W- |", 6: " W+ | W", 7: " W- |", 8: " button+ | button", 9: " button- |", 10: " button+ button- |", 11: " A+ A- button+ button- |",
                   12: " SCROLL+ |", 13: " SCROLL- |", 14: " A+ | A", 15: " SCROLL+ SCROLL- | A", 16: " A- W+ W- |", 18: " W+ W- |", 19: " SCROLL+ SCROLL- W+ W- |", 21: " W+ W- |"})
    for want, more in ((held, ["-Xlatch"]), (plain, [])):
        _, text = show(folder, "Latch", *settings, *more, keys=LATCH)
        text = "".join(f"{line}\n" for line in text.splitlines())
        if text != "".join(f"{k}:{v or ' |'}\n" for k, v in want.items()):
            return f"with {more}: {text}"


def collect(settings):
    compile_programs()
    return [(f"gl.{test.__name__.capitalize()}", lambda folder, test=test: test(folder, settings)) for test in (triangle, cube, letters, glass, mirror, keys, held, wrong, window, atlas, clicks, large, extras, lights, fog, lamps, normals, pace, latch)]
