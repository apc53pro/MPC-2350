"""Expand 'addr executions size' block histograms into per-instruction counts."""
import sys, struct
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[5] / 'Compiler_For_NARM' / 'tools'))
import narm_image
img = open(sys.argv[1], 'rb').read(); image = narm_image.NarmImage(img)
segs = list(narm_image.code_segments(image, narm_image.harness_placement(image)).values())


def mem(a, n):
    for base, off, size in segs:
        if base <= a < base + size: return img[off + a - base:off + a - base + n]
    raise KeyError(hex(a))


h = {}
for line in open(sys.argv[2]):
    a, k, sz = line.split(); a = int(a, 16); k = int(k); sz = int(sz)
    try: code = mem(a, sz)
    except KeyError: continue
    i = 0
    while i < sz:
        hw = code[i] | (code[i + 1] << 8); h[a + i] = h.get(a + i, 0) + k
        i += 4 if (hw >> 11) in (0x1d, 0x1e, 0x1f) else 2
open(sys.argv[3], 'w').write(''.join(f'{a:x} {k}\n' for a, k in sorted(h.items())))
