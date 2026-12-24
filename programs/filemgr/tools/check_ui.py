"""Run FILEMGR's real main loop under Unicorn and check its UI frames.

Drives a scripted user (mouse and keyboard) through harness.py, then:
  * asserts that text and icons stay resident in VRAM: icons upload only in
    the first frame, and hovering, selecting and scrolling back to rows seen
    before upload no text;
  * replays every GPU command through the Nano GPU oracle (replay_frames.exe)
    when --replay is given, which fails on any invalid record, and writes the
    presented frames as PNGs with --png;
  * prints instructions and upload bytes per interaction.

  python check_ui.py ../../../data/filemgr.narm [--replay replay_frames.exe] [--png out_dir]

Requires unicorn (MPC-2350_Firmware/build/mmbasic-gpu/python on PYTHONPATH).
Build the replay tool from MPC-2350_Firmware, with GPU = a Nano-20K-GPU
checkout whose oracle objects are built:
  g++ -std=c++17 -O2 -I . -I $GPU/reference/include programs/filemgr/tools/replay_frames.cpp
      nano_gpu.cpp font.cpp $GPU/build/{setup,renderer,hw_*}.o -o replay_frames.exe
Instruction counts are emulated Thumb instructions; board time is about
3 CPU cycles per instruction for PSRAM-resident NARM code.
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from harness import FS, Machine, demo_fs

# (iteration, action...) steps; list rows are 20 px tall from y=96.
SCRIPT = [
    (40, 'label', 'hover row'), (40, 'move', 200, 126),
    (50, 'label', 'click to select'), (50, 'click', 1),
    (60, 'label', 'Down key'), (60, 'key', 0x51),
    (70, 'label', 'wheel down (new rows)'), (70, 'wheel', 1),
    (80, 'label', 'wheel up (rows seen before)'), (80, 'wheel', -1),
    (90, 'label', 'wheel down again'), (90, 'wheel', 1),
    (100, 'label', 'open name dialog'), (100, 'key', 0x09),
    (110, 'label', 'Esc (full repaint)'), (110, 'key', 0x29),
    (120, 'label', 'open name dialog again'), (120, 'key', 0x09),
    (130, 'label', 'Esc again (all cached)'), (130, 'key', 0x29),
    (140, 'label', 'right-click menu'), (140, 'move', 200, 146), (140, 'click', 2),
    (150, 'label', 'Esc closes menu'), (150, 'key', 0x29),
    (160, 'label', 'hover toolbar button'), (160, 'move', 250, 20),
    (165, 'label', 'leave toolbar'), (165, 'move', 300, 300),
    (170, 'label', 'hover toolbar button again'), (170, 'move', 250, 20),
]


def check_open_program(image):
    """Enter on a format 2 image launches it; a .narm file that is not an
    image opens in the editor instead."""
    narm = demo_fs().trees[1]['demo9.narm']
    for name, data, launches in (('game.narm', narm, True), ('fake.narm', b'not an image' * 20, False)):
        fs = FS({0: {name: data}, 1: {name: data}})
        machine = Machine(image, fs, [(40, 'click', 1), (40, 'move', 200, 106), (45, 'click', 1),
                                      (50, 'key', 0x28)], max_iters=70).run()
        launched = [path for path, _ in machine.spawned]
        assert bool(launched) == launches and all(p.endswith(name) for p in launched), (name, launched)
    print('PASS open: Enter launches a format 2 .narm; a non-image .narm is not launched')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('image', type=Path)
    parser.add_argument('--replay', type=Path)
    parser.add_argument('--png', type=Path)
    args = parser.parse_args()
    machine = Machine(args.image, demo_fs(), SCRIPT, max_iters=185).run()
    frames = machine.frames
    by_label = {}
    for frame in frames:
        if frame['label']:
            by_label.setdefault(frame['label'], frame)
    print(f"{'interaction':32} {'instructions':>12} {'upload B':>9} {'text B':>7}")
    for _, kind, *rest in SCRIPT:
        if kind == 'label' and rest[0] in by_label:
            f = by_label[rest[0]]
            print(f"{rest[0]:32} {f['instructions']:>12,} {f['upload']:>9,} {f['labels']:>7,}")
    assert frames[0]['icons'] > 0, 'icons must upload on first use'
    assert all(f['icons'] == 0 for f in frames[1:]), 'icons must stay resident'
    for label in ('hover row', 'click to select', 'Down key', 'wheel up (rows seen before)',
                  'Esc again (all cached)', 'hover toolbar button again'):
        assert by_label[label]['labels'] == 0, f'{label}: re-uploaded resident text'
    print(f'PASS residency: {len(frames)} frames; icons once, no text re-upload for seen strings')
    check_open_program(args.image)
    if args.replay:
        with tempfile.TemporaryDirectory() as temp:
            trace = Path(temp) / 'trace.gdcmd'
            out = args.png or Path(temp) / 'frames'
            out.mkdir(parents=True, exist_ok=True)
            machine.write_trace(trace)
            subprocess.run([str(args.replay), str(trace), str(out)], check=True)
            if args.png:
                subprocess.run([sys.executable, str(Path(__file__).with_name('frames_to_png.py')), str(out)], check=True)
        print('PASS oracle: every frame replayed through the Nano GPU oracle')


if __name__ == '__main__':
    main()
