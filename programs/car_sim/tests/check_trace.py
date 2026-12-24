"""Replay tracers at different depths in the spawn bay, then fire a real shot."""
import argparse
import os
import struct
from pathlib import Path
from unittest.mock import patch

import numpy as np

from play_car_sim import LEFT, ROOT, Player, build, pictures

YELLOW = 0xff4f  # RGB565 for the tracer's 0x79eaff BGR


def exercise(p, symbols):
    yield from p.wait(8)
    # Only the test shot's endpoints and timer change. Keep the same apparent
    # width at both depths so an overlay would cover the same pixels twice.
    for depth, down in ((0.6, 0), (6.2, 0), (0.25, 128), (1.15, 128)):
        eye = np.array([p.probe(27+i) for i in range(3)]) / 1000
        fwd = np.array([p.probe(77+i) for i in range(3)]) / 1000
        right = np.array([fwd[2], 0, -fwd[0]])
        right /= np.linalg.norm(right)
        span = right * (308 * depth / 461)
        centre = eye + fwd * depth - np.cross(fwd, right) * (down * depth / 461)
        for name, point in (("csShotFrom", centre-span), ("csShotTo", centre+span)):
            p.uc.mem_write(symbols[name], struct.pack("<3f", *point))
        p.uc.mem_write(symbols["csShotAge"], struct.pack("<f", 0.015))
        yield
    yield from p.wait(3)
    p.button(LEFT)
    yield
    p.button(LEFT, False)
    yield from p.wait(5)
    assert p.probe(37) == 1 and p.probe(39) == 0  # one hit on the parked car


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replay", type=Path, default=ROOT / "build/car_sim/replay_frames.exe")
    args = parser.parse_args()
    out = ROOT / "build/car_sim/trace_test"
    table = out / "symbols.txt"
    with patch.dict(os.environ, NARMCC_MAP=str(table)):
        binary = build(out / "trace.narm")
    symbols = {line.split()[2]: 0x2000000 + int(line.split()[1], 16)
               for line in table.read_text().splitlines() if line.startswith("data ")}
    player = Player(lambda p: exercise(p, symbols))
    assert player.run(binary) == 0
    frames = pictures(player, None, out, args.replay)
    masks = [frame == YELLOW for frame in frames]
    visible = [i for i, mask in enumerate(masks) if mask.any()]
    near, far, front, behind, *shot = visible
    assert visible[:4] == list(range(near, near+4)), visible
    for i in (near, front):
        assert masks[i].any(axis=0).sum() > 590 and masks[i].sum(axis=0).max() <= 2
    assert masks[far][:, :35].any() and masks[far][:, 600:].any()
    assert not masks[far][:, 70:150].any(), "tracer over the pedestrian"
    assert not masks[far][:, 240:430].any(), "tracer over the car"
    assert masks[behind][:, 200:400].any() and masks[behind][:, 615:].any()
    assert not masks[behind][:, 470:515].any(), "tracer over the held pistol"
    assert 1 <= len(shot) <= 3 and shot[0] > behind+1 and shot[-1] < len(frames)-1, visible
    print("PASS: car, pedestrian and pistol occlude the strip, live shot appears and expires")


if __name__ == "__main__":
    main()
