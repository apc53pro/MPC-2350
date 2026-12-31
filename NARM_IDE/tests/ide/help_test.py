"""Help page test for the IDE.

    python tests/ide/help_test.py [ide.narm]

Checks the text (ide/ide_help.h) against the compiler's table of built-ins
(ncc/ncc_expr.tch) and lib/console.h: every function is there, with the right
number of arguments, and nothing else is. Then opens the help in the
emulator: scrolling, sections, finding, and F1 on a function's name.
"""
import re
import sys

from session import ROOT, Session

s = Session('help', sys.argv[1] if len(sys.argv) > 1 else None)
src = (ROOT / 'ide' / 'ide_help.h').read_text()
src = src[src.index('char helpText[] ='):]
src = src[:src.index(';\n\n#define HP_ROWS')]
lines = [l.encode().decode('unicode_escape') for l in re.findall(r'^    "(.*)\\n"$', src, re.M)]
s.equal(len(lines), src.count('\n'), 'every source line is one help line')
for l in lines:
    s.check(len(l) <= 79 and all(32 <= ord(c) < 127 for c in l), 'line fits the screen', l)

# declarations: lines starting in column 0, with the indented lines that go on
decls, sections, sec, open_decl = {}, [], None, None
for l in lines:
    if l.startswith('='):
        sec = l[1:].split('|')[0]
        sections.append(sec)
    elif open_decl is not None:
        open_decl += ' ' + l.strip()
    elif l and l[0] != ' ':
        open_decl = l
    if open_decl is not None and open_decl.endswith(')'):
        m = re.match(r'^[\w ]+?[ *]+(\w+)\((.*)\)$', open_decl)
        if s.check(bool(m), 'a declaration', open_decl):
            a = m.group(2).strip()
            s.check(m.group(1) not in decls, 'listed twice', m.group(1))
            decls[m.group(1)] = (0 if a in ('', 'void') else a.count(',') + 1, sec)
        open_decl = None
s.check(open_decl is None, 'the last declaration ends', str(open_decl))

want = {}
for m in re.finditer(r'add_builtin\("(\w+)", \w+, \w+, \w+, (\d+),', (ROOT / 'ncc' / 'ncc_expr.tch').read_text()):
    want[m.group(1)] = int(m.group(2))
s.check(len(want) > 75, 'the compiler\'s table was read', str(len(want)))
con = {}
for m in re.finditer(r'^(?:void|int|unsigned) (con_\w+)\(([^)]*)\)\s*\{?', (ROOT / 'lib' / 'console.h').read_text(), re.M):
    con[m.group(1)] = 0 if not m.group(2).strip() else m.group(2).count(',') + 1
# parts of console.h that programs have no reason to call
INTERNAL = {'con_upload', 'con_render_cell', 'con_render_row', 'con_row_hash', 'con_slot_matches', 'con_row_image',
            'con_copy', 'con_draw_pointer', 'con_poll_events'}
s.check(INTERNAL <= set(con), 'the internal console.h functions exist', str(INTERNAL - set(con)))
want.update({k: v for k, v in con.items() if k not in INTERNAL})
s.equal(sorted(set(want) - set(decls)), [], 'functions missing from the help')
s.equal(sorted(set(decls) - set(want)), [], 'functions in the help that do not exist')
for k in want:
    if k in decls:
        s.equal(decls[k][0], want[k], 'arguments of ' + k)
print('%d built-ins and console.h functions, %d lines' % (len(want), len(lines)))

# on screen
bar = ''.join(' %d%s ' % ((i + 1) % 10, n) for i, n in enumerate(sections))
s.file('t.c', 'int main()\n{\n    narm_dir_entry(0);\n    foo();\n}\n')
s.file('ide/last.txt', 'sd:/t.c\n')
s.run(['wait 5', 'key F1', 'wait 2', 'screen top', 'key PGDN', 'wait 2', 'screen pgdn', 'wheel 2 100 100', 'wait 2', 'screen wheel',
       'type 4', 'wait 2', 'screen sec4', 'key END', 'wait 2', 'screen end', 'key HOME',
       'key F ctrl', 'type vsync\\n', 'wait 2', 'screen missed', 'key F ctrl'] + ['key BKSP'] * 5 +
      ['type back target\\n', 'wait 2', 'screen find1', 'key L ctrl', 'wait 2', 'screen find2',
       'click %d 8' % (bar.index('0C') * 8 + 4), 'wait 2', 'screen lastsec', 'key ESC', 'wait 2', 'screen closed',
       'key DOWN', 'key DOWN', 'key RIGHT', 'key RIGHT', 'key RIGHT', 'key RIGHT', 'key RIGHT', 'key RIGHT',
       'key F1', 'wait 2', 'screen word', 'click 12 472', 'wait 2', 'screen closed2', 'key Q ctrl', 'wait 5'], children=False)
S = s.screens


def same(name, want, what):
    for i, (a, b) in enumerate(zip(body(name), want)):
        if not s.equal(a, b, '%s, row %d' % (what, i + 1)):
            break


def body(name):
    return [S[name].row(r)[1:].rstrip(' \x7f') for r in range(1, 29)]


shown = [l.split('|')[-1].rstrip() if l.startswith('=') else l.rstrip() for l in lines]
s.equal(S['top'].row(0).rstrip(), bar.rstrip(), 'the section bar')
same('top', shown[:28], 'the first page')
same('pgdn', shown[27:55], 'PgDn')
same('wheel', shown[33:61], 'the wheel')
i4 = next(i for i, l in enumerate(lines) if l.startswith('=Storage'))
same('sec4', shown[i4:i4 + 28], 'key 4: section 4')
i0 = max(i for i, l in enumerate(lines) if l.startswith('='))
last = (shown[max(i0, len(shown) - 28):] + [''] * 28)[:28]
same('end', last, 'End')
s.equal(S['missed'].row(28)[1:11], 'Not found.', 'nothing found')
hits = [i for i, l in enumerate(shown) if 'back target' in l.lower()]
s.check(len(hits) >= 1, 'something to find')
s.equal(body('find1')[4], shown[hits[0]], 'find')
s.equal(body('find2')[4], shown[hits[1 % len(hits)]], 'find again')
same('lastsec', last, 'a click on the last section')
s.equal(S['closed'].text()[0], 'int main()', 'Esc closes it')
s.check(body('word')[4].startswith('int narm_dir_entry(const char *path'), 'F1 on a name', S['word'].dump())
s.equal(S['closed2'].text()[0], 'int main()', 'a click on Esc closes it')
s.equal(s.code, 0, 'exit')
s.done()
