"""Compare close-up GPU work and exact pixels using a release NARM and its NARMCC_MAP.

Run from programs/car_sim with the same PYTHONPATH as check_city.py.
Use the same sequence of views in each run. The normal camera, renderer
and physics run between samples. --replay runs the Nano GPU oracle.
"""
import argparse
from pathlib import Path
import struct
import subprocess

from play_car_sim import ROOT, Player

OUT = ROOT / "build/car_sim/close"
JOINTS, STRIDE = 19, 56  # cs_human.tch, including the held item particles
# x, z, yaw (radians), pitch
VIEWS = {
    "door": (-26.23, 13.32, 0.12, -0.025),
    "flush": (-26.0, 13.48, 0, -0.04),
    "edge": (-25, 13.14, 0, -0.05),
    "glass": (-21, 13.12, 0, -0.04),
    "pier": (-12.57, 13.33, 0, -0.05),
    "divider": (-32, 26.68, 0, 0),
    "lobby": (-26, 16.3, 0, 0),
    "down": (-26, 17.0, 0, 1.38),
    "shop": (35, -41.95, 0, -0.055),
    "wall": (39, -41.91, 0.32, -0.06),
    "car": (5.4, -23.05, 0, 0.48),
    "street": (-26, 0, 0, -0.06),
    "oblique": (-25.18, 12.44, -0.49, 0.16),
    "ceiling": (-27.0, 17.3, -0.52, -1.22),
    "jamb": (-26.85, 13.2, 0.29, 0.12),
    "swing": (-25.7, 13.1, -0.02, 0.02),
}
STREETS = {
    "avenue": (0.2, 20.2, 0.02, -0.04),
    "store": (15.9, -36.0, -0.66, 0.01),
    "sidewalk": (8.54, -12.65, -3.0, 0.12),
    "entrance": (-26, 0, 0, -0.06),
    "indoors": (-20.8, 20.3, -2.65, -0.03),
    "crossing": (1.2, -4.7, 0.89, -0.05),
}


def read_symbols(table):
    addresses = {}
    for line in table.read_text().splitlines():
        if line.startswith(("flash ", "prefer ")):
            kind, offset, name = line.split()[:3]
            base = 0x100000 if kind == "flash" else 0x20000000
            addresses[name] = base + int(offset, 16)
        if line.startswith(("data ", "fdata ")):
            kind, offset, name, size = line.split()[:4]
            if name == "csBody":
                assert int(size) == JOINTS * STRIDE, "update the CsJoint layout in pose()"
            base = 0x2000000 if kind == "data" else 0x20040000
            addresses[name] = base + int(offset, 16)
    return addresses


def count_render(p, symbols, name):
    """Measure one frame of CPU scene generation and binning before submission."""
    from unicorn import UC_HOOK_BLOCK
    first, last = symbols["cs_render"], symbols["gpu_draw_submit_frame"]
    active = False
    instructions = 0
    blocks = {}

    def enter(cpu, address, size, _):
        nonlocal active, instructions
        if address == first:
            active = True
        if address == last:
            active = False
        if not active:
            return
        key = (address, size)
        if key not in blocks:
            # Thumb-2 encodes a 32-bit instruction with one of three
            # prefixes in the first halfword. All other opcodes use 16 bits.
            code = cpu.mem_read(address, size)
            i = count = 0
            while i < size:
                i += 4 if code[i+1] >= 0xe8 else 2
                count += 1
            blocks[key] = count
        instructions += blocks[key]

    hook = p.uc.hook_add(UC_HOOK_BLOCK, enter)
    p.uc.ctl_flush_tb()
    yield
    p.uc.hook_del(hook)
    p.uc.ctl_flush_tb()
    assert instructions and not active, "missing render/submit boundaries"
    print(f"{name:10s} render and bin {instructions:9,d} Thumb instructions", flush=True)


def pose(p, symbols, x, z, yaw, pitch, rotate=False):
    from math import atan2, cos, sin
    start = symbols["csBody"]
    x0, y0, z0 = struct.unpack("<3f", p.uc.mem_read(start, 12))
    if rotate:
        fx, fz = (struct.unpack("<f", p.uc.mem_read(symbols[k], 4))[0]
                  for k in ("csHumanFx", "csHumanFz"))
        delta = yaw - atan2(fx, fz)
    for i in range(JOINTS):
        address = start + i * STRIDE
        u, v, w = struct.unpack("<3f", p.uc.mem_read(address, 12))
        if rotate:
            dx, dz = u-x0, w-z0
            u = x0 + dx*cos(delta) + dz*sin(delta)
            w = z0 + dz*cos(delta) - dx*sin(delta)
        p.uc.mem_write(address, struct.pack("<3f", x + u - x0, 0.92 + v - y0, z + w - z0))
        p.uc.mem_write(address + 24, bytes(12))
    for name, value in (("csHumanFx", sin(yaw)), ("csHumanFz", cos(yaw)), ("csHumanPitch", pitch)):
        p.uc.mem_write(symbols[name], struct.pack("<f", value))


def run(args):
    symbols = read_symbols(args.map)
    frames = {}

    def play(p):
        yield from p.wait(5)
        yield from p.tap("ESC")
        yield from p.click(576, 20)
        yield from p.click(471, 318)
        yield from p.wait(6)
        if args.streets:
            yield from p.tap("1")
            yield from p.wait(18)  # let the change of weapon settle
        for name in args.views:
            pose(p, symbols, *(STREETS if args.streets else VIEWS)[name], rotate=args.streets)
            if name == "swing":
                yield from p.wait(4)
                yield from p.tap("E")
            yield from p.wait(11 if args.streets else 3)
            # Sparse replays omit intervening presents. Make the sampled
            # frame self-contained so SKIP cannot inherit stale sky tiles.
            p.uc.mem_write(symbols["gdDrawnKnown"], bytes(8))
            if args.count:
                yield from count_render(p, symbols, name)
            else:
                yield
            yield
            frames[len(p.frames)-1] = name
        yield from p.wait(2)

    game = Player(play)
    assert game.run(args.binary) == 0
    assert list(frames.values()) == args.views
    assert all(not f["again"] and f["passes"] <= 1 for f in game.frames)
    args.out.mkdir(parents=True, exist_ok=True)
    # Preserve the physical target alternation for the GPU oracle.
    shown = []
    for i in frames:
        if (i - len(shown)) % 2:
            shown.append(i-1)
        shown.append(i)
    data = bytearray(0x800000)
    i = 0
    trace = bytearray()
    for cmd, payload in game.commands:
        if cmd in (3, 0x10B):
            offset, = struct.unpack_from("<I", payload)
            data[offset:offset + len(payload)-4] = payload[4:]
        if i in shown or (cmd in (3, 0x10B) and offset >= 0x2e0000):
            trace.extend(struct.pack("<II", cmd, len(payload)) + payload)
        if cmd == 4:
            descriptor, = struct.unpack("<I", payload)  # The two banks take turns.
        if cmd != 7:
            continue
        if i in frames:
            table = struct.unpack_from("<600I", data, descriptor + 32)
            counts = table[1::2]
            refs = sum(counts)
            indices = struct.unpack_from(f"<{refs}I", data, descriptor + 4096)
            assert game.frames[i]["passes"] == 1
            size = game.frames[i]["bytes"]
            print(f"{frames[i]:10s} refs {refs:5d}  referenced records {len(set(indices)):4d}  "
                  f"busiest tile {max(counts):3d}  upload {size:6d} bytes", flush=True)
        i += 1
    if args.replay:
        path = args.out / "frames.gdcmd"
        path.write_bytes(trace)
        subprocess.run([str(args.replay), str(path), str(args.out)], check=True)
        for index, name in frames.items():
            raw = (args.out / f"frame{shown.index(index)}.raw").read_bytes()
            assert len(raw) == 640 * 480 * 2
            (args.out / (name + ".rgb565")).write_bytes(raw)
            if args.reference:
                previous = (args.reference / (name + ".rgb565")).read_bytes()
                assert raw == previous, f"{name} changed pixels"
        print(f"PASS {len(frames)} views" + (" matched exactly" if args.reference else ""))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "programs/car_sim.narm")
    parser.add_argument("--map", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--replay", type=Path)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--count", action="store_true", help="count Thumb instructions during rendering")
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--views", nargs="+", choices=VIEWS, default=list(VIEWS))
    selection.add_argument("--streets", action="store_true", help="Run street and interior views with the rifle")
    opts = parser.parse_args()
    if opts.streets:
        opts.views = list(STREETS)
    if opts.reference and (not opts.replay or opts.out.resolve() == opts.reference.resolve()):
        parser.error("--reference requires --replay and a separate output directory")
    run(opts)
