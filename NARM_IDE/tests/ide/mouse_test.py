"""Mouse and selection test for the IDE, under tools/narm_run.py.

    python tests/ide/mouse_test.py [ide.narm]

Opens a 60-line file in build/ideroot_mouse/, edits it with scripted mouse
gestures and keys, saves with a click on "F2 Save", and checks the saved
file against the same edits done here in Python. Screenshots go to
build/ideroot_mouse/shots/.
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ide = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build' / 'ide.narm'
R = ROOT / 'build' / 'ideroot_mouse'
(R / 'ide').mkdir(parents=True, exist_ok=True)
(R / 'shots').mkdir(exist_ok=True)
for f in list(R.glob('*.c')) + list(R.glob('*.sav')) + list((R / 'ide').glob('*')) + list((R / 'shots').glob('*')):
    if f.is_file():
        f.unlink()
(R / 'ide' / 'ide.narm').write_bytes(ide.read_bytes())
lines = ['%02d abcd efgh ijkl' % (i + 1) for i in range(60)]
(R / 'mouse.c').write_text('\n'.join(lines) + '\n', newline='\n')
(R / 'ide' / 'last.txt').write_text('sd:/mouse.c\npanel 22 0\n')     # no file panel


def xy(line, col):
    """pixel centre of text cell (line, col) with the view at the top"""
    return 48 + col * 8 + 4, (1 + line) * 16 + 8


def edge(line, col):
    """pixel at the left edge of the cell, so it rounds to that column"""
    return 48 + col * 8, (1 + line) * 16 + 8


script = ['wait 3', 'shot %s/01_start.png' % (R / 'shots')]
text = '\n'.join(lines) + '\n'


def off(t, line, col):
    ls = 0
    for _ in range(line):
        ls = t.index('\n', ls) + 1
    le = t.index('\n', ls)
    return min(ls + col, le)


# 1. drag a text selection, copy it, click past the end of line 6, paste
x1, y1 = edge(2, 3)
x2, y2 = edge(4, 8)
script += ['drag %d %d %d %d' % (x1, y1, x2, y2), 'wait 2', 'shot %s/02_drag.png' % (R / 'shots'), 'key C ctrl']
clip = text[off(text, 2, 3):off(text, 4, 8)]
x, y = xy(6, 40)
script += ['click %d %d' % (x, y), 'key V ctrl', 'wait 2', 'shot %s/03_paste.png' % (R / 'shots')]
p = off(text, 6, 40)
text = text[:p] + clip + text[p:]

# 2. middle-button block: lines 0..2, columns 3..7; cut it; paste it at line 10 column 0
x1, y1 = edge(0, 3)
x2, y2 = edge(2, 7)
script += ['drag %d %d %d %d middle' % (x1, y1, x2, y2), 'wait 2', 'shot %s/04_block.png' % (R / 'shots'), 'key X ctrl']
tl = text.split('\n')
pieces = [tl[i][3:7] for i in range(3)]
for i in range(3):
    tl[i] = tl[i][:3] + tl[i][7:]
text = '\n'.join(tl)
x, y = edge(10, 0)
script += ['click %d %d' % (x, y), 'key V ctrl', 'wait 2', 'shot %s/05_blockpaste.png' % (R / 'shots')]
tl = text.split('\n')
for k in range(3):
    tl[10 + k] = pieces[k] + tl[10 + k]
text = '\n'.join(tl)

# 3. double-click a word and type over it
x, y = xy(13, 9)
script += ['dclick %d %d' % (x, y), 'type XYZ']
tl = text.split('\n')
tl[13] = tl[13][:8] + 'XYZ' + tl[13][12:]
text = '\n'.join(tl)

# 4. triple-click a line and cut it
x, y = xy(14, 2)
script += ['tclick %d %d' % (x, y), 'key X ctrl']
tl = text.split('\n')
del tl[14]
text = '\n'.join(tl)

# 5. click, then Shift+click: a selection; Delete removes it
x1, y1 = edge(20, 3)
x2, y2 = edge(21, 5)
script += ['click %d %d' % (x1, y1), 'click %d %d shift' % (x2, y2), 'key DEL']
a, b = off(text, 20, 3), off(text, 21, 5)
text = text[:a] + text[b:]

# 6. gutter click selects a line; Ctrl+C, then paste it above line 0 ... (cursor to start)
x, y = 8, (1 + 5) * 16 + 8
script += ['click %d %d' % (x, y), 'key C ctrl', 'key HOME ctrl', 'key V ctrl']
tl = text.split('\n')
text = tl[5] + '\n' + text

# 7. the wheel scrolls without moving the cursor; Shift+arrow selects
script += ['wheel 5 %d %d' % xy(10, 10), 'wait 2', 'shot %s/06_wheel.png' % (R / 'shots')]
script += ['wheel -5', 'key DOWN shift', 'key DOWN shift', 'key RIGHT shift', 'wait 2', 'shot %s/07_shiftsel.png' % (R / 'shots')]
script += ['key X ctrl']
# (the paste left the cursor at the start of line 1)
a = off(text, 1, 0)
b = off(text, 3, 1)
text = text[:a] + text[b:]

# 8. save by clicking "F2 Save" on the status bar, then quit by clicking "F10 Quit"
script += ['wait 2', 'shot %s/08_before_save.png' % (R / 'shots')]
script += ['click %d %d' % (35 * 8 + 4, 29 * 16 + 8), 'wait 2', 'shot %s/09_saved.png' % (R / 'shots')]
script += ['click %d %d' % (72 * 8 + 4, 29 * 16 + 8), 'wait 3']
(R / 'keys.txt').write_text('\n'.join(script) + '\n')

env = dict(os.environ, MSYS_NO_PATHCONV='1')
r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'narm_run.py'), str(R / 'ide' / 'ide.narm'),
                    '--root', str(R), '--keys', str(R / 'keys.txt')], env=env, capture_output=True, text=True)
print(r.stdout[-1500:], r.stderr[-1500:])
got = (R / 'mouse.c').read_text()
ok = got == text
left = [f.name for f in (R / 'ide').glob('ide_s*.tmp')] + [f.name for f in R.glob('*.sav')]
if left:
    print('FAIL: files left behind:', left)
    ok = False
if ok:
    print('mouse test: the saved file matches')
else:
    import difflib
    print('FAIL: the saved file differs')
    print(''.join(difflib.unified_diff(text.splitlines(True), got.splitlines(True), 'expected', 'saved', n=1))[:3000])
sys.exit(0 if ok else 1)
