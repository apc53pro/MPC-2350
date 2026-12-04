import sys, struct, json
from pathlib import Path
from PIL import Image
d = Path(sys.argv[1]); meta = json.loads(Path(sys.argv[2]).read_text()) if len(sys.argv) > 2 else None
for raw in sorted(d.glob('frame*.raw'), key=lambda p: int(p.stem[5:])):
    data = raw.read_bytes()
    img = Image.new('RGB', (640, 480))
    px = img.load()
    for i in range(640 * 480):
        v = data[2*i] | data[2*i+1] << 8
        px[i % 640, i // 640] = ((v >> 11) << 3 | (v >> 13), ((v >> 5) & 63) << 2 | ((v >> 9) & 3), (v & 31) << 3 | ((v >> 2) & 7))
    img.save(raw.with_suffix('.png'))
    raw.unlink()
