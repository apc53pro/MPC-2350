"""Rewrite ncc's table arrays (tyKind[t], symName[s], ...) into paged-memory
accessors: reads become NAME(i), writes become SET_NAME(i, v).

    python tools/vmify.py ncc/*.tch host/ncc_host.c

Each table is a record in one segment; the field macros are emitted where
the table's arrays were declared. Writes whose value is used, address-of,
and compound updates whose index has side effects are not rewritten: they
are listed for a manual fix, and the script exits with status 1.
"""
import re
import sys
from pathlib import Path

TABLES = [
    # segment, record bytes, [(array, offset)]
    ('SEG_TY', 44, ['tyKind', 'tySize', 'tyAlign', 'tyBase', 'tyLen', 'tyMem', 'tyParam0',
                    'tyNParams', 'tyVariadic', 'tyPtr', 'tyTag']),
    ('SEG_MEM', 16, ['memName', 'memType', 'memOff', 'memNext']),
    ('SEG_PARAM', 4, ['paramType']),
    ('SEG_SYM', 48, ['symKind', 'symName', 'symType', 'symOff', 'symSect', 'symAddr', 'symVal',
                     'symPrev', 'symImplicit', 'symUsed', 'symLine', 'symFile']),
    ('SEG_ID', 32, ['idName', 'idLen', 'idMacro', 'idSym', 'idTag', 'idFunc', 'idNext', 'idHashVal']),
    ('SEG_MAC', 24, ['macName', 'macBody', 'macBodyLen', 'macNParams', 'macParam0', 'macActive']),
    ('SEG_MPARAM', 4, ['macParam']),
]
FIELD = {}
for seg, rec, names in TABLES:
    for i, n in enumerate(names):
        FIELD[n] = (seg, rec, i * 4)

NAMES = sorted(FIELD, key=len, reverse=True)
PAT = re.compile(r'\b(' + '|'.join(NAMES) + r')\s*\[')
problems = []


def macro_defs(seg, rec, names):
    lines = ['/* %s: %d-byte records (paged memory, see ncc_vm.tch) */' % (seg, rec)]
    for i, n in enumerate(names):
        up = n.upper()
        lines.append('#define %s(i) vm_r32(%s, (i) * %d + %d)' % (up, seg, rec, i * 4))
        lines.append('#define SET_%s(i, v) vm_w32(%s, (i) * %d + %d, (v))' % (up, seg, rec, i * 4))
    return '\n'.join(lines) + '\n'


def match_close(s, i, open_ch, close_ch):
    """index of the bracket closing the one at s[i]"""
    depth = 0
    j = i
    while j < len(s):
        c = s[j]
        if c in '"\'':
            q = c
            j += 1
            while j < len(s) and s[j] != q:
                if s[j] == '\\':
                    j += 1
                j += 1
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
            if depth == 0:
                return j
        j += 1
    raise ValueError('unbalanced at %d' % i)


def rhs_end(s, i):
    """end of an assignment's right side starting at i: ; , or ) at depth 0"""
    depth = 0
    j = i
    while j < len(s):
        c = s[j]
        if c in '"\'':
            q = c
            j += 1
            while j < len(s) and s[j] != q:
                if s[j] == '\\':
                    j += 1
                j += 1
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            if depth == 0:
                return j
            depth -= 1
        elif c in ';,' and depth == 0:
            return j
        j += 1
    raise ValueError('no end of statement at %d' % i)


def has_side_effects(expr):
    return bool(re.search(r'\+\+|--|(?<![=!<>])=(?!=)|\b[A-Za-z_]\w*\s*\(', expr))


def prev_token(s, i):
    j = i - 1
    while j >= 0 and s[j] in ' \t\n':
        j -= 1
    if j < 0:
        return ''
    if s[j].isalnum() or s[j] == '_':
        k = j
        while k >= 0 and (s[k].isalnum() or s[k] == '_'):
            k -= 1
        return s[k + 1:j + 1]
    if j >= 1 and s[j - 1:j + 1] in ('++', '--'):
        return s[j - 1:j + 1]
    return s[j]


def line_of(s, i):
    return s.count('\n', 0, i) + 1


def transform(s, fname, base=0):
    out = []
    pos = 0
    while True:
        m = PAT.search(s, pos)
        if not m:
            out.append(s[pos:])
            return ''.join(out)
        name = m.group(1)
        lb = m.end() - 1
        rb = match_close(s, lb, '[', ']')
        index = transform(s[lb + 1:rb], fname, base + lb + 1)
        raw_index = s[lb + 1:rb]
        up = name.upper()
        # what follows
        k = rb + 1
        while k < len(s) and s[k] in ' \t':
            k += 1
        op = None
        for cand in ('<<=', '>>=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '++', '--', '='):
            if s.startswith(cand, k) and not (cand == '=' and s.startswith('==', k)):
                op = cand
                break
        pt = prev_token(s, m.start())
        pre_inc = pt in ('++', '--')
        where = '%s:%d' % (fname, line_of(s, m.start()) if base == 0 else 0)
        if pt == '&':
            # address-of: & preceded by an operand would be bitwise and
            j = m.start() - 1
            while s[j] in ' \t':
                j -= 1
            pp = prev_token(s, j)
            if not (pp and (pp[-1].isalnum() or pp[-1] in ')]_')):
                problems.append('%s: address of %s[...]' % (where, name))
        if op is None and not pre_inc:
            out.append(s[pos:m.start()])
            out.append('%s(%s)' % (up, index))
            pos = rb + 1
            continue
        # a write: must be a statement (value not used)
        stmt_ok = pt in (';', '{', '}', ')', ':', 'else', '') or (pre_inc and prev_token(s, m.start() - 2) in (';', '{', '}', ')', ':', 'else', ''))
        if pt == ')':
            # ')' of if/while/for header is fine, a cast or call is not: check the matching '('
            j = m.start() - 1
            while s[j] in ' \t\n':
                j -= 1
            depth = 0
            while j >= 0:
                if s[j] == ')':
                    depth += 1
                elif s[j] == '(':
                    depth -= 1
                    if depth == 0:
                        break
                j -= 1
            kw = prev_token(s, j)
            if kw not in ('if', 'while', 'for'):
                stmt_ok = False
        if pt == ',':
            stmt_ok = False
        if not stmt_ok:
            problems.append('%s: write to %s[...] whose value may be used (prev %r)' % (where, name, pt))
            out.append(s[pos:m.end()])
            pos = m.end()
            continue
        if pre_inc:
            j = m.start() - 1
            while s[j] in ' \t':
                j -= 1
            start = j - 1
            opx = s[start:j + 1]
            if has_side_effects(raw_index):
                problems.append('%s: ++/-- on %s[...] with side effects in the index' % (where, name))
            out.append(s[pos:start])
            out.append('SET_%s(%s, %s(%s) %s 1)' % (up, index, up, index, '+' if opx == '++' else '-'))
            pos = rb + 1
            continue
        if op in ('++', '--'):
            if has_side_effects(raw_index):
                problems.append('%s: ++/-- on %s[...] with side effects in the index' % (where, name))
            out.append(s[pos:m.start()])
            out.append('SET_%s(%s, %s(%s) %s 1)' % (up, index, up, index, '+' if op == '++' else '-'))
            pos = k + 2
            continue
        e = rhs_end(s, k + len(op))
        rhs = transform(s[k + len(op):e].strip(), fname, base + k + len(op))
        out.append(s[pos:m.start()])
        if op == '=':
            out.append('SET_%s(%s, %s)' % (up, index, rhs))
        else:
            if has_side_effects(raw_index):
                problems.append('%s: compound assignment to %s[...] with side effects in the index' % (where, name))
            out.append('SET_%s(%s, %s(%s) %s (%s))' % (up, index, up, index, op[:-1], rhs))
        pos = e


def main():
    files = [Path(f) for f in sys.argv[1:]]
    decl = re.compile(r'^[ \t]*(?:unsigned\s+)?(?:int|char|unsigned)\s+(' + '|'.join(NAMES) + r')\[[^\]]*\];[^\n]*\n', re.M)
    for f in files:
        s = f.read_text()
        # replace each table's declarations by its macro block (at the first one)
        placed = set()
        def repl(m):
            seg = FIELD[m.group(1)][0]
            if seg in placed:
                return ''
            placed.add(seg)
            for t in TABLES:
                if t[0] == seg:
                    return macro_defs(*t)
        s = decl.sub(repl, s)
        s = transform(s, f.name)
        # bare uses (the array passed or assigned as a pointer)
        for m in re.finditer(r'\b(' + '|'.join(NAMES) + r')\b(?!\s*\()', s):
            ctx = s[max(0, m.start() - 20):m.end() + 5]
            if 'define' not in s[s.rfind('\n', 0, m.start()):m.start()]:
                problems.append('%s:%d: bare use of %s' % (f.name, line_of(s, m.start()), m.group(1)))
        f.write_text(s, newline='\n')
    for p in problems:
        print(p)
    sys.exit(1 if problems else 0)


main()
