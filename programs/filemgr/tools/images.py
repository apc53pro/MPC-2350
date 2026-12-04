import io, math
from PIL import Image
def make(w, h):
    img = Image.new('RGB', (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            sky = y < h * 0.6
            r = int(255 * (1 - y / h)) if sky else 40 + (x * 3) % 60
            g = int(120 + 100 * y / h) if sky else 140 + (y % 30)
            b = 230 if sky else 60
            if (x - w * 0.7) ** 2 + (y - h * 0.3) ** 2 < (h * 0.12) ** 2: r, g, b = 255, 210, 60
            px[x, y] = (r, g, b)
    return img
def bmp():
    b = io.BytesIO(); make(160, 120).save(b, 'BMP'); return b.getvalue()
def png():
    b = io.BytesIO(); make(300, 200).save(b, 'PNG'); return b.getvalue()
