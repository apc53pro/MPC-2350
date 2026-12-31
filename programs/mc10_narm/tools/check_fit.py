"""Does the image fit the board? The limits come from the firmware's native_runtime.h and the
rules from allocate_process_memory in native_runtime.cpp, for a launch with nothing else loaded.

    python check_fit.py game.narm

- PSRAM: data, bss and heap. Too much and the program does not start.
- Fast SRAM: __prefer_sram code and data together. Too much and the loader puts the data in
  PSRAM instead; MC10 has no room for it there: "not enough native memory" (Build 88).
"""
import re, sys
from pathlib import Path
FW = Path(__file__).resolve().parents[3]
if not (FW / 'Compiler_For_NARM').exists(): FW = Path('C:/Users/enzob/OneDrive/Documentos/RP2350_GP_Computer/MPC-2350_Firmware')
sys.path.insert(0, str(FW / 'Compiler_For_NARM/tools'))
import narm_image as N


def up(n, a): return (n + a - 1) // a * a


def fit(raw):
    """[(what, used, limit)] for an image."""
    header = (FW / 'native_runtime.h').read_text(encoding='utf-8')
    a = re.search(r'NARM_PSRAM_ARENA_BYTES = (\d+)u \* 1024u \* 1024u - (\d+)u \* 1024u', header)
    f = re.search(r'define NARM_FAST_SRAM_BYTES \((\d+)u \* 1024u\)', header); s = re.search(r'NARM_SRAM_ARENA_BYTES = (\d+)u \* 1024u', header)
    m = N.NarmImage(raw); size = m.size
    return [('PSRAM', up(m.data_block_bytes, 32) + up(size(N.CODE_PSRAM), 32), int(a[1]) * 1048576 - int(a[2]) * 1024),
            ('fast SRAM', up(up(size(N.CODE_SRAM), 16) + size(N.CODE_SRAM_PREFER), 32) + up(size(N.FAST_DATA), 32), int(f[1]) * 1024),
            ('stack', up(m.stack_bytes, 32), int(s[1]) * 1024)]


if __name__ == '__main__':
    rows = fit(Path(sys.argv[1]).read_bytes())
    for what, used, limit in rows: print(f'{"fits" if used <= limit else "DOES NOT FIT"}: {what} {used:,} of {limit:,}, {limit - used:,} free')
    sys.exit(any(used > limit for _, used, limit in rows))
