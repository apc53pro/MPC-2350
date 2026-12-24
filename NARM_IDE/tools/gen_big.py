"""Writes a C program bigger than every table the compiler used to have a
fixed size for: thousands of functions and globals (code well past 192 KB,
a source file past 256 KB), a 12 KB string literal, 80 headers and a very
long identifier. Its output is checked against gcc's.

    python tools/gen_big.py OUTDIR [NFUNCS]

Writes OUTDIR/big.c and OUTDIR/inc/h00.h ... h79.h; big.c includes
"testlib.h" (copy it next to big.c).
"""
import sys
from pathlib import Path

out = Path(sys.argv[1])
n = int(sys.argv[2]) if len(sys.argv) > 2 else 4000
(out / 'inc').mkdir(parents=True, exist_ok=True)

NH = 80
for h in range(NH):
    (out / 'inc' / ('h%02d.h' % h)).write_text(
        '#pragma once\n'
        '#define H%02d_VALUE %d\n'
        'int h%02d_fn(int x);\n' % (h, h * 7 + 3, h), newline='\n')

LONG = 'long_name_' + 'abcdefghij' * 300          # a 3010-character identifier
text = ''.join(chr(ord('a') + (i * 7) % 26) for i in range(12000))

L = []
w = L.append
w('#include "testlib.h"')
for h in range(NH):
    w('#include "inc/h%02d.h"' % h)
for h in range(NH):                               # #pragma once: no second copy
    w('#include "inc/h%02d.h"' % h)
for h in range(NH):
    w('int h%02d_fn(int x) { return x + H%02d_VALUE; }' % (h, h))
w('')
for i in range(n):
    w('int g%d = %d;' % (i, (i * 2654435761) % 1000))
w('')
for i in range(n):
    k1, k2, k3, k4 = (i * 37 + 11) % 97 + 1, (i * 53 + 7) % 1013, i % 17 + 1, i % 13 + 2
    w('int f%d(int x)' % i)
    w('{')
    w('    int a = x * %d + %d;' % (k1, k2))
    w('    int b = a ^ (a >> 3);')
    w('    if (b & 1) b += %d; else b -= %d;' % (k3, k4))
    w('    g%d += b & 7;' % i)
    w('    return (b & 0xFFFFF) + g%d;' % i)
    w('}')
w('')
w('int (*ftab[%d])(int) = {' % n)
for i in range(0, n, 10):
    w('    ' + ', '.join('f%d' % j for j in range(i, min(n, i + 10))) + ',')
w('};')
w('')
w('int %s(int v) { return v * 3 + 1; }' % LONG)
w('')
# the long literal, written as one token over many source lines
w('char *bigStr = "' + '\\\n'.join(text[i:i + 100] for i in range(0, len(text), 100)) + '";')
w('char bigArr[] = "' + text[:5000] + '" "' + text[5000:9000] + '";')
w('')
w('int main()')
w('{')
w('    unsigned s = 1;')
w('    int i;')
w('    for (i = 0; i < %d; i++) s = s * 31u + (unsigned)ftab[i]((int)(s & 0xFFFF));' % n)
w('    out_s("calls "); out_u(s); out_s("\\n");')
w('    unsigned g = 0;')
for i in range(0, n, 97):
    w('    g = g * 7u + (unsigned)g%d;' % i)
w('    out_s("globals "); out_u(g); out_s("\\n");')
w('    unsigned h = 0;')
for i in range(0, n, 251):
    w('    h = h * 5u + (unsigned)f%d(%d);' % (i, i))
w('    out_s("direct "); out_u(h); out_s("\\n");')
w('    unsigned t = 0;')
w('    int len = 0;')
w('    while (bigStr[len]) { t = t * 3u + (unsigned char)bigStr[len]; len++; }')
w('    out_s("bigStr "); out_i(len); out_s(" "); out_u(t); out_s("\\n");')
w('    t = 0;')
w('    for (i = 0; i < (int)sizeof(bigArr); i++) t = t * 3u + (unsigned char)bigArr[i];')
w('    out_s("bigArr "); out_i((int)sizeof(bigArr)); out_s(" "); out_u(t); out_s("\\n");')
w('    int hs = 0;')
for h in range(NH):
    w('    hs += h%02d_fn(%d);' % (h, h))
w('    out_s("headers "); out_i(hs); out_s("\\n");')
w('    out_s("long "); out_i(%s(14)); out_s("\\n");' % LONG)
w('    out_done();')
w('    return 0;')
w('}')
(out / 'big.c').write_text('\n'.join(L) + '\n', newline='\n')
print('%s: %d bytes' % (out / 'big.c', (out / 'big.c').stat().st_size))
