#!/usr/bin/env python3
"""Build the constant data that is embedded in the MC10 program (read from flash).

    python tools/mc10_flash_pack.py --assets MC10/assets565.mc10 [--game MC10]

Reads the RGB565 asset pack (mc10_asset_pack.py) and blocks10.dat
(convert_block_meshes.py), and writes, beside them:

  flash565.mc10    the assets the game uses, in the asset pack format. Whole
                   sheets are cut into the pieces that are drawn, so each
                   piece is used where it lies: container panels, HUD parts,
                   16x16 tiles, and the terrain atlas with its grass tint.
                   Every image carries a mask (all ones when opaque).
  blocksflash.dat  blocks10.dat without its repeats: 34,809 shapes share 1,615
                   quads. A shape is found by table lookup, without searching.

blocksflash.dat, little endian u32 unless noted:
  "MCBF", version 1, shape count D, run count R, list count L, quad count Q, 0, 0
  256 x {first shape, metadata count << 16 | variant count}   by block id
  R x   {first list entry | quads << 16}
  Q x   24 words, as in blocks10.dat
  D x   u16 run (65535: no such shape), [first + metadata * variants + variant]
  L x   u16 quad
Every shape is compared with blocks10.dat before the file is written.
"""
import argparse, math, os, random, struct, sys
from pathlib import Path
from zipfile import ZipFile
sys.path.insert(0, str(Path(__file__).resolve().parent))
import mc10_item_names
from mc10_asset_pack import HEADER, KIND_IMAGE, KIND_TEXT, FLAG_MASK, MAGIC, RECORD, RGB565_VERSION, align4, fnv1a32


class Pack:
    def __init__(self, path):
        self.raw = path.read_bytes()
        magic, version, count, size, at, _, self.source_crc, _ = HEADER.unpack_from(self.raw)
        if magic != MAGIC or version != RGB565_VERSION or size != RECORD.size:
            raise SystemExit(f'{path}: not an RGB565 asset pack')
        self.records = {r[0]: r for r in (RECORD.unpack_from(self.raw, at + i * size) for i in range(count))}

    def data(self, name):
        r = self.records[fnv1a32(name)]
        return self.raw[r[5]:r[5] + r[6]]

    def image(self, name):
        """width, height, rows of pixels, rows of mask bits"""
        _, kind, w, h, _, at, n, mask_at, mask_n, _ = self.records[fnv1a32(name)]
        assert kind == KIND_IMAGE and n == align4(w) * h * 2, name
        px = struct.unpack_from(f'<{align4(w) * h}H', self.raw, at)
        words = struct.unpack_from(f'<{mask_n // 4}I', self.raw, mask_at) if mask_n else None
        bit = lambda i: 1 if words is None else words[i >> 5] >> (31 - (i & 31)) & 1
        return (w, h, [list(px[y * align4(w):y * align4(w) + w]) for y in range(h)],
                [[bit(y * w + x) for x in range(w)] for y in range(h)])


def encode(rows, bits):
    w, h = len(rows[0]), len(rows)
    data = b''.join(struct.pack(f'<{w}H', *r) + b'\0' * ((align4(w) - w) * 2) for r in rows)
    words = [0] * ((w * h + 31) // 32)
    for i, b in enumerate(b for r in bits for b in r):
        words[i >> 5] |= b << (31 - (i & 31))
    return w, h, data, struct.pack(f'<{len(words)}I', *words)


def crop(image, x, y, w, h):
    assert x + w <= image[0] and y + h <= image[1]
    return [r[x:x + w] for r in image[2][y:y + h]], [r[x:x + w] for r in image[3][y:y + h]]


def stack(a, b):
    return a[0] + b[0], a[1] + b[1]


def gray565(v):
    return (v * 31 + 127) // 255 << 11 | (v * 63 + 127) // 255 << 5 | (v * 31 + 127) // 255


def build_blends(jar, images, pack):
    """What blending needs from the pictures' alpha, which the RGB565 pack does
    not keep. Read from the owner's minecraft jar."""
    import io
    from PIL import Image
    from PIL import Image
    with ZipFile(jar) as z:
        picture = lambda name: Image.open(io.BytesIO(z.read(name))).convert('RGBA')
        gui, shadow, blur = picture('gui/gui.png'), picture('misc/shadow.png'), picture('misc/pumpkinblur.png')
        glint, vignette, terrain = picture('misc/glint.png'), picture('misc/vignette.png'), picture('terrain.png')
    full = lambda rows: encode(rows, [[1] * len(r) for r in rows])
    # The hotbar and the selection: solid texels and translucent ones apart.
    sheet = pack.image('gui/gui.png')
    for name, x, y, w, h in (('hotbar', 0, 0, 182, 22), ('selection', 0, 22, 24, 22)):
        rows, _ = crop(sheet, x, y, w, h)
        alpha = [[gui.getpixel((x + i, y + j))[3] for i in range(w)] for j in range(h)]
        images[f'mc10/ui/{name}'] = encode(rows, [[int(a >= 250) for a in r] for r in alpha])
        images[f'mc10/ui/{name}_glass'] = encode(rows, [[int(25 < a < 250) for a in r] for r in alpha])
    # Black pictures that differ only in alpha: 1 - alpha multiplies the view.
    assert all(p[:3] == (0, 0, 0) for im in (shadow, blur) for p in im.getdata() if p[3])
    assert all(shadow.getpixel(p)[3] == 0 for i in range(64) for p in ((0, i), (63, i), (i, 0), (i, 63)))
    images['mc10/shadow'] = full([[gray565(255 - shadow.getpixel((x, y))[3]) for x in range(64)] for y in range(64)])
    half = blur.getchannel('A').resize((128, 128), Image.BOX)
    images['mc10/pumpkinblur'] = full([[gray565(255 - half.getpixel((x, y))) for x in range(128)] for y in range(128)])
    # The glint's square (SRC_COLOR, ONE), filtered between texels as the
    # source samples it, with wrapped edges. Its channels are equal.
    g = lambda x, y: glint.getpixel((x % 64, y % 64))[0]
    rows = []
    for y in range(128):
        rows.append([])
        for x in range(128):
            u, v = (x + .5) / 2 - .5, (y + .5) / 2 - .5
            i, j = int(u // 1), int(v // 1); a, b = u - i, v - j
            c = (g(i, j) * (1 - a) + g(i + 1, j) * a) * (1 - b) + (g(i, j + 1) * (1 - a) + g(i + 1, j + 1) * a) * b
            rows[-1].append(gray565(int(c * c / 255 + .5)))
    images['mc10/glint'] = full(rows)
    # Nine by seven samples of the smooth vignette, edges included.
    im = vignette.convert('L')
    images['mc10/vignette'] = full([[gray565(im.getpixel((min(255, x * 32), min(255, round(y * 256 / 6))))) for x in range(9)] for y in range(7)])
    # Cracks: 2 * tile, where that darkens and the alpha test (0.1) passes.
    rows, bits = [], []
    for y in range(160):
        px = [terrain.getpixel((y // 16 * 16 + x, 240 + y % 16)) for x in range(16)]
        rows.append([gray565(min(255, 2 * p[0])) for p in px]); bits.append([int(p[3] > 25 and p[0] < 128) for p in px])
    images['mc10/cracks'] = encode(rows, bits)


def build_weather(jar, images):
    """Particles, explosion and arrows, whose alpha is all or nothing, then the drops
    of rain and flakes of snow. Of those two pictures 97 of 100 pixels are
    empty and cost the GPU as much as the others, so what falls is laid
    closer together in narrow strips (weather_strips)."""
    import io
    from PIL import Image
    with ZipFile(jar) as z:
        for name, path, least in (('mc10/particles', 'particles.png', 128), ('mc10/explosion', 'misc/explosion.png', 128),
                                  ('item/arrows.png', 'item/arrows.png', 128)):
            im = Image.open(io.BytesIO(z.read(path))).convert('RGBA')
            px = [[im.getpixel((x, y)) for x in range(im.width)] for y in range(im.height)]
            assert all(p[3] in (0, 255) for r in px for p in r), name
            images[name] = encode([[p[0] >> 3 << 11 | p[1] >> 2 << 5 | p[2] >> 3 for p in r] for r in px],
                                  [[int(p[3] >= least) for p in r] for r in px])
        for name, wide, least in (('rain', 1, 48), ('snow', 2, 128)):
            im = Image.open(io.BytesIO(z.read(f'environment/{name}.png'))).convert('RGBA')
            images['mc10/' + name] = weather_strips(im, wide, least)


def weather_strips(im, wide, least):
    """256x8, up is to the right: the GPU reads a row of a texture fast and
    walks up a strip. The picture's vertical runs of pixels, moved into two
    strips `wide` texels across, in as many ways as there is room for."""
    import random
    rng = random.Random(10); w, h = im.size; there = lambda x, y: im.getpixel((x, y % h))[3] >= least
    runs = []
    for x in range(w):
        for y in range(h):
            if there(x, y) and not there(x, y - 1):
                run = []
                while there(x, y + len(run)): run.append(im.getpixel((x, (y + len(run)) % h)))
                runs.append(run)
    rows, bits = [[0] * 8 for _ in range(h)], [[0] * 8 for _ in range(h)]
    count = 2 * wide
    for first in range(0, 8, count):
        for run in sorted(runs, key=len, reverse=True):
            fill = [sum(bits[y][first + c] for y in range(h)) for c in range(count)]
            for gap in [1] * 400 + [0] * 4000:
                c, y = min(rng.sample(range(count), min(2, count)), key=lambda c: fill[c]), rng.randrange(h)
                if not any(bits[(y + i) % h][first + c] for i in range(-gap, len(run) + gap)): break
            else: raise SystemExit('no room for the drops')
            for i, p in enumerate(run):
                rows[(y + i) % h][first + c] = p[0] >> 3 << 11 | p[1] >> 2 << 5 | p[2] >> 3; bits[(y + i) % h][first + c] = 1
    turned = lambda a: [list(c) for c in zip(*a)]
    return encode(turned(rows), turned(bits))


def flames(seed):
    """TextureFlamesFX after 200 ticks: 16 rows of (r, g, b, alpha 0/255)."""
    rnd = random.Random(seed).random
    now, nxt = [0.0] * 320, [0.0] * 320
    for _ in range(200):
        for x in range(16):
            for y in range(20):
                n, v = 18, now[x + (y + 1) % 20 * 16] * 18
                for i in range(x - 1, x + 2):
                    for j in range(y, y + 2):
                        if 0 <= i < 16 and j < 20: v += now[i + j * 16]
                        n += 1
                nxt[x + y * 16] = v / (n * 1.06) if y < 19 else rnd() * rnd() * rnd() * 4 + rnd() * .1 + .2
        now, nxt = nxt, now
    out = []
    for v in now[:256]:
        v = min(1.0, max(0.0, v * 1.8))
        out.append((int(v * 155 + 100), int(v * v * 255), int(v ** 10 * 255), 0 if v < .5 else 255))
    return [out[y * 16:y * 16 + 16] for y in range(16)]


def portals():
    """TexturePortalFX: its 32 pictures, 16 rows of (r, g, b, alpha), in the
    source's 32-bit floats and with its table of sines."""
    f32 = lambda x: struct.unpack('<f', struct.pack('<f', x))[0]
    sin = lambda x: f32(math.sin((int(f32(x * f32(10430.378))) & 65535) * math.pi * 2 / 65536))
    pi, tenth, seed, out = f32(math.pi), f32(.1), (100 ^ 0x5DEECE66D) & (1 << 48) - 1, []
    for frame in range(32):
        rows = [[None] * 16 for _ in range(16)]
        turn = f32(f32(frame / 32 * pi) * 2)
        for x in range(16):
            for y in range(16):
                v = 0.0
                for k in range(2):
                    a, b = (x - k * 8) / 8, (y - k * 8) / 8
                    a, b = (a + 2 if a < -1 else a - 2 if a >= 1 else a), (b + 2 if b < -1 else b - 2 if b >= 1 else b)
                    d = a * a + b * b
                    t = f32(f32(math.atan2(b, a)) + f32(f32(turn - d * 10) + k * 2) * (k * 2 - 1))
                    v = f32(v + f32(f32(f32(sin(t) + 1) / 2) / (d + 1)) * .5)
                seed = seed * 0x5DEECE66D + 11 & (1 << 48) - 1  # java.util.Random.nextFloat
                v = f32(v + f32((seed >> 24) / (1 << 24) * tenth))
                w = f32(v * v)
                rows[y][x] = (int(f32(f32(w * 200) + 55)), int(f32(f32(f32(w * v) * v) * 255)),
                              int(f32(f32(v * 100) + 155)), int(f32(f32(v * 100) + 155)))
        out.append(rows)
    return out


def live_terrain(pack):
    """terrain.png with one frame of the pictures that the game computes over
    its placeholders (fire: tiles 31 and 47; portal: tile 14)."""
    w, h, rows, bits = pack.image('terrain.png')
    for tile, picture in ((31, flames(31)), (47, flames(47)), (14, portals()[0])):
        for y, line in enumerate(picture):
            for x, (r, g, b, a) in enumerate(line):
                rows[tile // 16 * 16 + y][tile % 16 * 16 + x] = r >> 3 << 11 | g >> 2 << 5 | b >> 3
                bits[tile // 16 * 16 + y][tile % 16 * 16 + x] = int(a > 25)
    return w, h, rows, bits


def build_assets(pack, jar):
    images, texts = {}, {}
    whole = lambda name: encode(*pack.image(name)[2:])
    for name in ('gui/background.png', 'mob/char.png', 'item/chest.png', 'item/largechest.png', 'item/sign.png',
                 'mob/pig.png', 'mob/saddle.png', 'mob/sheep.png', 'mob/sheep_fur.png', 'mob/cow.png', 'mob/chicken.png',
                 'mob/zombie.png', 'mob/creeper.png', 'mob/skeleton.png', 'mob/spider.png', 'mob/spider_eyes.png', 'armor/power.png',
                 'mc10/title/logo_310x44', 'mc10/title/logo_rare_310x44', 'mc10/options/slider_knob_8x20',
                 *(f'mc10/menu/button_{w}x20_{s}' for w in (200, 150, 98, 70) for s in ('disabled', 'normal', 'hover')),
                 *(f'armor/{m}_{l}.png' for m in ('cloth', 'chain', 'iron', 'diamond', 'gold') for l in (1, 2))):
        images[name] = whole(name)
    for name in ('mc10/font/default_metrics', 'mc10/menu/labels', 'mc10/menu/splashes',
                 'mc10/select_world/labels', 'mc10/options/labels'):
        texts[name] = pack.data(name)
    font = pack.records[fnv1a32('font/default.png')]
    texts['mc10/font/mask'] = pack.raw[font[7]:font[7] + font[8]]

    # GuiInventory, GuiCrafting, GuiFurnace and GuiChest panels. GuiChest draws
    # the top rows*18+17 rows of its sheet and the bottom 96 rows below them.
    for name, sheet in (('player', 'inventory'), ('workbench', 'crafting'), ('furnace', 'furnace')):
        images['mc10/ui/' + name] = encode(*crop(pack.image(f'gui/{sheet}.png'), 0, 0, 176, 166))
    images['mc10/ui/furnace_strip'] = encode(*crop(pack.image('gui/furnace.png'), 176, 0, 24, 31))
    # GuiContainerCreative: the panel and its scroll knob.
    images['mc10/ui/creative'] = encode(*crop(pack.image('gui/allitems.png'), 0, 0, 176, 208))
    images['mc10/ui/creative_knob'] = encode(*crop(pack.image('gui/allitems.png'), 0, 208, 16, 16))
    chest = pack.image('gui/container.png')
    for rows in (3, 6):
        images[f'mc10/ui/chest{rows}'] = encode(*stack(crop(chest, 0, 0, 176, rows * 18 + 17), crop(chest, 0, 126, 176, 96)))
    build_blends(jar, images, pack)
    build_weather(jar, images)
    icons = pack.image('gui/icons.png')
    images['mc10/ui/icons'] = encode(*crop(icons, 0, 0, 88, 54))
    images['mc10/ui/bar_empty'] = encode(*crop(icons, 0, 64, 182, 5))
    images['mc10/ui/bar_full'] = encode(*crop(icons, 0, 69, 182, 5))

    # 256 tiles of 16x16 one below the other: tile t starts at row 16*t.
    for name, sheet in (('terrain', 'terrain.png'), ('items', 'gui/items.png')):
        image, tiles = live_terrain(pack) if name == 'terrain' else pack.image(sheet), ([], [])
        assert image[:2] == (256, 256)
        for t in range(256): tiles = stack(tiles, crop(image, t % 16 * 16, t // 16 * 16, 16, 16))
        images['mc10/tiles/' + name] = encode(*tiles)

    # BlockGrass.getBlockColor: ColorizerGrass.getGrassColor(0.5, 1.0). The
    # grass top, tall grass, fern and leaves tiles of the atlas are tinted.
    grass = pack.image('misc/grasscolor.png')[2][127][127]
    # TexturePortalFX: all 32 pictures, RGB565.
    texts['mc10/portal'] = b''.join(struct.pack('<256H', *(r >> 3 << 11 | g >> 2 << 5 | b >> 3 for line in f for r, g, b, _ in line))
                                    for f in portals())
    texts['mc10/grass_color'] = struct.pack('<I', grass)
    # TextureWatchFX: misc/dial.png as ARGB, then how bright each pixel of the
    # clock's icon shows it (its purple pixels), 0 where the icon stays.
    from PIL import Image
    with ZipFile(jar) as z:
        dial = Image.open(z.open('misc/dial.png')).convert('RGBA')
        sheet = Image.open(z.open('gui/items.png')).convert('RGBA')
    dial = [dial.getpixel((i % 16, i // 16)) for i in range(256)]
    clock = [sheet.getpixel((96 + i % 16, 64 + i // 16)) for i in range(256)]
    texts['mc10/dial'] = struct.pack('<256I', *(a << 24 | r << 16 | g << 8 | b for r, g, b, a in dial)) + \
        bytes(r if r == b and g == 0 else 0 for r, g, b, a in clock)
    texts['mc10/item_names'] = mc10_item_names.build(jar.parent)
    w, h, rows, bits = live_terrain(pack)
    tr, tg, tb = grass >> 11, grass >> 5 & 63, grass & 31
    for y in range(256):
        for x in range(256):
            if (x < 16 and y < 16) or (96 <= x < 128 and 32 <= y < 48) or (128 <= x < 144 and 48 <= y < 64):
                c = rows[y][x]
                rows[y][x] = (((c >> 11) * tr + 15) // 31 << 11 | ((c >> 5 & 63) * tg + 31) // 63 << 5
                              | ((c & 31) * tb + 15) // 31)
    images['mc10/terrain'] = encode(rows, bits)

    names = sorted([*images, *texts])
    hashes = [fnv1a32(n) for n in names]
    assert len(set(hashes)) == len(names), 'name hash collision'
    at = align4(HEADER.size + len(names) * RECORD.size)
    records, payload = b'', b''
    for name, value in zip(names, hashes):
        if name in images:
            w, h, data, mask = images[name]
            data += b'\0' * (-len(data) % 4)
            records += RECORD.pack(value, KIND_IMAGE, w, h, FLAG_MASK, at + len(payload), len(data),
                                   at + len(payload) + len(data), len(mask), 0)
            payload += data + mask
        else:
            data = texts[name]
            records += RECORD.pack(value, KIND_TEXT, 0, 0, 0, at + len(payload), len(data), 0, 0, 0)
            payload += data + b'\0' * (-len(data) % 4)
    header = HEADER.pack(MAGIC, RGB565_VERSION, len(names), RECORD.size, HEADER.size, at, pack.source_crc, 0)
    return header + records + payload, len(names)


def build_blocks(raw):
    assert raw[:8] == b'MCBM10\0\0'
    count = struct.unpack_from('<I', raw, 12)[0]
    shapes = {}
    for i in range(count):
        key, at, n = struct.unpack_from('<III', raw, 32 + i * 12)
        shapes[key] = tuple(raw[at + q * 96:at + q * 96 + 96] for q in range(n & 65535))
    size = {}
    for key in shapes:
        m, v = size.get(key >> 24, (0, 0))
        size[key >> 24] = max(m, (key >> 20 & 15) + 1), max(v, (key & 0xfffff) + 1)
    ids, dense = [(0, 0)] * 256, []
    for i, (m, v) in sorted(size.items()):
        ids[i] = len(dense), m << 16 | v
        dense += [65535] * (m * v)
    quads, runs, listing, table = {}, {}, [], []
    for key, shape in sorted(shapes.items()):
        if shape not in runs:
            runs[shape] = len(table)
            table.append(len(listing) | len(shape) << 16)
            listing += [quads.setdefault(q, len(quads)) for q in shape]
        first, sizes = ids[key >> 24]
        dense[first + (key >> 20 & 15) * (sizes & 65535) + (key & 0xfffff)] = runs[shape]
    assert len(listing) < 65536 and len(table) < 65535 and len(quads) < 65536
    out = struct.pack('<4s7I', b'MCBF', 1, len(dense), len(table), len(listing), len(quads), 0, 0)
    out += b''.join(struct.pack('<II', *e) for e in ids) + struct.pack(f'<{len(table)}I', *table)
    out += b''.join(quads) + struct.pack(f'<{len(dense)}H', *dense) + struct.pack(f'<{len(listing)}H', *listing)
    check_blocks(out, shapes)
    return out + b'\0' * (-len(out) % 4), len(shapes), len(quads)


def check_blocks(out, shapes):
    """Every shape reads back from the packed bytes alone; nothing else is present."""
    _, _, d, r, l, q, _, _ = struct.unpack_from('<4s7I', out)
    runs_at = 32 + 2048; quads_at = runs_at + r * 4; dense_at = quads_at + q * 96; list_at = dense_at + d * 2
    present = sum(run != 65535 for run in struct.unpack_from(f'<{d}H', out, dense_at))
    assert present == len(shapes) and len(out) == list_at + l * 2
    for key, shape in shapes.items():
        first, sizes = struct.unpack_from('<II', out, 32 + (key >> 24) * 8)
        run = struct.unpack_from('<H', out, dense_at + 2 * (first + (key >> 20 & 15) * (sizes & 65535) + (key & 0xfffff)))[0]
        start = struct.unpack_from('<I', out, runs_at + run * 4)[0]
        ids = struct.unpack_from(f'<{start >> 16}H', out, list_at + (start & 65535) * 2)
        assert tuple(out[quads_at + i * 96:quads_at + i * 96 + 96] for i in ids) == shape, hex(key)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', type=Path, default=Path(__file__).resolve().parents[1] / 'MC10')
    ap.add_argument('--assets', type=Path)
    ap.add_argument('--jar', type=Path, default=Path(os.environ.get('APPDATA', '')) / '.minecraft/versions/1.0/1.0.jar')
    a = ap.parse_args()
    data, n = build_assets(Pack(a.assets or a.game / 'assets565.mc10'), a.jar)
    (a.game / 'flash565.mc10').write_bytes(data)
    print(f'flash565.mc10: {n} assets, {len(data)} bytes')
    data, shapes, quads = build_blocks((a.game / 'blocks10.dat').read_bytes())
    (a.game / 'blocksflash.dat').write_bytes(data)
    print(f'blocksflash.dat: {shapes} shapes from {quads} quads, all verified, {len(data)} bytes')


if __name__ == '__main__':
    main()
