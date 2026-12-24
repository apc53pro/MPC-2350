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
import argparse, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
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


def build_assets(pack):
    images, texts = {}, {}
    whole = lambda name: encode(*pack.image(name)[2:])
    for name in ('gui/background.png', 'mob/char.png', 'item/chest.png', 'item/largechest.png', 'item/sign.png',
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
    chest = pack.image('gui/container.png')
    for rows in (3, 6):
        images[f'mc10/ui/chest{rows}'] = encode(*stack(crop(chest, 0, 0, 176, rows * 18 + 17), crop(chest, 0, 126, 176, 96)))
    gui, icons = pack.image('gui/gui.png'), pack.image('gui/icons.png')
    images['mc10/ui/hotbar'] = encode(*crop(gui, 0, 0, 182, 22))
    images['mc10/ui/selection'] = encode(*crop(gui, 0, 22, 24, 22))
    images['mc10/ui/icons'] = encode(*crop(icons, 0, 0, 88, 54))
    images['mc10/ui/bar_empty'] = encode(*crop(icons, 0, 64, 182, 5))
    images['mc10/ui/bar_full'] = encode(*crop(icons, 0, 69, 182, 5))

    # 256 tiles of 16x16 one below the other: tile t starts at row 16*t.
    for name, sheet in (('terrain', 'terrain.png'), ('items', 'gui/items.png')):
        image, tiles = pack.image(sheet), ([], [])
        assert image[:2] == (256, 256)
        for t in range(256): tiles = stack(tiles, crop(image, t % 16 * 16, t // 16 * 16, 16, 16))
        images['mc10/tiles/' + name] = encode(*tiles)

    # BlockGrass.getBlockColor: ColorizerGrass.getGrassColor(0.5, 1.0). The
    # grass top, tall grass, fern and leaves tiles of the atlas are tinted.
    grass = pack.image('misc/grasscolor.png')[2][127][127]
    texts['mc10/grass_color'] = struct.pack('<I', grass)
    w, h, rows, bits = pack.image('terrain.png')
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
    a = ap.parse_args()
    data, n = build_assets(Pack(a.assets or a.game / 'assets565.mc10'))
    (a.game / 'flash565.mc10').write_bytes(data)
    print(f'flash565.mc10: {n} assets, {len(data)} bytes')
    data, shapes, quads = build_blocks((a.game / 'blocks10.dat').read_bytes())
    (a.game / 'blocksflash.dat').write_bytes(data)
    print(f'blocksflash.dat: {shapes} shapes from {quads} quads, all verified, {len(data)} bytes')


if __name__ == '__main__':
    main()
