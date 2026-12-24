"""What-if edits of a device_bench GPU trace, to size a GPU cost before changing
the engine. Writes a new .gdcmd for gpu_cost.exe. The edited frames are not
meant to look right; only their GPU cost matters.
  python tools/device_bench/trace_experiment.py in.gdcmd out.gdcmd --single-texture
  python tools/device_bench/trace_experiment.py in.gdcmd out.gdcmd --drop-kind 3
"""
import argparse
import collections
import struct

import gpu_records as gr


def read(path):
    data = open(path, "rb").read()
    at = 0
    out = []
    while at < len(data):
        cmd, size = struct.unpack_from("<II", data, at)
        out.append([cmd, bytearray(data[at + 8:at + 8 + size])])
        at += 8 + size
    return out


def write(path, cmds):
    with open(path, "wb") as f:
        for cmd, body in cmds:
            f.write(struct.pack("<II", cmd, len(body)) + bytes(body))


def dest(body):
    return struct.unpack_from("<I", body)[0]


def process(group, descriptor, args):
    """Edits one pass: the commands before its SUBMIT_PASS of `descriptor`."""
    heap = bytearray(0x800000)
    for c, b in group:
        if c in gr.UPLOADS:
            heap[dest(b):dest(b) + len(b) - 4] = b[4:]

    def word(at):
        return struct.unpack_from("<I", heap, at)[0]

    table = word(descriptor + 20)
    lists = {}
    for t in range(300):
        at, count = word(table + 8 * t), word(table + 8 * t + 4)
        lists[t] = (at, [word(at + 4 * i) for i in range(count)])
    records = sorted({gr.reference(r)[0] for _, refs in lists.values() for r in refs})
    # Address of every textured triangle's texture word. A record with a key/pitch
    # word gives its own texture's row pitch, so it keeps its texture.
    textured = [r + 4 * gr.texture_word(word(r)) for r in records
                if gr.kind(word(r)) == gr.TRIANGLE and word(r) & (gr.TEXTURED | gr.KEY) == gr.TEXTURED]
    if args.one_cached_texture:
        # Every textured triangle samples one 32x32 repeating texture (fits the cache).
        small = [word(at) for at in textured if gr.texture(word(at))[1:] == (32, 32)]
        for at in textured if small else ():
            struct.pack_into("<I", heap, at, small[0] | 3 << 29)
    if args.single_texture and textured:
        uses = collections.Counter(word(at) & (1 << 29) - 1 for at in textured)
        best = uses.most_common(1)[0][0]
        _, width, height = gr.texture(best)
        for at in textured:
            # Only into a texture at least as large, so every sample stays in range.
            _, w, h = gr.texture(word(at))
            if width >= w and height >= h:
                struct.pack_into("<I", heap, at, best | word(at) & 3 << 29)
    if args.drop_kind:
        for t, (at, refs) in lists.items():
            keep = [r for r in refs if gr.kind(word(gr.reference(r)[0])) not in args.drop_kind]
            struct.pack_into(f"<{len(keep)}I", heap, at, *keep)
            struct.pack_into("<II", heap, table + 8 * t, at if keep else 0, len(keep))
    for c, b in group:
        if c in gr.UPLOADS:
            b[4:] = heap[dest(b):dest(b) + len(b) - 4]
    return group


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--single-texture", action="store_true",
                    help="every textured triangle samples the most used texture")
    ap.add_argument("--one-cached-texture", action="store_true",
                    help="every textured triangle samples one repeating 32x32 texture")
    ap.add_argument("--drop-kind", type=int, action="append", default=[],
                    help="remove records of this kind from the tile lists")
    args = ap.parse_args()
    out, group = [], []
    for cmd, body in read(args.src):
        if cmd != 4:
            group.append([cmd, body])
            continue
        out += process(group, dest(body), args)
        out.append([cmd, body])
        group = []
    write(args.dst, out + group)


if __name__ == "__main__":
    main()
