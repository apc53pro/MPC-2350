"""Builds ncc/ncc_hdr.tch from the headers in tools/headers/.

    python tools/make_headers.py

The standard headers a freestanding C99 implementation must provide are
compiled into ncc, so #include <stdint.h> works without files on the board.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NAMES = ['stddef.h', 'stdint.h', 'stdbool.h', 'stdarg.h', 'limits.h', 'float.h', 'iso646.h']

out = ['/* ncc_hdr.tch: the standard headers a freestanding C99 compiler provides,',
       ' * built in: #include <stdint.h> needs no file. A file of the same name in',
       ' * the include path is used instead. Generated from tools/headers/ by',
       ' * tools/make_headers.py. */', '', '#define NCC_HDR_STORAGE 0x1000', '']
for i, n in enumerate(NAMES):
    text = (ROOT / 'tools' / 'headers' / n).read_text()
    out.append('char hdrText%d[] =' % i)
    for line in text.splitlines():
        out.append('    "%s\\n"' % line.replace('\\', '\\\\').replace('"', '\\"'))
    out[-1] += ';'
    out.append('')
out.append('char *hdr_text(int h)\n{')
for i in range(len(NAMES)):
    out.append('    if (h == %d) return hdrText%d;' % (i, i))
out.append('    return hdrText0;\n}\n')
out.append('int hdr_find(char *name)\n{')
for i, n in enumerate(NAMES):
    out.append('    if (ncc_streq(name, "%s")) return %d;' % (n, i))
out.append('    return -1;\n}')
(ROOT / 'ncc' / 'ncc_hdr.tch').write_bytes(('\r\n'.join(out) + '\r\n').encode())
print('ncc/ncc_hdr.tch: %d headers' % len(NAMES))
