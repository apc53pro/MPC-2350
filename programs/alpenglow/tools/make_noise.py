"""Writes the two small tiles ALPENGLOW samples: noise.bin (128x128 u8, tileable
fractal gradient noise) and blue.bin (64x64 u8 blue-noise ranks, for dithering)."""
import sys
from pathlib import Path
import numpy as np

out = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
rng = np.random.default_rng(7)


def perlin(n, cells):
    ang = rng.uniform(0, 2 * np.pi, (cells, cells))
    gx, gy = np.cos(ang), np.sin(ang)
    p = np.arange(n) * cells / n
    i = p.astype(int); f = p - i
    X, Y = np.meshgrid(f, f); I, J = np.meshgrid(i, i)
    s = lambda t: t * t * t * (t * (t * 6 - 15) + 10)
    def g(a, b):
        jj, ii = (J + b) % cells, (I + a) % cells
        return gx[jj, ii] * (X - a) + gy[jj, ii] * (Y - b)
    u, v = s(X), s(Y)
    return (g(0, 0) * (1 - u) + g(1, 0) * u) * (1 - v) + (g(0, 1) * (1 - u) + g(1, 1) * u) * v


n = sum(perlin(128, 4 * 2 ** o) * 0.56 ** o for o in range(5))
n = (n - n.mean()) / n.std()
(out / "noise.bin").write_bytes(np.clip(np.round(128 + n * 45), 0, 255).astype(np.uint8).tobytes())

# Void-and-cluster (Ulichney), Gaussian energy on a torus.
S = 64
d = np.minimum(np.arange(S), S - np.arange(S))
kernel = np.exp(-(d[:, None] ** 2 + d[None, :] ** 2) / (2 * 1.5 ** 2))
k = lambda y, x: np.roll(np.roll(kernel, y, 0), x, 1)
at = lambda i: divmod(int(i), S)
pattern = np.zeros((S, S), bool); energy = np.zeros((S, S))
for i in rng.choice(S * S, S * S // 10, replace=False):
    pattern[at(i)] = True; energy += k(*at(i))
while True:
    c = at(np.argmax(np.where(pattern, energy, -np.inf))); pattern[c] = False; energy -= k(*c)
    v = at(np.argmin(np.where(pattern, np.inf, energy))); pattern[v] = True; energy += k(*v)
    if c == v: break
rank = np.zeros((S, S), int); ones = int(pattern.sum())
p, e = pattern.copy(), energy.copy()
for r in range(ones - 1, -1, -1):
    c = at(np.argmax(np.where(p, e, -np.inf))); p[c] = False; e -= k(*c); rank[c] = r
p, e = pattern.copy(), energy.copy()
for r in range(ones, S * S):
    v = at(np.argmin(np.where(p, np.inf, e))); p[v] = True; e += k(*v); rank[v] = r
(out / "blue.bin").write_bytes((rank * 256 // (S * S)).astype(np.uint8).tobytes())
