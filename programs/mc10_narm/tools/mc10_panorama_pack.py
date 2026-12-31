"""The main menu's panorama as six pictures the GPU draws in one layer.

GuiMainMenu.renderSkybox draws a cube of six pictures 64 times, slightly
moved, into 256x256 pixels and blurs that seven times, every frame. The blur
is the same in every frame, so it goes into the pictures here: each texel is
the average of the cube around its direction. MC10/panorama.mc10 holds the six
256x256 RGB565 pictures, dithered, 786,432 bytes.

    python tools/mc10_panorama_pack.py [--jar 1.0.jar] [--check]

--check compares a frame made from them with the original's own passes.
"""
import argparse, io, os, zipfile
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SIGMA = 1.4  # of the baked blur, in pixels of the original's 256x256 picture at its middle
FOV = np.tan(np.radians(60))


def face_turn(i):
    def y(d): c, s = np.cos(np.radians(d)), np.sin(np.radians(d)); return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
    def x(d): c, s = np.cos(np.radians(d)), np.sin(np.radians(d)); return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
    return [np.eye(3), y(90), y(180), y(-90), x(90), x(-90)][i]


TURNS = [face_turn(i) for i in range(6)]


def load(jar):
    with zipfile.ZipFile(jar) as z:
        return np.stack([np.asarray(Image.open(io.BytesIO(z.read(f'title/bg/panorama{i}.png'))).convert('RGB'), float) for i in range(6)])


def look(faces, d):
    """The cube's color in directions d (..., 3): linear between texels, as GL_LINEAR."""
    out = np.zeros(d.shape); best = np.full(d.shape[:-1], -1e9)
    n = faces.shape[1]
    local = [d @ TURNS[i] for i in range(6)]  # inverse turn
    z = np.stack([l[..., 2] for l in local]); which = z.argmax(0)
    for i in range(6):
        m = which == i
        if not m.any(): continue
        l = local[i][m]; u = (l[:, 0] / l[:, 2] + 1) / 2 * n - .5; v = (l[:, 1] / l[:, 2] + 1) / 2 * n - .5
        x0, y0 = np.floor(u).astype(int), np.floor(v).astype(int); fx, fy = (u - x0)[:, None], (v - y0)[:, None]
        c = lambda y, x: faces[i][np.clip(y, 0, n - 1), np.clip(x, 0, n - 1)]
        out[m] = (c(y0, x0) * (1 - fx) + c(y0, x0 + 1) * fx) * (1 - fy) + (c(y0 + 1, x0) * (1 - fx) + c(y0 + 1, x0 + 1) * fx) * fy
    return out


def turn(t):
    """GuiMainMenu's modelview at timer t, as view = matrix @ cube (x right, y down, z ahead)."""
    p, w = np.radians(np.sin(t / 400) * 25 + 20), np.radians(-t * .1)
    rx = np.array([[1, 0, 0], [0, np.cos(p), -np.sin(p)], [0, np.sin(p), np.cos(p)]])
    ry = np.array([[np.cos(w), 0, np.sin(w)], [0, 1, 0], [-np.sin(w), 0, np.cos(w)]])
    return rx @ ry


def original(faces, t, w=640, h=480):
    """What Minecraft 1.0 shows at timer t, without the gradients."""
    m = turn(t); at = ((np.arange(256) + .5) / 128 - 1) * FOV
    d = np.stack([*np.meshgrid(at, at), np.ones((256, 256))], -1); acc = np.zeros((256, 256, 3))
    for n in range(64):
        # The cube is moved, so the eye is: far enough for it to be a shift of the direction.
        shift = np.array([(n % 8) / 8 - .5, (n // 8) / 8 - .5, 0]) / 64
        # Ray from the eye: p = s*d - shift in cube space with its face at 1.
        q = d.copy()
        for _ in range(3):
            c = (q @ m); s = 1 / np.abs(c).max(-1, keepdims=True); q = d - shift / s
        a = (255 // (n + 1)) / 255; acc = acc * (1 - a) + look(faces, q @ m) * a
    fb = acc[::-1]  # rows upward, as GL
    for _ in range(7):
        # new(x, y) = the picture at u = y, v = 1 - x; three taps along u.
        src = fb; g = np.zeros_like(fb)
        for k in range(3):
            tap = src[:, np.clip(np.arange(256) + k - 1, 0, 255)]
            a = 1 / (k + 1); g = g * (1 - a) + tap * a
        fb = g[::-1].transpose(1, 0, 2)
    # The seventh copy is what the last quad stretches over the screen.
    v5 = 120 / 320; v6, v7 = 240 * v5 / 256, 320 * v5 / 256
    sx, sy = np.meshgrid((np.arange(w) + .5) / w * 2 - 1, 1 - (np.arange(h) + .5) / h * 2)
    u, v = (.5 + v6 * sy) * 256 - .5, (.5 - v7 * sx) * 256 - .5
    x0, y0 = np.floor(u).astype(int), np.floor(v).astype(int); fx, fy = (u - x0)[..., None], (v - y0)[..., None]
    c = lambda y, x: fb[np.clip(y, 0, 255), np.clip(x, 0, 255)]
    return (c(y0, x0) * (1 - fx) + c(y0, x0 + 1) * fx) * (1 - fy) + (c(y0 + 1, x0) * (1 - fx) + c(y0 + 1, x0 + 1) * fx) * fy


def bake(faces, sigma):
    at = (np.arange(256) + .5) / 128 - 1; x, y = np.meshgrid(at, at); base = np.stack([x, y, np.ones_like(x)], -1)
    base /= np.linalg.norm(base, axis=-1, keepdims=True)
    step = 2 * FOV / 256 * .82  # radians of a pixel, averaged over the shown part
    k = np.arange(-3, 4) * .8; weights = np.exp(-k * k / 2); out = np.zeros_like(faces)
    e1 = np.cross(base, [0, 1, 0]); e1 /= np.linalg.norm(e1, axis=-1, keepdims=True); e2 = np.cross(base, e1)
    for i in range(6):
        total = 0
        for a, wa in zip(k, weights):
            for b, wb in zip(k, weights):
                d = base + (e1 * a + e2 * b) * sigma * step; out[i] += look(faces, d @ TURNS[i].T) * wa * wb; total += wa * wb
        out[i] /= total
    return out


def quantize(rgb):
    """RGB565 with an 8x8 ordered dither of one step."""
    m = np.array([[0]])
    for _ in range(3): m = np.block([[4 * m, 4 * m + 2], [4 * m + 3, 4 * m + 1]])
    d = np.tile((m + .5) / 64, (32, 32))[None]
    q = lambda c, top: np.clip(np.floor(c / 255 * top + d), 0, top).astype(np.uint16)
    return q(rgb[..., 0], 31) << 11 | q(rgb[..., 1], 63) << 5 | q(rgb[..., 2], 31)


def expand(p):
    r, g, b = p >> 11, p >> 5 & 63, p & 31
    return np.stack([r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2], -1).astype(float)


def shown(faces, t, w=640, h=480, nearest=True):
    """The GPU's picture: the baked cube through the same view, nearest texel."""
    sx, sy = np.meshgrid((np.arange(w) + .5) / w * 2 - 1, (np.arange(h) + .5) / h * 2 - 1)
    d = np.stack([sx * .9375 * FOV, sy * .703125 * FOV, np.ones_like(sx)], -1) @ turn(t)
    if not nearest: return look(faces, d)
    out = np.zeros(d.shape); local = [d @ TURNS[i] for i in range(6)]; which = np.stack([l[..., 2] for l in local]).argmax(0)
    for i in range(6):
        m = which == i; l = local[i][m]
        u, v = [np.clip(((l[:, k] / l[:, 2] + 1) * 128).astype(int), 0, 255) for k in (0, 1)]; out[m] = faces[i][v, u]
    return out


if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('--jar', default=Path(os.environ.get('APPDATA', '')) / '.minecraft/versions/1.0/1.0.jar'); p.add_argument('--check', action='store_true'); p.add_argument('--sheet')
    a = p.parse_args(); out = ROOT / 'MC10/panorama.mc10'
    faces = load(a.jar); baked = quantize(bake(faces, SIGMA)).astype('<u2')
    if a.check:
        assert out.read_bytes() == baked.tobytes(), 'MC10/panorama.mc10 is not what this makes'
        rows = []
        for t in (0, 700, 2500):
            o, s = original(faces, t), shown(expand(baked), t); e = np.abs(o - s)
            print(f'timer {t}: mean difference {e.mean():.2f} of 255, 99% below {np.percentile(e, 99):.0f}, unblurred {np.abs(o - shown(faces, t)).mean():.2f}')
            assert e.mean() < 4; rows.append(np.hstack([o, s]))
        if a.sheet: Image.fromarray(np.vstack(rows).clip(0, 255).astype(np.uint8)).save(a.sheet)
        print('PASS')
    else:
        out.write_bytes(baked.tobytes()); print(out.name, f'{out.stat().st_size:,} bytes')
