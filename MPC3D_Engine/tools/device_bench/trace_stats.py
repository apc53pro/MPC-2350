"""Statistics of a device_bench GPU trace (.gdcmd): records, kinds, textures and
texture switches per tile list (each switch empties the GPU texture cache).
  python tools/device_bench/trace_stats.py out/bench/new/demo.gdcmd [--frame N]
"""
import argparse
import collections
import struct

import gpu_records as gr


def frames(path):
    data = open(path, "rb").read()
    heap = bytearray(0x800000)
    at = 0
    frame = []
    while at < len(data):
        cmd, size = struct.unpack_from("<II", data, at)
        body = data[at + 8:at + 8 + size]
        at += 8 + size
        if cmd in gr.UPLOADS:
            dest = struct.unpack_from("<I", body)[0]
            heap[dest:dest + size - 4] = body[4:]
        elif cmd == 4:
            frame.append(snapshot(heap, struct.unpack_from("<I", body)[0]))
        elif cmd == 7:
            yield frame
            frame = []


def snapshot(heap, pass_address):
    def word(at):
        return struct.unpack_from("<I", heap, at)[0]

    table = word(pass_address + 20)
    tiles = []
    for t in range(300):
        lst, count = word(table + 8 * t), word(table + 8 * t + 4)
        recs = []
        for i in range(count):
            r, _ = gr.reference(word(lst + 4 * i))
            header = word(r)
            tex = gr.texture(word(r + 4 * gr.texture_word(header)))[0] if header & gr.TEXTURED else None
            recs.append((r, gr.kind(header), tex))
        tiles.append(recs)
    return tiles


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--frame", type=int, default=-1)
    args = ap.parse_args()
    all_frames = list(frames(args.trace))
    passes = all_frames[args.frame]
    for p, tiles in enumerate(passes):
        records = set()
        kinds = collections.Counter()
        textures = collections.Counter()
        switches = refs = textured_refs = 0
        for recs in tiles:
            last = None
            for r, kind, tex in recs:
                refs += 1
                if r not in records:
                    records.add(r)
                    kinds[kind] += 1
                    textures[tex] += 1
                if tex is not None:
                    textured_refs += 1
                    if tex != last:
                        switches += 1
                    last = tex
        print(f"pass {p}: {len(records)} records {dict(kinds)}, {refs} refs ({textured_refs} textured), "
              f"{switches} texture binds in tile lists, {len(textures)} distinct textures")
        for tex, n in textures.most_common(12):
            print(f"   texture {tex if tex is None else hex(tex)}: {n} records")


if __name__ == "__main__":
    main()
