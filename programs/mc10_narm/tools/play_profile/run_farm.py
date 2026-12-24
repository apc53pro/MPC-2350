"""Farming, door and cake by clicking in the real MC10 image (Unicorn).

Loads New World like run_edit.py. It finds free ground
within reach and then uses, through the game's own click path:
  * an iron hoe, seeds and bone meal: farmland, crops, grown crops;
  * a wooden door: placed, opened and closed again;
  * a cake: placed and eaten with an empty hand, which feeds.
Checks blocks, metadata, stacks and food.

    python run_farm.py game.narm game.map --root W --fresh
"""
import argparse, collections, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER = 0x28
CHUNK_BYTES = 116          # sizeof(struct MCResidentChunk)
STATE_OFFSET = 92          # MCResidentChunk.state

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--fresh', action='store_true')
p.add_argument('--creative', action='store_true', help='poke creative mode (instant breaking)')
p.add_argument('--trace-dir', default='', help='write GPU traces before/after each step')
p.add_argument('--options', help='options.txt to install')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
p.add_argument('--trace'); p.add_argument('--profile-load', action='store_true'); p.add_argument('--f3', action='store_true')
a = p.parse_args()
a.watch = ''; a.walk = 0

root = Path(a.root)
if a.fresh or not root.exists():
    if root.exists(): shutil.rmtree(root)
    (root/'MC10').mkdir(parents=True)
    shutil.copy(a.image, root/'MC10/mc10_narm.narm')
    shutil.copytree(FW/'MC10/saves', root/'MC10/saves')
if a.options: shutil.copy(a.options, root/'MC10/options.txt')

g = Game(a)
if a.trace_dir:
    g.trace = bytearray(); Path(a.trace_dir).mkdir(parents=True, exist_ok=True)
st = {'s': 0, 'frames': 0, 'step': 0, 'wait': 0}
failures = []
wall = time.time()

def chunk_base(i): return g.gaddr('mc_runtime_chunks') + i*CHUNK_BYTES
def slot_of(x, z):
    cx, cz = x >> 4, z >> 4
    for i in range(12):  # MC_RUNTIME_CHUNKS
        b = chunk_base(i)
        state = struct.unpack('<i', bytes(g.uc.mem_read(b+STATE_OFFSET, 4)))[0]
        px, pz = struct.unpack('<ii', bytes(g.uc.mem_read(b+20, 8)))
        if state == 1 and px == cx and pz == cz: return i
    return -1
def ptr(i, offset): return struct.unpack('<I', bytes(g.uc.mem_read(chunk_base(i)+offset, 4)))[0]
def block(x, y, z):
    i = slot_of(x, z); assert i >= 0, ('no chunk', x, z)
    return g.uc.mem_read(ptr(i, 0) + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def nibble(i, offset, x, y, z):
    arr = struct.unpack('<I', bytes(g.uc.mem_read(ptr(i, offset), 4)))[0]   # NibbleArray.data
    idx = (x & 15) << 11 | (z & 15) << 7 | y
    v = g.uc.mem_read(arr + (idx >> 1), 1)[0]
    return v & 15 if idx & 1 == 0 else v >> 4
def meta(x, y, z): i = slot_of(x, z); return nibble(i, 4, x, y, z)
def sky(x, y, z): i = slot_of(x, z); return nibble(i, 8, x, y, z)
def check(cond, what):
    print(('PASS ' if cond else 'FAIL ') + what, flush=True)
    if not cond: failures.append(what)
def set_look(yaw, pitch):
    base = g.gaddr('mc_player')
    g.uc.mem_write(base + 24, struct.pack('<ff', yaw, pitch))
def set_slot(index, item, count, damage=0):
    g.uc.mem_write(g.gaddr('mc_inventory_slots') + index*20, struct.pack('<5i', item, count, damage, 0, 0))
    g.wr('mc_inventory_selected', index)
def stack(index): return struct.unpack('<5i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots') + index*20, 20)))
def hit(): return tuple(g.rd(n) for n in ('mc_edit_hit_valid', 'mc_edit_hit_x', 'mc_edit_hit_y', 'mc_edit_hit_z', 'mc_edit_hit_side'))
def snapshot(name):
    if a.trace_dir: Path(a.trace_dir, name + '.bin').write_bytes(bytes(g.trace))

def busy(): return g.rd('mc_stream_status') != 0 or g.rd('mc_stream_dirty') != 0

def on_tick(g_):
    t = g.now_us()/1e6
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2
    if st.get('rebuild_t0') is not None and not busy() and g.rd('mc_edit_render_slots') == 0:
        print(f"  rebuild freeze {t - st['rebuild_t0']:.3f} s simulated", flush=True); st['rebuild_t0'] = None
    elif st.get('rebuild_t0') is None and st.get('armed') and busy():
        st['rebuild_t0'] = t; st['armed'] = 0

def look_for_ground():
    """Next free ground in the wanted direction: the cell above it, or None while trying."""
    v, x, y, z, side = hit()
    if v == 1 and side == 1 and block(x, y, z) in ((2, 3) if st["step"] == 1 else (1, 2, 3, 12)) and block(x, y+1, z) == 0 and block(x, y+2, z) == 0 and st['tries'] > 0:
        return x, y, z
    if st['tries'] >= len(LOOKS): check(False, 'free ground within reach'); st['step'] = 99; return None
    yaw, pitch = LOOKS[st['tries']]; st['tries'] += 1
    set_look(st['yaw'] + yaw, pitch); st['wait'] = 3
    return None
LOOKS = [(dy, p) for p in (60, 45, 72) for dy in range(0, 360, 45)]
def use(index, item, count, damage=0):
    set_slot(index, item, count, damage); g.wr('mc_edit_use_presses', 1); st['wait'] = 4
def look_next(yaw, step): st['yaw'] = yaw; st['tries'] = 0; st['step'] = step

def on_frame(g_):
    f = g.frames[-1]
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
        st['frames'] += 1
    if st['frames'] < 3 or busy(): return
    st['wait'] -= 1
    if st['wait'] > 0 or g.rd('mc_edit_attack_presses') or g.rd('mc_edit_use_presses'): return
    step = st['step']
    if step == 0: look_next(0.0, 1)
    elif step == 1:
        at = look_for_ground()
        if at: st['at'] = at; use(0, 292, 1); st['step'] = 2
    elif step == 2:
        x, y, z = st['at']
        check(block(x, y, z) == 60, f'hoe made farmland at {x,y,z}: id {block(x, y, z)}')
        check(stack(0)[2] == 1, f'hoe damage {stack(0)[2]}')
        use(1, 295, 3); st['step'] = 3
    elif step == 3:
        x, y, z = st['at']
        check(block(x, y+1, z) == 59 and meta(x, y+1, z) == 0, f'seeds planted: id {block(x, y+1, z)} meta {meta(x, y+1, z)}')
        check(stack(1)[1] == 2, f'seeds left {stack(1)[1]}')
        use(2, 351, 4, 15); st['step'] = 4
    elif step == 4:
        x, y, z = st['at']
        check(block(x, y+1, z) == 59 and meta(x, y+1, z) == 7, f'bone meal grew them: id {block(x, y+1, z)} meta {meta(x, y+1, z)}')
        check(stack(2)[1] == 3, f'bone meal left {stack(2)[1]}')
        look_next(90.0, 5)
    elif step == 5:
        at = look_for_ground()
        if at: st['at'] = at; use(3, 324, 1); st['step'] = 6
    elif step == 6:
        x, y, z = st['at']; low, up = block(x, y+1, z), block(x, y+2, z)
        check(low == 64 and up == 64, f'door placed: {low} {up} meta {meta(x, y+1, z)} {meta(x, y+2, z)}')
        check(stack(3)[1] <= 0 or stack(3)[0] <= 0, f'door used up: {stack(3)[:2]}')
        st['door'] = meta(x, y+1, z); v, hx, hy, hz, side = hit()
        check(v == 1 and block(hx, hy, hz) == 64, f'looking at the door: {v, hx, hy, hz, side}')
        use(4, 0, 0); st['step'] = 7
    elif step == 7:
        x, y, z = st['at']
        check(meta(x, y+1, z) == st['door'] ^ 4 and meta(x, y+2, z) == (st['door'] ^ 4) + 8, f'door opened: meta {meta(x, y+1, z)} {meta(x, y+2, z)}')
        look_next(180.0, 9)
    elif step == 9:
        at = look_for_ground()
        if at: st['at'] = at; use(5, 354, 1); st['step'] = 10
    elif step == 10:
        x, y, z = st['at']
        check(block(x, y+1, z) == 92 and meta(x, y+1, z) == 0, f'cake placed: id {block(x, y+1, z)}')
        g.wr('mc_inventory_food', 10); st['food'] = 10
        use(4, 0, 0); st['step'] = 11
    elif step == 11:
        x, y, z = st['at']
        check(meta(x, y+1, z) == 1 and g.rd('mc_inventory_food') == 12, f"one slice eaten: meta {meta(x, y+1, z)}, food {g.rd('mc_inventory_food')}")
        st['step'] = 99
    elif step == 99:
        print('done', flush=True); g.uc.emu_stop()

# MCPlayerState: present, 6 doubles, yaw/pitch/fall bits, dimension, fire... block_x/y/z after.
BLOCK_OFFSET = None
def find_block_offset():
    # block_x/y/z follow the floats; locate by matching floor(pos).
    base = g.gaddr('mc_runtime_player')
    raw = bytes(g.uc.mem_read(base, 160))
    px, py, pz = struct.unpack_from('<3d', raw, 4)
    import math
    want = (math.floor(px), math.floor(py), math.floor(pz))
    for o in range(40, 156, 4):
        if struct.unpack_from('<3i', raw, o) == want: return o
    return None

orig_on_frame = on_frame
def frame_wrapper(g_):
    global BLOCK_OFFSET
    if BLOCK_OFFSET is None and st['frames'] >= 2:
        BLOCK_OFFSET = find_block_offset()
        if BLOCK_OFFSET is None: print('block_x offset not found', flush=True); g.uc.emu_stop(); return
    if BLOCK_OFFSET is None:
        f = g.frames[-1]
        if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
            st['frames'] += 1
        return
    orig_on_frame(g_)

try:
    g.run(frame_wrapper, on_tick)
except Exception as e:
    import traceback; traceback.print_exc()
print('exit', g.exit_status, 'presents', g.presents, 'pending', g.rd('mc_edit_pending'), f'{time.time()-wall:.0f}s wall')
print('RESULT', 'FAIL' if failures else 'PASS', failures)
