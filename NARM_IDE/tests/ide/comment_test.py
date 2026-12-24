"""Comment-colouring test for the IDE, under tools/narm_run.py.

    python tests/ide/comment_test.py [ide.narm]

A 3,000-line file where a block comment runs from line 1500 to line 2500,
with "/*" inside strings, escaped quotes and // comments before it. Jumps
to lines inside and outside the comment (forwards and back) and checks the
keyword colour shows on screen only outside it.
"""
import os
import subprocess
import sys
from collections import Counter
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
ide = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build' / 'ide.narm'
R = ROOT / 'build' / 'ideroot_cmt'
S = R / 'shots'
(R / 'ide').mkdir(parents=True, exist_ok=True)
S.mkdir(exist_ok=True)
for f in list(R.glob('*.c')) + list((R / 'ide').glob('*')) + list(S.glob('*')):
    if f.is_file():
        f.unlink()
(R / 'ide' / 'ide.narm').write_bytes(ide.read_bytes())

lines = []
for i in range(3000):
    if i == 700:
        lines.append(r"""char q = '"'; char *t = "\" /*"; char u = '\''; // /* not a comment""")
    elif i == 701:
        lines.append(r"""char *v = "a\\"; int w = 1; /* closed */ int x2 = 2;""")
    elif i == 1500:
        lines.append('char *s = "/* not one"; /* opens here')
    elif i == 2500:
        lines.append('closes here */ int z;')
    else:
        lines.append('int c%04d = %d;' % (i, i))
(R / 'cmt.c').write_text('\n'.join(lines) + '\n', newline='\n')
(R / 'ide' / 'last.txt').write_text('sd:/cmt.c\npanel 22 0\n')     # no file panel

checks = [('top', None, True), ('in1', 2000, False), ('out1', 2800, True), ('back', 1000, True),
          ('in2', 1700, False), ('after', 710, True)]
script = ['wait 3']
for name, line, _ in checks:
    if line is not None:
        script += ['key G ctrl', 'type %d\\n' % line]
    script += ['wait 2', 'shot %s/%s.png' % (S, name)]
script += ['key Q ctrl', 'type n', 'wait 3']
(R / 'keys.txt').write_text('\n'.join(script) + '\n')

env = dict(os.environ, MSYS_NO_PATHCONV='1')
r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'narm_run.py'), str(R / 'ide' / 'ide.narm'),
                    '--root', str(R), '--keys', str(R / 'keys.txt')], env=env, capture_output=True, text=True)
print(r.stdout[-600:], r.stderr[-600:])


def text_colours(path):
    """colours of the text area (columns past the gutter, rows 1..27)"""
    img = Image.open(path).convert('RGB')
    c = Counter()
    for y in range(16, 28 * 16):
        for x in range(48, 640):
            c[img.getpixel((x, y))] += 1
    return c


# the keyword colour: the most common non-background colour of "int" on line 1
top = Image.open(S / 'top.png').convert('RGB')
bg = top.getpixel((630, 100))          # past the end of every line
cell = Counter(top.getpixel((x, y)) for x in range(48, 48 + 24) for y in range(32, 48))
kw = next(col for col, _ in cell.most_common() if col != bg)
ok = True
for name, line, want in checks:
    has = text_colours(S / ('%s.png' % name))[kw] > 40     # the text cursor is 16 of them; one "int" 68
    print('%-6s line %-5s keywords shown: %s (want %s)' % (name, line, has, want))
    ok &= has == want
print('comment test: ' + ('ok' if ok else 'FAIL'))
sys.exit(0 if ok else 1)
