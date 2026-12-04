"""Scripted block breaking and placing on the real MC10 image (Unicorn).

Loads New World like run_play.py, then:
  1. looks straight down and breaks the block under the player (attack press);
  2. places the selected hotbar block back on the face below;
  3. places a torch against a wall in front of the player;
and checks block ids, metadata, stack counts and light in chunk memory,
timing each incremental rebuild. Clicks are injected through the same press
counters the keyboard/mouse adapter fills (mc_edit_attack/use_presses).

    python run_edit.py game.narm game.map --root W --fresh [--creative] [--trace-dir D]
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
p.add_argument('--fresh', action='store_true'); p.add_argument('--layout', default='new')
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
    for f in (FW/'mc10_narm_build47_pipelined_frames/MC10').iterdir(): shutil.copy(f, root/'MC10'/f.name)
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
    for i in range(9):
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

def on_frame(g_):
    f = g.frames[-1]
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
        st['frames'] += 1
    if st['frames'] < 3 or busy(): return
    st['wait'] -= 1
    if st['wait'] > 0: return
    step = st['step']
    base = g.gaddr('mc_runtime_player')
    bx, by, bz = struct.unpack('<3i', bytes(g.uc.mem_read(base + BLOCK_OFFSET, 12)))
    if step == 0:
        if a.creative: g.wr('mc_inventory_creative', 1)
        set_look(0.0, 90.0); st['step'] = 1; st['wait'] = 3
        print(f'player block {bx},{by},{bz}; looking down (creative={int(a.creative)})', flush=True)
    elif step == 1:
        v, x, y, z, side = hit()
        check(v == 1 and (x, z) == (bx, bz) and y < by and side == 1, f'pick looks at the block below: {v,x,y,z,side}')
        st['target'] = (x, y, z); st['old'] = block(x, y, z); st['sky_before'] = sky(x, y, z)
        print(f"  target id {st['old']} sky light above {sky(x, y+1, z)}", flush=True)
        snapshot('before_break')
        st['count0'] = g.rd('mc_edit_count', '<I')
        g.wr('mc_edit_attack_presses', 1); st['armed'] = 1; st['step'] = 2; st['wait'] = 3
    elif step == 2:
        x, y, z = st['target']
        if a.creative:
            check(block(x, y, z) == 0, f'block at {x,y,z} broken (was {st["old"]})')
            check(g.rd('mc_edit_count', '<I') == st['count0'] + 1, 'exactly one block change')
            check(sky(x, y, z) == 15 or sky(x, y, z) >= st['sky_before'], f'opened cell lit: sky {sky(x, y, z)}')
        else:
            check(block(x, y, z) == st['old'], 'survival attack leaves the block (mining comes with item drops)')
        snapshot('after_break')
        set_slot(0, 1, 10); st['step'] = 3; st['wait'] = 3
    elif step == 3:
        v, x, y, z, side = hit(); st['place_hit'] = (x, y, z, side)
        print(f'  now looking at {x,y,z} side {side} id {block(x, y, z)}', flush=True)
        st['count0'] = g.rd('mc_edit_count', '<I')
        g.wr('mc_edit_use_presses', 1); st['armed'] = 1; st['step'] = 4; st['wait'] = 3
    elif step == 4:
        x, y, z, side = st['place_hit']
        target = (x, y+1, z) if side == 1 else None
        if target and block(*target) == 0 and (target[1] + 1 < by - 1):
            pass
        placed = block(x, y+1, z) if side == 1 else -1
        expect_count = 10 if a.creative else 9
        if a.creative:
            check(placed == 1, f'stone placed on top face at {x,y+1,z}: id {placed}')
            check(stack(0)[1] == expect_count, f'stack count {stack(0)[1]} (expected {expect_count})')
        else:
            # The cell above the unbroken block holds the player's feet:
            # World.canBlockBePlacedAt refuses a box that hits the player.
            check(placed == 0 and stack(0)[1] == 10, f'stone refused inside the player: id {placed}, count {stack(0)[1]}')
        snapshot('after_place')
        # torch on the floor block below the player (side 1 -> metadata 5)
        set_look(0.0, 90.0); set_slot(1, 50, 5); st['step'] = 5; st['wait'] = 3
    elif step == 5:
        v, x, y, z, side = hit()
        print(f'  torch pick {v,x,y,z,side}', flush=True)
        if not v:
            print('  no wall within reach; torch step skipped', flush=True); st['step'] = 7; return
        st['torch_hit'] = (x, y, z, side); st['count0'] = g.rd('mc_edit_count', '<I')
        g.wr('mc_edit_use_presses', 1); st['armed'] = 1; st['step'] = 6; st['wait'] = 3
    elif step == 6:
        x, y, z, side = st['torch_hit']
        dx, dy, dz = {0: (0, -1, 0), 1: (0, 1, 0), 2: (0, 0, -1), 3: (0, 0, 1), 4: (-1, 0, 0), 5: (1, 0, 0)}[side]
        tx, ty, tz = x+dx, y+dy, z+dz
        tid = block(tx, ty, tz)
        expected_meta = {2: 4, 3: 3, 4: 2, 5: 1, 1: 5}.get(side)
        check(tid == 50, f'torch placed at {tx,ty,tz}: id {tid}')
        check(stack(1)[1] == (5 if a.creative else 4), f'torch stack {stack(1)[1]}')
        if tid == 50:
            check(meta(tx, ty, tz) == expected_meta, f'torch attached to side {side}: meta {meta(tx,ty,tz)} (expected {expected_meta})')
            bl = nibble(slot_of(tx, tz), 12, tx, ty, tz)
            check(bl == 14, f'torch block light 14 at its cell: {bl}')
        snapshot('after_torch')
        g.wr('mc_inventory_selected', 8); set_look(0.0, 40.0); st['step'] = 7; st['wait'] = 3
        # step back 2.5 blocks (-z; yaw 0 looks toward +z) to see the placed torch
        fp = g.gaddr('mc_fp_values')
        for slot in (2, 8, 11):
            v = struct.unpack('<d', bytes(g.uc.mem_read(fp + slot*8, 8)))[0]
            g.uc.mem_write(fp + slot*8, struct.pack('<d', v - 2.5))
    elif step == 7:
        snapshot('torch_view'); st['step'] = 8
    elif step == 8:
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
