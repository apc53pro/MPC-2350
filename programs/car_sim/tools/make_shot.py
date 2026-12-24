"""Write the original short mono effect embedded in cs_audio.tch."""
from math import exp, pi, sin
from pathlib import Path
from random import Random
import struct


def make_shot():
    rng = Random(2350)
    rate = 20000
    out = []
    low = 0.0
    for i in range(3600):
        t = i / rate
        noise = rng.uniform(-1, 1)
        low += (noise - low) * 0.23
        # Crack, low descending thump, then a short noisy reflection.
        v = noise * exp(-t * 155) + low * 1.65 * exp(-t * 30)
        v += 0.8 * sin(2*pi*(96*t + 1.35*(1-exp(-110*t)))) * exp(-t*57)
        if i >= 530:
            v += out[i - 530] * 0.22
        out.append(v * min(1.0, (3599-i)/200))
    scale = 30800 / max(map(abs, out))
    return struct.pack("<3600h", *(round(scale*x) for x in out))


if __name__ == "__main__":
    (Path(__file__).resolve().parents[1] / "cs_shot.pcm").write_bytes(make_shot())
