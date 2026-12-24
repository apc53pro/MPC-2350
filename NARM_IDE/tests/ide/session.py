"""Runs the IDE under tools/narm_run.py with a key script and reads its screen.

    s = Session('name', ide_narm)      # a fresh build/ideroot_name/
    s.file('proj/main.c', 'text')
    s.run(['wait 3', 'screen start', ...])
    s.screens['start'].row(1)          # the 80 characters of a screen row

"screen NAME" in a script saves a screenshot, which is turned back into text
with the console font: 30 rows of 80 characters ('\\x7f' where the mouse
pointer or something unknown covers a cell).
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]


def load_font():
    data = (ROOT / 'lib' / 'con_font.h').read_text()
    body = data[data.index('{') + 1:data.rindex('}')]
    body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    nums = [int(x, 0) for x in re.findall(r'0x[0-9A-Fa-f]+|\b\d+\b', body)]
    full, cut = {}, {}
    for c in range(95):
        g = tuple(nums[c * 16:c * 16 + 16])
        full[g] = chr(32 + c)
        cut.setdefault(g[:14], chr(32 + c))        # the text cursor covers rows 14 and 15
    return full, cut


FULL, CUT = load_font()


class Screen:
    def __init__(self, path):
        img = Image.open(path).convert('RGB')
        px = img.load()
        self.rows = []
        self.fg = []
        for r in range(30):
            line, colours = '', []
            for c in range(80):
                cell = [[px[c * 8 + x, r * 16 + y] for x in range(8)] for y in range(16)]
                line_ch, fg = self.decode(cell)
                line += line_ch
                colours.append(fg)
            self.rows.append(line)
            self.fg.append(colours)

    @staticmethod
    def decode(cell):
        top = [p for row in cell[:14] for p in row]
        kinds = sorted(set(top), key=top.count, reverse=True)
        if len(kinds) == 1:
            low = [p for p in cell[14] + cell[15] if p != kinds[0]]       # '_', or the text cursor
            g = tuple(sum((0x80 >> x) for x in range(8) if row[x] != kinds[0]) for row in cell)
            return (FULL[g], low[0]) if g in FULL and low else (' ', None)
        if len(kinds) > 2:
            return ('\x7f', None)
        for bg, fg in ((kinds[0], kinds[1]), (kinds[1], kinds[0])):
            g = tuple(sum((0x80 >> x) for x in range(8) if row[x] == fg) for row in cell)
            if g in FULL:
                return (FULL[g], fg)
            if g[:14] in CUT:
                return (CUT[g[:14]], fg)
        return ('\x7f', None)

    def row(self, r):
        return self.rows[r]

    def panel(self, width=22):
        """the rows of the file panel, right-stripped"""
        return [self.rows[r][:width - 1].rstrip() for r in range(1, 27)]

    def text(self, width=22):
        """the text rows without gutter, right-stripped"""
        return [self.rows[r][width + 6:].rstrip() for r in range(1, 28)]

    def message(self):
        return self.rows[28].rstrip()

    def tabs(self, width=22):
        """the tab bar: 'a.c x  b.h*' (x: the current tab)"""
        return '  '.join(self.rows[0][width:].split()).replace('  x', ' x')

    def dump(self):
        return '\n'.join('%2d|%s|' % (i, r) for i, r in enumerate(self.rows))


class Session:
    def __init__(self, name, ide=None):
        self.name = name
        self.R = ROOT / 'build' / ('ideroot_' + name)
        if self.R.exists():
            shutil.rmtree(self.R)
        (self.R / 'ide' / 'include').mkdir(parents=True)
        (self.R / 'shots').mkdir()
        ide = Path(ide) if ide else ROOT / 'build' / 'ide.narm'
        shutil.copy(ide, self.R / 'ide' / 'ide.narm')
        shutil.copy(ROOT / 'build' / 'ncc.narm', self.R / 'ide' / 'ncc.narm')
        for source, h in (('console.h', 'con.h'), ('con_font.h', 'con_font.h')):
            shutil.copy(ROOT / 'lib' / source, self.R / 'ide' / 'include' / h)
        self.screens = {}
        self.bad = 0
        self.out = ''

    def file(self, path, text=None):
        p = self.R / path
        if text is None:
            return p.read_bytes().decode('latin-1')
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(text.encode('latin-1') if isinstance(text, str) else text)

    def run(self, script, children=True):
        names, lines = [], []
        for line in script:
            if line.startswith('screen '):
                names.append(line[7:])
                lines += ['mouse 636 300', 'wait 2']       # the pointer out of the way
                line = 'shot %s' % (self.R / 'shots' / (line[7:] + '.png')).as_posix()
            lines.append(line)
        keys = self.R / 'keys.txt'
        keys.write_text('\n'.join(lines) + '\n')
        env = dict(os.environ, MSYS_NO_PATHCONV='1')
        cmd = [sys.executable, str(ROOT / 'tools' / 'narm_run.py'), str(self.R / 'ide' / 'ide.narm'),
               '--root', str(self.R), '--keys', str(keys)]
        if children:
            cmd.append('--run-children')
        r = subprocess.run(cmd, env=env, capture_output=True, text=True)
        keys.unlink()
        self.out = r.stdout + r.stderr
        self.code = r.returncode
        for n in names:
            p = self.R / 'shots' / (n + '.png')
            self.screens[n] = Screen(p) if p.exists() else None
            if self.screens[n] is None:
                self.check(False, 'screen %s was not reached' % n, self.out[-1500:])
        return self.screens

    def check(self, ok, what, detail=''):
        if not ok:
            self.bad += 1
            print('FAIL: %s\n%s' % (what, detail))
        return ok

    def equal(self, got, want, what):
        return self.check(got == want, what, '   got: %r\n  want: %r' % (got, want))

    def done(self):
        left = [str(p.relative_to(self.R)) for p in self.R.rglob('*') if p.suffix in ('.tmp', '.sav')]
        self.check(not left, 'files left behind', str(left))
        print('%s test: %s' % (self.name, 'ok' if not self.bad else '%d FAILED' % self.bad))
        sys.exit(1 if self.bad else 0)
