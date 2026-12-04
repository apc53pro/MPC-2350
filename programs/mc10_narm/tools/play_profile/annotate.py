"""Disassemble one function of a NARM image with per-block instruction counts.

    python annotate.py game.narm game.map prof.json FUNCTION [--objdump PATH]

prof.json comes from run_play.py --dump-prof. Each block start is marked with
the instructions it executed during the profile; hot loops stand out.
"""
import argparse, json, re, struct, subprocess, tempfile
from pathlib import Path
OBJDUMP = r'C:/Users/enzob/AppData/Local/Arduino15/packages/rp2040/tools/pqt-gcc/4.1.0-1aec55e/bin/arm-none-eabi-objdump.exe'
ap = argparse.ArgumentParser()
ap.add_argument('image'); ap.add_argument('map'); ap.add_argument('prof'); ap.add_argument('function')
ap.add_argument('--objdump', default=OBJDUMP)
a = ap.parse_args()
img = Path(a.image).read_bytes(); u32 = lambda o: struct.unpack_from('<I', img, o)[0]
syms = []
for line in open(a.map):
    sec, off, name = line.split()
    if sec in ('text', 'fast'): syms.append((sec, int(off, 16), name))
bases = {'text': (0x100000, u32(0x1c), u32(0x20)), 'fast': (0x20000000, u32(0x88), u32(0x8c))}
for sec, off, name in syms:
    if name != a.function: continue
    base, file_off, size = bases[sec]
    later = sorted(o for s, o, _ in syms if s == sec and o > off)
    end = later[0] if later else size
    code = img[file_off + off:file_off + end]
    prof = {int(k, 16): v for k, v in json.loads(Path(a.prof).read_text()).items()}
    with tempfile.NamedTemporaryFile(suffix='.bin', delete=False) as f: f.write(code)
    out = subprocess.run([a.objdump, '-D', '-b', 'binary', '-m', 'arm', '-M', 'force-thumb',
                          f'--adjust-vma={base + off:#x}', f.name], capture_output=True, text=True).stdout
    total = sum(v for k, v in prof.items() if base + off <= k < base + end)
    print(f'{a.function} ({sec}) {end - off} bytes, {total:,} instructions in the profile')
    for line in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):', line)
        if not m: continue
        addr = int(m.group(1), 16); c = prof.get(addr)
        print(f'{c:>10,} ' if c else ' ' * 11, line.strip())
