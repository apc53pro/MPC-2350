"""Share of executed instructions that are stack loads/stores (spill traffic).

    python spill_share.py game.narm game.map prof.json [--top N]

Disassembles every function, weights each instruction by the executions of
its block (from run_play.py --dump-prof) and reports, per hot function and in
total, how many executed instructions are sp-relative loads and stores.
"""
import argparse, collections, json, re, struct, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[5] / 'Compiler_For_NARM' / 'tools'))
import narm_image
OBJDUMP = r'C:/Users/enzob/AppData/Local/Arduino15/packages/rp2040/tools/pqt-gcc/4.1.0-1aec55e/bin/arm-none-eabi-objdump.exe'
ap = argparse.ArgumentParser()
ap.add_argument('image'); ap.add_argument('map'); ap.add_argument('prof'); ap.add_argument('--top', type=int, default=15)
a = ap.parse_args()
img = Path(a.image).read_bytes(); image = narm_image.NarmImage(img)
prof = {int(k, 16): v for k, v in json.loads(Path(a.prof).read_text()).items()}
secs = narm_image.code_segments(image, narm_image.harness_placement(image))
syms = collections.defaultdict(list)
for line in open(a.map):
    sec, off, name = line.split()
    if sec in secs: syms[sec].append((int(off, 16), name))
per = collections.Counter(); spill = collections.Counter()
for sec, (base, foff, size) in secs.items():
    with tempfile.NamedTemporaryFile(suffix='.bin', delete=False) as f: f.write(img[foff:foff + size])
    out = subprocess.run([OBJDUMP, '-D', '-b', 'binary', '-m', 'arm', '-M', 'force-thumb',
                          f'--adjust-vma={base:#x}', f.name], capture_output=True, text=True).stdout
    ins = []
    for line in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+(?:[0-9a-f]{4} ?){1,2}\s+(\S+)\s*(.*)', line)
        if m: ins.append((int(m.group(1), 16), m.group(2), m.group(3)))
    starts = sorted(o for o, _ in syms[sec]); names = dict(syms[sec])
    import bisect
    # executions of the current block = profile count / block length
    i = 0
    while i < len(ins):
        addr = ins[i][0]
        if addr in prof:
            j = i + 1
            while j < len(ins) and ins[j][0] not in prof and ins[j][0] - base not in names: j += 1
            execs = prof[addr] / (j - i)
            for k in range(i, j):
                ad, op, args = ins[k]
                fi = bisect.bisect_right(starts, ad - base) - 1
                fn = names[starts[fi]] if fi >= 0 else '?'
                per[fn] += execs
                if '[sp' in args and (op.startswith('ldr') or op.startswith('str') or op.startswith('vldr') or op.startswith('vstr')):
                    spill[fn] += execs
            i = j
        else: i += 1
tot = sum(per.values()); sp = sum(spill.values())
print(f'total {tot:,.0f} executed, {sp:,.0f} sp loads/stores ({100*sp/tot:.1f}%)')
for fn, c in per.most_common(a.top):
    print(f'{c:13,.0f}  {100*spill[fn]/c:5.1f}% sp  {fn}')
