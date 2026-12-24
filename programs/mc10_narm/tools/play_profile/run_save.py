"""World saving check on the real MC10 image (Unicorn), plus an independent
reader for what it wrote.

    python run_save.py game.narm game.map --root W --fresh     # play + save
    python run_save.py game.narm game.map --root W --reload    # load it again

The play run (creative) breaks the block under the player, throws one item
with Q and quits through the pause menu's exit, which saves the world. The
script then parses the region record and level.dat with its own NBT and
zlib/gzip decoding (Python's zlib), and checks the block, the item entity,
the chunk's other tags and the player. The reload run loads the saved world
and checks the hole and the restored item entity in memory.
"""
import argparse, gzip, json, math, shutil, struct, sys, time, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER = 0x28; KEY_Q = 0x14
CHUNK_BYTES = 116; STATE_OFFSET = 92; ITEM_BYTES = 180

# ------------------------------------------------------------ NBT reader
def nbt_payload(d, at, t):
    if t == 1: return struct.unpack_from('>b', d, at)[0], at+1
    if t == 2: return struct.unpack_from('>h', d, at)[0], at+2
    if t == 3: return struct.unpack_from('>i', d, at)[0], at+4
    if t == 4: return struct.unpack_from('>q', d, at)[0], at+8
    if t == 5: return struct.unpack_from('>f', d, at)[0], at+4
    if t == 6: return struct.unpack_from('>d', d, at)[0], at+8
    if t == 7:
        n = struct.unpack_from('>i', d, at)[0]; return bytes(d[at+4:at+4+n]), at+4+n
    if t == 8:
        n = struct.unpack_from('>H', d, at)[0]; return d[at+2:at+2+n].decode('utf-8', 'replace'), at+2+n
    if t == 9:
        et = d[at]; n = struct.unpack_from('>i', d, at+1)[0]; at += 5; out = []
        for _ in range(n):
            v, at = nbt_payload(d, at, et); out.append(v)
        return out, at
    if t == 10:
        out = {}
        while True:
            et = d[at]; at += 1
            if et == 0: return out, at
            n = struct.unpack_from('>H', d, at)[0]; name = d[at+2:at+2+n].decode('utf-8', 'replace'); at += 2+n
            v, at = nbt_payload(d, at, et); out[name] = v
    raise ValueError(f'bad tag {t} at {at}')
def nbt_root(d):
    assert d[0] == 10, 'root is not a compound'
    n = struct.unpack_from('>H', d, 1)[0]
    v, at = nbt_payload(d, 3+n, 10)
    assert at == len(d), f'trailing bytes: {at} of {len(d)}'
    return v

def read_chunk(region, cx, cz):
    raw = region.read_bytes()
    assert len(raw) % 4096 == 0, f'region size {len(raw)} not sector aligned'
    i = (cx & 31) + (cz & 31)*32
    loc = struct.unpack_from('>I', raw, i*4)[0]
    sector, count = loc >> 8, loc & 255
    assert sector >= 2 and sector + count <= len(raw)//4096, f'bad location {sector},{count}'
    length, comp = struct.unpack_from('>IB', raw, sector*4096)
    assert length - 1 <= count*4096 - 5 and comp == 2, (length, comp)
    data = zlib.decompress(raw[sector*4096+5:sector*4096+4+length])
    # every other chunk's sectors must not overlap this one
    used = {}
    for j in range(1024):
        l = struct.unpack_from('>I', raw, j*4)[0]
        for s in range(l >> 8, (l >> 8) + (l & 255)):
            assert s not in used or l == 0, f'sector {s} shared by entries {used[s]} and {j}'
            used[s] = j
    return nbt_root(data), struct.unpack_from('>I', raw, 4096 + i*4)[0]

# ------------------------------------------------------------ the run
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--fresh', action='store_true'); p.add_argument('--reload', action='store_true')
p.add_argument('--options')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
p.add_argument('--trace'); p.add_argument('--profile-load', action='store_true'); p.add_argument('--f3', action='store_true')
a = p.parse_args()
a.watch = ''; a.walk = 0

root = Path(a.root)
if a.fresh or not root.exists():
    if root.exists(): shutil.rmtree(root)
    (root/'MC10').mkdir(parents=True)
    shutil.copytree(FW/'MC10/saves', root/'MC10/saves')
shutil.copy(a.image, root/'MC10/mc10_narm.narm')
state_file = root/'save_check.json'

g = Game(a)
st = {'s': 0, 'frames': 0, 'step': 0, 'wait': 0}
failures = []; wall = time.time()
def check(cond, what):
    print(('PASS ' if cond else 'FAIL ') + what, flush=True)
    if not cond: failures.append(what)
def chunk_base(i): return g.gaddr('mc_runtime_chunks') + i*CHUNK_BYTES
def slot_of(x, z):
    for i in range(12):  # MC_RUNTIME_CHUNKS
        b = chunk_base(i)
        state = struct.unpack('<i', bytes(g.uc.mem_read(b+STATE_OFFSET, 4)))[0]
        px, pz = struct.unpack('<ii', bytes(g.uc.mem_read(b+20, 8)))
        if state == 1 and px == x >> 4 and pz == z >> 4: return i
    return -1
def block(x, y, z):
    i = slot_of(x, z); assert i >= 0
    ptr = struct.unpack('<I', bytes(g.uc.mem_read(chunk_base(i), 4)))[0]
    return g.uc.mem_read(ptr + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def hit(): return tuple(g.rd(n) for n in ('mc_edit_hit_valid', 'mc_edit_hit_x', 'mc_edit_hit_y', 'mc_edit_hit_z', 'mc_edit_hit_side'))
def set_look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def set_slot(index, item, count, damage=0):
    g.uc.mem_write(g.gaddr('mc_inventory_slots') + index*20, struct.pack('<5i', item, count, damage, 0, 0))
def items():
    out = []; base = g.gaddr('mc_items')
    for i in range(96):
        raw = bytes(g.uc.mem_read(base + i*ITEM_BYTES, ITEM_BYTES))
        active, iid, cnt, dmg = struct.unpack_from('<4i', raw, 0)
        if active: out.append(dict(id=iid, count=cnt, damage=dmg, pos=struct.unpack_from('<3d', raw, 24)))
    return out
def busy(): return g.rd('mc_stream_status') != 0 or g.rd('mc_stream_dirty') != 0
def now(): return g.now_us()/1e6

def on_tick(g_):
    t = now()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['step'] == 4 and t > st['exit_at'] + 4:
        # Saved and back in the world list, which draws nothing while idle.
        print(f'  exit + save took {time.time()-st["t_exit"]:.0f} s wall; chunks written {g.rd("mc_save_chunks_written")}, errors {g.rd("mc_save_errors")}', flush=True)
        check(g.rd('mc_save_errors') == 0, 'no save errors'); st['step'] = 5; g.uc.emu_stop()
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2

def on_frame(g_):
    f = g.frames[-1]
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
        st['frames'] += 1
    if st['frames'] < 3 or busy(): return
    st['wait'] -= 1
    if st['wait'] > 0: return
    step = st['step']
    if a.reload:
        want = json.loads(state_file.read_text())
        x, y, z = want['hole']
        check(block(x, y, z) == 0, f'saved hole at {x,y,z} is still open after reload (id {block(x, y, z)})')
        its = [e for e in items() if e['id'] == want['item']]
        slot = struct.unpack('<2i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots'), 8)))
        # It lies next to the player, who may already have picked it up again.
        check(slot == (want['item'], 5) or slot == (want['item'], 4) and any(abs(e['pos'][0]-want['item_pos'][0]) < 2 for e in its),
              f'thrown item entity restored: slot 0 {slot}, items {its}')
        g.uc.emu_stop(); return
    if step == 0:
        g.wr('mc_inventory_creative', 1); set_look(0.0, 90.0); set_slot(0, 3, 5); g.wr('mc_inventory_selected', 0)
        st['step'] = 1; st['wait'] = 3
    elif step == 1:
        v, x, y, z, side = hit(); st['hole'] = (x, y, z)
        print(f'  breaking {block(x, y, z)} at {x,y,z}', flush=True)
        g.wr('mc_edit_attack_presses', 1); st['step'] = 2; st['wait'] = 3
    elif step == 2:
        check(block(*st['hole']) == 0, 'block broken')
        set_look(0.0, 0.0); g.keys.extend([(KEY_Q, 1), (KEY_Q, 2)]); st['step'] = 3; st['wait'] = 4
    elif step == 3:
        # The world may hold older items of its own; the thrown one is new.
        its = [e for e in items() if e['id'] == 3]; print('  thrown items', its, flush=True)
        check(len(its) == 1 and its[0]['id'] == 3, 'one thrown dirt item')
        st['item_pos'] = its[0]['pos'] if its else (0, 0, 0)
        fp = g.gaddr('mc_fp_values')
        st['player'] = struct.unpack('<3d', bytes(g.uc.mem_read(fp, 24)))
        st['t_exit'] = time.time()
        g.wr('mc_game_exit', 1); st['step'] = 4; st['exit_at'] = now()

try:
    g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()

if not a.reload and 'hole' in st:
    world = next((root/'MC10/saves').iterdir())
    x, y, z = st['hole']; cx, cz = x >> 4, z >> 4
    region = world/'region'/f'r.{cx >> 5}.{cz >> 5}.mcr'
    try:
        chunk, stamp = read_chunk(region, cx, cz)
        lv = chunk['Level']
        check(lv['xPos'] == cx and lv['zPos'] == cz, f'chunk coords {lv["xPos"]},{lv["zPos"]}')
        for k, n in (('Blocks', 32768), ('Data', 16384), ('SkyLight', 16384), ('BlockLight', 16384), ('HeightMap', 256)):
            check(len(lv[k]) == n, f'{k} length {len(lv[k])}')
        b = lv['Blocks'][(x & 15) << 11 | (z & 15) << 7 | y]
        check(b == 0, f'saved hole: block {b}')
        ents = lv['Entities']
        print('  entities', [e.get('id') for e in ents], 'tile entities', len(lv['TileEntities']), 'stamp', stamp, flush=True)
        ix, iz = st['item_pos'][0], st['item_pos'][2]
        if (math.floor(ix) >> 4, math.floor(iz) >> 4) == (cx, cz):
            it = [e for e in ents if e.get('id') == 'Item' and e['Item']['id'] == 3]
            check(len(it) == 1 and it[0]['Item']['id'] == 3 and it[0]['Item']['Count'] == 1, f'item entity saved: {it}')
    except Exception as e:
        import traceback; traceback.print_exc(); check(False, f'region read: {e}')
    try:
        level = nbt_root(gzip.decompress((world/'level.dat').read_bytes()))
        d = level['Data']; pl = d['Player']
        print('  level', {k: v for k, v in d.items() if k != 'Player'}, flush=True)
        print('  player keys', sorted(pl.keys()), flush=True)
        check(all(abs(pl['Pos'][i] - st['player'][i]) < 1e-6 for i in (0, 2)), f'player Pos {pl["Pos"]} vs {st["player"]}')
        inv = {e['Slot']: (e['id'], e['Count']) for e in pl['Inventory']}
        check(inv.get(0) == (3, 4), f'inventory slot 0 after throwing one dirt: {inv.get(0)}')
        check((world/'level.dat_old').exists(), 'level.dat_old kept')
    except Exception as e:
        import traceback; traceback.print_exc(); check(False, f'level.dat read: {e}')
    state_file.write_text(json.dumps({'hole': st['hole'], 'item': 3, 'item_pos': st['item_pos']}))

print('exit', g.exit_status, 'presents', g.presents, f'{time.time()-wall:.0f}s wall')
print('RESULT', 'FAIL' if failures else 'PASS', failures)
