"""Average RTL render/upload time per menu phase.
usage: phase_gpu.py trace.bin marks.json rtl.txt [summary.json]"""
import json, re, struct, sys
trace, marks, rtl = sys.argv[1:4]
data = open(trace, 'rb').read()
marks = json.load(open(marks))
# pass index at each mark offset
offsets = sorted(set(o for _, o in marks))
passes_at = {}
at = 0; passes = 0; oi = 0
while at + 12 <= len(data):
    while oi < len(offsets) and offsets[oi] <= at:
        passes_at[offsets[oi]] = passes; oi += 1
    c, a1, a2 = struct.unpack_from('<III', data, at); at += 12
    if c in (3, 5, 0x10b): at += a2
    elif c == 4: passes += 1
for o in offsets[oi:]: passes_at[o] = passes
times = []
for line in open(rtl):
    m = re.match(r'pass (\d+): ([\d.]+) ms render; preceding uploads ([\d.]+) ms, (\d+) wire bytes', line)
    if m: times.append((float(m.group(2)), float(m.group(3)), int(m.group(4))))
summary = json.load(open(sys.argv[4])) if len(sys.argv) > 4 else {}
print(f"{'phase':16} {'passes':>6} {'render ms':>9} {'upload ms':>9} {'wire KB':>8} {'cpu ms':>7} {'total ms':>8}")
for i in range(0, len(marks), 2):
    name, start = marks[i]; _, end = marks[i+1]
    a, b = passes_at[start], passes_at[end]
    seg = times[a:b]
    if not seg: continue
    r = sum(t[0] for t in seg)/len(seg); u = sum(t[1] for t in seg)/len(seg); w = sum(t[2] for t in seg)/len(seg)/1024
    cpu = summary.get(name, {}).get('cpu_ms_per_redraw', 0)
    print(f"{name:16} {len(seg):6} {r:9.2f} {u:9.2f} {w:8.1f} {cpu:7.2f} {r+u+cpu:8.2f}")
