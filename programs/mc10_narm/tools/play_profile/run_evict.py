"""Do edits survive a chunk leaving memory? (Unicorn, the real MC10 image.)

Creative: breaks the block below, flies --distance blocks in +x so the
chunk is evicted, flies back so it is read again (at once, while its record
may still be on its way to the card), checks the hole in memory, quits and
checks it in the region file. While a save is under way the SD folder is
copied: every copy is what losing power there would leave, and must hold
only valid records and a level.dat or level.dat_old that parses.

    python run_evict.py game.narm game.map --root ROOT [--distance 60]
"""
import argparse, gzip, math, shutil, struct, sys, time, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from check_regions import check_root, find
ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--distance', type=float, default=130); p.add_argument('--speed', type=float, default=1.5)
p.add_argument('--copies', type=int, default=24)
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args()
g = Game(a); st = {'s': 0, 'n': 0, 'step': 0, 'dir': 1, 'stops': 0, 'turned': 0}; root = Path(a.root); wall = time.time()
failures, copies, evicted = [], [], []
def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failures.append(what)
def rd(name):
    try: return g.rd(name)
    except KeyError: return 0  # an older build
def dbl(slot): return struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + slot * 8, 8)))[0]
def put(slot, v): g.uc.mem_write(g.gaddr('mc_fp_values') + slot * 8, struct.pack('<d', v))
def slot_of(cx, cz):
    for i in range(26):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if struct.unpack('<i', bytes(g.uc.mem_read(b + 92, 4)))[0] == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (cx, cz): return i
    return -1
def block(x, y, z):
    i = slot_of(x >> 4, z >> 4)
    if i < 0: return None
    at = struct.unpack('<I', bytes(g.uc.mem_read(g.gaddr('mc_runtime_chunks') + i * 116, 4)))[0]
    return g.uc.mem_read(at + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def on_tick(g):
    t = g.now_us() / 1e6
    if time.time() - st.get('said', wall) > 15:
        st['said'] = time.time(); print(f"  {time.time() - wall:.0f} s: frame {st['n']}, step {st['step']}, at {st.get('x', 0) - st.get('x0', 0):.0f} blocks, stream {g.rd('mc_stream_status')} job {g.rd('mc_stream_job')} save {rd('mc_save_io')}", flush=True)
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118); g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + .5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50); g.keys.extend([(ENTER, 1), (ENTER, 2)] * 2); st['s'] = 2
    elif st['step'] == 5 and t > st['at'] + 4: g.uc.emu_stop()
def on_frame(g):
    if st['s'] != 2 or not g.rd('mc_render_terrain_ready'): return
    st['n'] += 1
    if st['n'] < 4: return
    if g.rd('mc_stream_status') < 0: check(False, f"stream error {g.rd('mc_stream_status')} at chunk ({rd('mc_stream_failed_x')}, {rd('mc_stream_failed_z')})"); g.uc.emu_stop(); return
    state = (rd('mc_save_io'), rd('mc_save_io_left'), rd('mc_save_level_part'))
    if (state[0] or state[2]) and state != st.get('state') and len(copies) < a.copies:
        c = root.parent / f'{root.name}_cut{len(copies)}'
        if c.exists(): shutil.rmtree(c)
        shutil.copytree(root / 'MC10/saves', c); copies.append((c, state))
    st['state'] = state
    step = st['step']
    if step == 0:
        g.wr('mc_inventory_creative', 1); g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', 0.0, 90.0)); st['step'] = 1; st['wait'] = 3
    elif step in (1, 2):
        st['wait'] -= 1
        if step == 1 and not g.rd('mc_edit_hit_valid') and st['wait'] > -40: return  # nothing picked yet
        if st['wait'] > 0: return
        if step == 1:
            st['hole'] = tuple(g.rd('mc_edit_hit_' + c) for c in 'xyz'); st['old'] = block(*st['hole'])
            g.wr('mc_edit_attack_presses', 1); st['step'] = 2; st['wait'] = 3
        else:
            check(st['old'] and block(*st['hole']) == 0, f"block {st['old']} at {st['hole']} broken")
            st['x0'] = st['x'] = dbl(0); st['y'] = 95.0; st['step'] = 3
            g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', 0.0, -90.0))  # nothing to draw up there
    elif step == 3:
        st['x'] += a.speed * st['dir']; gone = slot_of(st['hole'][0] >> 4, st['hole'][2] >> 4) < 0
        if gone and st['dir'] > 0:
            # Turn as soon as the chunk is out of memory.
            evicted.append(state); st['dir'] = -1; print(f"evicted at {st['x'] - st['x0']:.0f} blocks, save state {(rd('mc_save_io'), rd('mc_save_io_left'))}", flush=True)
        if st['x'] - st['x0'] > a.distance: check(False, 'the chunk was never evicted'); g.uc.emu_stop(); return
        if st['dir'] < 0 and not gone:
            check(block(*st['hole']) == 0, 'the hole is there when the chunk is read back'); st['step'] = 4
        for slot, v in ((0, st['x']), (6, st['x']), (9, st['x'])): put(slot, dbl(slot) + v - dbl(0) if slot == 0 else v)
        for slot in (1, 7, 10): put(slot, st['y'])
        put(4, 0.0)
    elif step == 4:
        st['at'] = g.now_us() / 1e6; g.wr('mc_game_exit', 1); st['step'] = 5
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc(); failures.append('exception')
check(bool(evicted) and st['step'] == 5, 'evicted, returned and quit')
check(g.rd('mc_save_errors') == 0, f"no save errors; {g.rd('mc_save_chunks_written')} chunks written")
def saved_block(saves, x, y, z):
    f = next(saves.iterdir()) / 'region' / f'r.{x >> 9}.{z >> 9}.mcr'; d = f.read_bytes(); e = (x >> 4 & 31) + (z >> 4 & 31) * 32
    at = struct.unpack_from('>I', d, e * 4)[0] >> 8; n, c = struct.unpack_from('>IB', d, at * 4096)
    raw = zlib.decompress(d[at * 4096 + 5:at * 4096 + 4 + n]); i = raw.index(b'\x07\x00\x06Blocks') + 13
    return raw[i + ((x & 15) << 11 | (z & 15) << 7 | y)]
n, bad = check_root(root); check(not bad, f'{n} saved chunks valid {bad[:3]}')
check('hole' in st and saved_block(root / 'MC10/saves', *st['hole']) == 0, 'the hole is in the region file')
bad_copies = []; seen = {0: 0, st.get('old'): 0}
for c, state in copies:
    n, bad = check_root(c); world = next(c.iterdir()); level = False
    for name in ('level.dat', 'level.dat_old'):
        try: gzip.decompress((world / name).read_bytes()); level = True
        except Exception: pass
    b = saved_block(c, *st['hole'])
    if bad or not level or b not in seen: bad_copies.append((c.name, state, bad[:2], level, b))
    else: seen[b] += 1
    shutil.rmtree(c)
check(copies and not bad_copies, f'{len(copies)} copies taken during saves are valid (hole not yet saved in {seen.get(st.get("old"))}, saved in {seen[0]}) {bad_copies[:3]}')
print(f'{st["n"]} frames, {time.time() - wall:.0f} s wall'); print('RESULT', 'FAIL' if failures else 'PASS', failures)
