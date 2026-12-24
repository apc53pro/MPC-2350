"""Plays DRIVE LAB and takes pictures of the HUD in each of its states;
checks that its art is uploaded once, and again only after focus loss.

  python programs/car_sim/tests/check_hud.py --gpu <Nano-20K-GPU checkout> [--png DIR]
"""
import argparse
from pathlib import Path

from PIL import Image

from play_car_sim import RIGHT, ROOT, Player, build, pictures

ART = 0x2F0000 + 160 * 1024
ART_END = ART + (256 * 256 + 128 * 128) * 2
shots = {}


def snap(p, name, **want):
    """Pictures the next frame presented; checks the game's state (probe words)."""
    shots[name] = len(p.frames)
    words = {"gear": 1, "ignition": 2, "starter": 3, "firing": 4, "stick": 10}
    got = {k: p.probe(words[k]) for k in want}
    assert got == want, (name, got, want)


def wait_until(p, test, frames, what):
    for _ in range(frames):
        if test():
            return
        yield
    raise AssertionError(f"no {what} after {frames} frames")


def art_uploads(p):
    """Art bytes uploaded in each presented frame."""
    out, current = [], 0
    for command, payload in p.commands:
        if command in (3, 0x10B):
            dest = int.from_bytes(payload[:4], "little")
            if ART <= dest < ART_END:
                current += len(payload) - 4
        elif command == 7:
            out.append(current)
            current = 0
    return out


def states(p):
    yield from p.wait(4)
    snap(p, "on_foot")
    yield from p.tap("E")
    assert p.probe(19) == 0
    yield from p.wait(20)
    snap(p, "running_neutral", ignition=1, firing=1)
    yield from p.tap("E")
    yield from wait_until(p, lambda: p.probe(11) == 0, 300, "stopped engine")
    snap(p, "ignition_off", ignition=0, firing=0)
    yield from p.tap("E")
    yield from p.wait(3)
    snap(p, "stalled", ignition=1, firing=0, starter=0)
    p.key("E")
    yield from wait_until(p, lambda: p.probe(3) == 1, 60, "starter")
    yield from p.wait(2)
    snap(p, "starter", ignition=1, starter=1)
    yield from wait_until(p, lambda: p.probe(4) == 1, 200, "firing engine")
    p.key("E", False)
    yield from p.wait(5)
    p.button(RIGHT)
    p.motion = [0, -20, 0]
    yield from p.wait(3)
    snap(p, "loose_held", gear=-1)
    p.motion = [0, -40, 0]
    yield from p.wait(2)
    p.button(RIGHT, False)
    yield from p.wait(2)
    snap(p, "first", gear=1, firing=1)
    p.key("W")
    yield from p.wait(70)
    snap(p, "over_redline")
    p.key("W", False)
    yield from p.tap("F1")
    snap(p, "help")
    yield from p.tap("F1")
    yield from p.tap("F3")
    serial = len(p.commands)
    yield from p.wait(3)
    assert sum(cmd == 6 for cmd, _ in p.commands[serial:]) == 3
    snap(p, "profiler")
    p.key("SHIFT")
    yield from p.tap("F3")
    p.key("SHIFT", False)
    live = len(p.commands)
    yield from p.wait(3)
    assert not any(cmd == 6 for cmd, _ in p.commands[live:])
    snap(p, "live_profiler")
    yield from p.tap("F3")
    for _ in range(2):
        yield from p.tap("C")
    yield from p.tap("T")
    yield from p.tap("L")
    yield from p.wait(3)
    snap(p, "bonnet_fwd_lock")
    p.lose_focus(sleeps=5)
    yield from p.wait(5)
    snap(p, "after_focus")
    yield from p.tap("X")
    yield from p.wait(3)
    snap(p, "car2")
    yield from p.wait(2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--replay", type=Path, default=ROOT / "build/draw-sdk/replay_frames.exe")
    parser.add_argument("--png", type=Path, default=ROOT / "build/car_sim/hud")
    args = parser.parse_args()
    binary = build(ROOT / "build/car_sim/play.narm")
    p = Player(states)
    assert p.run(binary) == 0
    frames = pictures(p, args.gpu, ROOT / "build/car_sim/hud_play", args.replay)
    args.png.mkdir(parents=True, exist_ok=True)
    for name, i in shots.items():
        v = frames[i].astype("uint32")
        import numpy as np
        rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
        Image.fromarray(rgb.astype("uint8")).save(args.png / f"{name}.png")
    uploads = art_uploads(p)
    big = [i for i, n in enumerate(uploads) if n]
    focus = shots["after_focus"]
    assert big and big[0] == 0 and uploads[0] == ART_END - ART, uploads[:3]
    assert len(big) == 2 and shots["bonnet_fwd_lock"] <= big[1] <= focus, (big, focus)
    print(f"art: {uploads[0]} bytes in the first frame, again only after the focus loss (frame {big[1]})")
    print(f"PASS: HUD pictures in {args.png}")


if __name__ == "__main__":
    main()
