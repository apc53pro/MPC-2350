"""Check the Nano GPU pack's RGB565 byte order, masks and source provenance."""
import argparse
from io import BytesIO
from pathlib import Path
import struct
import sys

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from mc10_asset_pack import (HEADER, RECORD, ResourceSource, default_jar,
                             default_resources, fnv1a32, pack_image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pack", type=Path)
    args = parser.parse_args()
    sample = Image.new("RGBA", (3, 1))
    sample.putdata([(15, 47, 63, 255), (87, 123, 231, 0), (255, 255, 255, 128)])
    data, mask = pack_image(sample, pixel_bytes=2)
    assert struct.unpack("<4H", data) == (0x0967, 0x53dc, 0xffff, 0)
    assert struct.unpack("<I", mask) == (0xa0000000,)

    data = args.pack.read_bytes()
    magic, version, count, stride, directory, _, _, _ = HEADER.unpack_from(data)
    assert (magic, version, stride) == (b"MCA1", 2, RECORD.size)
    terrain = next(r for r in (RECORD.unpack_from(data, directory + stride*i) for i in range(count))
                   if r[0] == fnv1a32("terrain.png"))
    assert terrain[2:4] == (256, 256)
    assert terrain[6] == 256 * 256 * 2
    source = ResourceSource(default_jar(), default_resources())
    try:
        with Image.open(BytesIO(source.read("terrain.png"))) as image:
            expected = [((r // 8) * 2048 + (g // 4) * 32 + b // 8)
                        for r, g, b, _ in image.convert("RGBA").get_flattened_data()]
    finally:
        source.close()
    assert list(struct.unpack_from("<65536H", data, terrain[5])) == expected
    print("PASS original terrain PNG -> 65,536 exact RGB565 texels, little-endian padding and mask")


if __name__ == "__main__":
    main()
