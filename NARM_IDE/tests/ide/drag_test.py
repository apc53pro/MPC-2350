"""Drag-autoscroll test for the IDE, under tools/narm_run.py.

    python tests/ide/drag_test.py [ide.narm]

Presses the left button on line 3 of a 200-line file, moves the pointer
below the text area and holds it there, so the view scrolls and the
selection grows past the first screen; releases and deletes the selection.
How far it scrolls depends on time (the emulator's clock is the PC's), so
the check is that the deleted lines run past the first screen and that the
text left is lines 1-3 (line 3 cut at column 0) followed by later lines.
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ide = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build' / 'ide.narm'
R = ROOT / 'build' / 'ideroot_drag'
S = R / 'shots'
(R / 'ide').mkdir(parents=True, exist_ok=True)
S.mkdir(exist_ok=True)
for f in list(R.glob('*.c')) + list(R.glob('*.sav')) + list((R / 'ide').glob('*')) + list(S.glob('*')):
    if f.is_file():
        f.unlink()
(R / 'ide' / 'ide.narm').write_bytes(ide.read_bytes())
lines = ['line %03d' % (i + 1) for i in range(200)]
(R / 'drag.c').write_text('\n'.join(lines) + '\n', newline='\n')
(R / 'ide' / 'last.txt').write_text('sd:/drag.c\npanel 22 0\n')     # no file panel

x0, y0 = 48, (1 + 2) * 16 + 8          # line 3, column 0
script = ['wait 3', 'press %d %d' % (x0, y0), 'mouse 100 200', 'mouse 100 470',
          'wait 3000', 'shot %s/01_dragging.png' % S, 'release 100 470', 'key DEL',
          'wait 2', 'shot %s/02_deleted.png' % S, 'key S ctrl', 'key Q ctrl', 'wait 3']
(R / 'keys.txt').write_text('\n'.join(script) + '\n')

env = dict(os.environ, MSYS_NO_PATHCONV='1')
r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'narm_run.py'), str(R / 'ide' / 'ide.narm'),
                    '--root', str(R), '--keys', str(R / 'keys.txt')], env=env, capture_output=True, text=True)
print(r.stdout[-600:], r.stderr[-600:])
got = (R / 'drag.c').read_text().split('\n')
# line 3 now holds the rest of the line where the drag ended
ok = got[:2] == lines[:2] and len(got) > 3
if ok:
    k = len(lines) - len(got[3:-1]) - 1     # the line where the drag ended
    ok = got[3:-1] == lines[k + 1:] and lines[k].endswith(got[2]) and got[-1] == ''
    print('the selection ran from line 3 to line %d' % (k + 1))
    ok = ok and k >= 27                 # line 28 or later: past the first screen (27 rows)
print('drag test: ' + ('ok' if ok else 'FAIL'))
sys.exit(0 if ok else 1)
