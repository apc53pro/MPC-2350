"""Write blocks10.idx: every 32nd key of blocks10.dat's sorted mesh index.

    python mc10_mesh_index.py MC10/blocks10.dat [MC10/blocks10.idx]

The game reads it in one call instead of scanning the 418 KB index on the
first world load. Layout (little endian): "MCBI10\0\0", blocks10.dat size,
entry count, stride (32), then the keys of entries 0, 32, 64, ...
"""
import struct, sys
from pathlib import Path
src = Path(sys.argv[1]); dst = Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix('.idx')
d = src.read_bytes()
assert d[:8] == b'MCBM10\0\0', 'not a blocks10.dat'
count = struct.unpack_from('<I', d, 12)[0]
keys = [struct.unpack_from('<I', d, 32 + i * 12)[0] for i in range(0, count, 32)]
dst.write_bytes(b'MCBI10\0\0' + struct.pack('<3I', len(d), count, 32) + struct.pack(f'<{len(keys)}I', *keys))
print(f'{dst}: {len(keys)} keys for {count} entries')
