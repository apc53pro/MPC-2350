"""Large-file test for the IDE, under tools/narm_run.py.

    python tests/ide/bigfile_test.py [ide.narm] [lines]

Opens a file of about 1.2 MB (40,000 lines; the IDE keeps 64 KB of it in
RAM, the rest in its swap files), then: Ctrl+End and type, Ctrl+Home and
type, go to a line, find, select all and copy (the whole file into the
clipboard), paste it at the end, save. The saved file must match the same
edits done here, and no swap file may be left. Prints the time taken.
"""
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ide = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build' / 'ide.narm'
n = int(sys.argv[2]) if len(sys.argv) > 2 else 40000
R = ROOT / 'build' / 'ideroot_big'
(R / 'ide').mkdir(parents=True, exist_ok=True)
(R / 'shots').mkdir(exist_ok=True)
for f in list(R.glob('*.c')) + list(R.glob('*.sav')) + list((R / 'ide').glob('*')):
    if f.is_file():
        f.unlink()
(R / 'ide' / 'ide.narm').write_bytes(ide.read_bytes())
lines = ['int v%05d = %d; /* line %d */' % (i, i * 7, i + 1) for i in range(n)]
text = '\n'.join(lines) + '\n'
(R / 'big.c').write_text(text, newline='\n')
(R / 'ide' / 'last.txt').write_text('sd:/big.c\npanel 22 0\n')     # no file panel
print('file: %d bytes, %d lines' % (len(text), n))

S = R / 'shots'
script = ['wait 3', 'shot %s/01_open.png' % S]
# Ctrl+End, type a line
script += ['key END ctrl', 'type // the end\\n', 'wait 2', 'shot %s/02_end.png' % S]
text += '// the end\n'
# Ctrl+Home, type
script += ['key HOME ctrl', 'type /* top */', 'wait 2', 'shot %s/03_home.png' % S]
text = '/* top */' + text
# go to the middle line, put a mark at its start
mid = n // 2
script += ['key G ctrl', 'type %d\\n' % (mid + 1), 'type @', 'wait 2', 'shot %s/04_goto.png' % S]
ls = 0
for _ in range(mid):
    ls = text.index('\n', ls) + 1
text = text[:ls] + '@' + text[ls:]
# find a line near the end and replace the match
target = 'v%05d' % (n - 5)
script += ['key F ctrl', 'type %s\\n' % target, 'type W%05d' % (n - 5), 'wait 2', 'shot %s/05_find.png' % S]
text = text.replace(target, 'W%05d' % (n - 5), 1)
# select all, copy, paste at the end (doubles the file)
script += ['key A ctrl', 'key C ctrl', 'key END ctrl', 'key V ctrl', 'wait 2', 'shot %s/06_doubled.png' % S]
text = text + text
# save, quit
script += ['key S ctrl', 'wait 2', 'shot %s/07_saved.png' % S, 'key Q ctrl', 'wait 3']
(R / 'keys.txt').write_text('\n'.join(script) + '\n')

env = dict(os.environ, MSYS_NO_PATHCONV='1')
t0 = time.time()
r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'narm_run.py'), str(R / 'ide' / 'ide.narm'),
                    '--root', str(R), '--keys', str(R / 'keys.txt'), '--count'], env=env, capture_output=True, text=True)
print(r.stdout[-1200:], r.stderr[-1200:])
print('%.1f s' % (time.time() - t0))
got = (R / 'big.c').read_text()
ok = got == text
left = [f.name for f in (R / 'ide').glob('ide_s*.tmp')] + [f.name for f in R.glob('*.sav')]
if left:
    print('FAIL: files left behind:', left)
    ok = False
if ok:
    print('big file test: the saved file matches (%d bytes)' % len(got))
else:
    import difflib
    print('FAIL: the saved file differs (%d vs %d bytes)' % (len(got), len(text)))
    print(''.join(difflib.unified_diff(text.splitlines(True), got.splitlines(True), 'expected', 'saved', n=1))[:3000])
sys.exit(0 if ok else 1)
