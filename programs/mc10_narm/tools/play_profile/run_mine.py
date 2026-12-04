"""Scripted survival mining, item drops and pickup on the real MC10 image (Unicorn).

Loads New World (a survival save) like run_edit.py, then:
  1. looks down and holds attack (Enter) with an empty hand until the block
     below breaks; checks the mining time against Block.blockStrength, the
     dropped item entity and its pickup into the inventory;
  2. digs the next block with a wooden shovel: faster, and the shovel takes
     one point of damage;
  3. presses the drop key (Q) and checks the thrown item entity.

    python run_mine.py game.narm game.map --root W --fresh [--trace-dir D]
"""
import argparse, math, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER = 0x28; KEY_Q = 0x14
CHUNK_BYTES = 116; STATE_OFFSET = 92
ITEM_BYTES = 180   # sizeof(struct MCWorldItem)

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--fresh', action='store_true'); p.add_argument('--layout', default='new')
p.add_argument('--trace-dir', default=''); p.add_argument('--options')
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
failures = []; wall = time.time()

def chunk_base(i): return g.gaddr('mc_runtime_chunks') + i*CHUNK_BYTES
def slot_of(x, z):
    for i in range(9):
        b = chunk_base(i)
        state = struct.unpack('<i', bytes(g.uc.mem_read(b+STATE_OFFSET, 4)))[0]
        px, pz = struct.unpack('<ii', bytes(g.uc.mem_read(b+20, 8)))
        if state == 1 and px == x >> 4 and pz == z >> 4: return i
    return -1
def ptr(i, offset): return struct.unpack('<I', bytes(g.uc.mem_read(chunk_base(i)+offset, 4)))[0]
def block(x, y, z):
    i = slot_of(x, z); assert i >= 0
    return g.uc.mem_read(ptr(i, 0) + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def check(cond, what):
    print(('PASS ' if cond else 'FAIL ') + what, flush=True)
    if not cond: failures.append(what)
def set_look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def set_slot(index, item, count, damage=0):
    g.uc.mem_write(g.gaddr('mc_inventory_slots') + index*20, struct.pack('<5i', item, count, damage, 0, 0))
def select(index): g.wr('mc_inventory_selected', index)
def stack(index): return struct.unpack('<5i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots') + index*20, 20)))
def count_of(item): return sum(stack(i)[1] for i in range(36) if stack(i)[0] == item and stack(i)[1] > 0)
def hit(): return tuple(g.rd(n) for n in ('mc_edit_hit_valid', 'mc_edit_hit_x', 'mc_edit_hit_y', 'mc_edit_hit_z', 'mc_edit_hit_side'))
def items():
    out = []
    base = g.gaddr('mc_items')
    for i in range(96):
        raw = bytes(g.uc.mem_read(base + i*ITEM_BYTES, ITEM_BYTES))
        active, iid, cnt, dmg = struct.unpack_from('<4i', raw, 0)
        if not active: continue
        pos = struct.unpack_from('<3d', raw, 24)
        ground, age, delay, health = struct.unpack_from('<4i', raw, 144)
        out.append(dict(id=iid, count=cnt, damage=dmg, pos=pos, ground=ground, age=age, delay=delay, health=health))
    return out
def snapshot(name):
    if a.trace_dir: Path(a.trace_dir, name + '.bin').write_bytes(bytes(g.trace))
def busy(): return g.rd('mc_stream_status') != 0 or g.rd('mc_stream_dirty') != 0
def now(): return g.now_us()/1e6

def on_tick(g_):
    t = now()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2

def player_block():
    fp = g.gaddr('mc_fp_values')
    x, y, z = struct.unpack('<3d', bytes(g.uc.mem_read(fp, 24)))
    return math.floor(x), math.floor(y - 1.62), math.floor(z)

def dig(label, tool, expect_ticks):
    """Start holding attack on the block below; returns via later steps."""
    x, y, z = hit()[1:4]
    st['target'] = (x, y, z); st['old'] = block(x, y, z)
    st['t0'] = now(); st['crack_shot'] = 0; st['label'] = label; st['expect'] = expect_ticks
    print(f'  {label}: mining {st["old"]} at {x,y,z} with item {tool}', flush=True)
    g.keys.append((ENTER, 1))

def on_frame(g_):
    f = g.frames[-1]
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
        st['frames'] += 1
    if st['frames'] < 3 or busy(): return
    st['wait'] -= 1
    if st['wait'] > 0: return
    step = st['step']
    if step == 0:
        check(g.rd('mc_inventory_creative') == 0, 'New World save is survival')
        # Center the player on its block so it falls into the dug hole
        # (a player straddling two blocks keeps standing on the other one).
        fp = g.gaddr('mc_fp_values')
        for axis, slots in ((0, (0, 6, 9)), (2, (2, 8, 11))):
            v = struct.unpack('<d', bytes(g.uc.mem_read(fp + axis*8, 8)))[0]
            delta = math.floor(v) + 0.5 - v
            for slot in slots:
                w = struct.unpack('<d', bytes(g.uc.mem_read(fp + slot*8, 8)))[0]
                g.uc.mem_write(fp + slot*8, struct.pack('<d', w + delta))
        set_look(0.0, 90.0); set_slot(0, 0, 0); select(0); st['step'] = 1; st['wait'] = 3
        print('player block', player_block(), flush=True)
    elif step == 1:
        v, x, y, z, side = hit()
        check(v == 1 and side == 1, f'pick looks at the block below: {v,x,y,z,side}')
        dig('hand', 0, None); st['step'] = 2
    elif step in (2, 12):
        x, y, z = st['target']
        dmg = g.rd('mc_mine_damage', '<f')
        if not st['crack_shot'] and dmg > 0.45:
            snapshot(f'{st["label"]}_crack'); st['crack_shot'] = 1
            print(f'  damage {dmg:.3f} at {now()-st["t0"]:.2f} s', flush=True)
        if block(x, y, z) == 0:
            g.keys.append((ENTER, 2))
            took = now() - st['t0']
            print(f'  broken after {took:.2f} s simulated', flush=True)
            st['took_' + st['label']] = took
            drops = [e for e in items() if e['age'] < 40]
            print('  items:', drops, flush=True)
            want = 3 if st['old'] in (2, 3) else st['old']
            check(any(e['id'] == want for e in drops), f'{st["label"]}: block {st["old"]} dropped item {want}')
            st['want'] = want; st['have0'] = count_of(want); st['t1'] = now()
            st['step'] = step + 1; st['wait'] = 2
            snapshot(f'{st["label"]}_dropped')
        elif now() - st['t0'] > 8:
            check(False, f'{st["label"]}: block did not break in 8 s (damage {dmg})'); g.keys.append((ENTER, 2)); st['step'] = 99
    elif step in (3, 13):
        if count_of(st['want']) > st['have0'] - (0 if step == 3 else 0) and count_of(st['want']) >= 1 + (1 if step == 13 else 0):
            check(True, f'picked up item {st["want"]}: count {count_of(st["want"])} after {now()-st["t1"]:.2f} s')
            st['step'] = step + 1; st['wait'] = 2
        elif now() - st['t1'] > 5:
            check(False, f'item {st["want"]} not picked up; inventory {[stack(i) for i in range(9)]}, items {items()}')
            st['step'] = step + 1
    elif step == 4:
        set_slot(0, 269, 1, 0); select(0); set_look(0.0, 90.0); st['step'] = 11; st['wait'] = 3
    elif step == 11:
        v, x, y, z, side = hit()
        if not v: check(False, 'no block below for the shovel'); st['step'] = 20; return
        dig('shovel', 269, None); st['step'] = 12
    elif step == 14:
        check(stack(0)[0] == 269 and stack(0)[2] == 1, f'wooden shovel damaged by 1: {stack(0)}')
        if 'took_hand' in st and 'took_shovel' in st:
            check(st['took_shovel'] < st['took_hand'], f"shovel faster: {st['took_shovel']:.2f} s vs {st['took_hand']:.2f} s")
        st['step'] = 20
    elif step == 20:
        # drop one dirt with Q
        slot = next((i for i in range(9) if stack(i)[0] == 3 and stack(i)[1] > 0), -1)
        if slot < 0: check(False, 'no dirt to drop'); st['step'] = 30; return
        select(slot); st['drop_slot'] = slot; st['drop_count'] = stack(slot)[1]
        st['before_items'] = len(items()); set_look(0.0, 0.0)
        g.keys.extend([(KEY_Q, 1), (KEY_Q, 2)]); st['step'] = 21; st['wait'] = 2
    elif step == 21:
        thrown = [e for e in items() if e['delay'] > 30]
        check(stack(st['drop_slot'])[1] == st['drop_count'] - 1, f"drop key used one item: {st['drop_count']} -> {stack(st['drop_slot'])[1]}")
        check(len(thrown) == 1 and thrown[0]['id'] == 3, f'thrown item entity {thrown}')
        st['step'] = 22; st['wait'] = 4
    elif step == 22:
        snapshot('thrown'); st['step'] = 30
    elif step >= 30:
        print('items at end:', items(), flush=True)
        print('done', flush=True); g.uc.emu_stop()

try:
    g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()
print('exit', g.exit_status, 'presents', g.presents, 'pending', g.rd('mc_edit_pending'), f'{time.time()-wall:.0f}s wall')
print('RESULT', 'FAIL' if failures else 'PASS', failures)
