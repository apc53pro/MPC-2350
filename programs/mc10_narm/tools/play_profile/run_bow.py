"""Bows, arrows, sword blocking, bottles and beds in the real MC10 image.

    python run_bow.py game.narm game.map --root W --part P [--trace DIR] [--prof]

P is hand (the bow at rest, drawn for 4, 16 and 30 ticks, a sword, blocking, a
water bottle and a potion), third (the same seen from behind and in front),
arrows (a wall full of them), floor, flying, bed (a night in one), or
save and then load with the same --root (arrows in the ground, a player asleep),
in the saved world in Creative mode. Prints the CPU's time per frame.
"""
import argparse, collections, gzip, json, math, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
FW = Path(__file__).resolve().parents[2]; ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--part', choices=('hand', 'third', 'arrows', 'floor', 'flying', 'bed', 'save', 'load'), required=True)
p.add_argument('--prof', action='store_true'); p.add_argument('--arrows', type=int, default=100)
p.add_argument('--limit', type=int, default=85); p.add_argument('--pitch', type=float, default=8.0)
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; wall = time.time(); pictures = []
if a.part != 'load' and root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True, exist_ok=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); a.part == 'load' or shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
for f in (saves / 'New World').glob('level.dat*'):
    d = gzip.open(f).read(); at = d.index(b'\x03\0\x08GameType') + 11
    f.write_bytes(gzip.compress(d[:at] + struct.pack('>i', 1) + d[at + 4:]))
g = Game(a); st = {'wait': 0, 'at': 0.0}
if a.trace: g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True)
start = dict((n, x) for x, n in g.funcs)
calls = collections.deque(); ARGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
def u32(at): return struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
def wf(name, v): g.uc.mem_write(g.gaddr(name), struct.pack('<f', v))
def block(x, y, z):
    for i in range(32):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if u32(b + 92) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4):
            return g.uc.mem_read(u32(b) + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def ground(x, z):
    y = 100
    while block(x, y, z) in (0, 18, 17, 31, 37, 38): y -= 1
    return y
def eye(): return struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
def ticks(): return g.rd('mc_world_clock_ticks')
def inject():
    """Calls waiting in the queue run before the next tick's clicks."""
    at = start['mc_edit_tick']; keep = {}
    def enter(u, x, z, d):
        if not calls and not keep:
            if st.get('use'): u.reg_write(UC_ARM_REG_R1, 1)
            return
        if not keep:
            keep['lr'] = u.reg_read(UC_ARM_REG_LR); keep['sp'] = u.reg_read(UC_ARM_REG_SP); keep['args'] = [u.reg_read(r) for r in ARGS]; u.reg_write(UC_ARM_REG_SP, (keep['sp'] & ~7) - 16)
        if not calls:
            u.reg_write(UC_ARM_REG_LR, keep['lr']); u.reg_write(UC_ARM_REG_SP, keep['sp'])
            for r, v in zip(ARGS, keep['args']): u.reg_write(r, v)
            keep.clear(); return enter(u, x, z, d)
        while calls and callable(calls[0]): calls.popleft()()
        if not calls: u.reg_write(UC_ARM_REG_PC, at | 1); return enter(u, x, z, d)
        name, *args = calls.popleft()
        for r, v in zip(ARGS, args): u.reg_write(r, v & 0xffffffff)
        u.reg_write(UC_ARM_REG_LR, at | 1); u.reg_write(UC_ARM_REG_PC, start[name] | 1)
    g.uc.hook_add(UC_HOOK_CODE, enter, begin=at, end=at)
def put(x, y, z, b, m=None): calls.append(('mc_edit_set_notify', x, y, z, b)); m is None or calls.append(('mc_edit_set_metadata', x, y, z, m))
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', float(yaw), float(pitch)))
def hold(item, damage=0, count=1): calls.append(('mc_items_need_icon', item, damage)); calls.append(lambda: g.uc.mem_write(g.gaddr('mc_inventory_slots') + 20 * g.rd('mc_inventory_selected'), struct.pack('<3i', item, count, damage)))
def button(down): st['use'] = down
def survival(): return struct.unpack('<5i', bytes(g.uc.mem_read(g.gaddr('mc_survival') + 21 * 4, 20)))
ARROW = 240; POS = 24  # sizeof(struct MCArrow), offset of its position
def arrows(): return [bytes(g.uc.mem_read(g.gaddr('mc_arrows') + i * ARROW, ARROW)) for i in range(g.rd('mc_arrow_count'))]
tints = []  # what the particles are multiplied by: a critical arrow's go from white to red, and red is the low byte
def tint(u, x, z, d):
    c = struct.unpack('<5I', bytes(u.mem_read(u.reg_read(UC_ARM_REG_SP), 20)))[4]; tints.append((c & 255, c >> 8 & 255, c >> 16 & 255))
def snap(name): pictures.append((name, g.presents + 1))
TAIL = ('prev_yaw', 'prev_pitch', 'tile_x', 'tile_y', 'tile_z', 'in_tile', 'in_data', 'shake', 'in_ground', 'ticks_ground', 'ticks_air', 'critical', 'player', 'mine')
def record(b):
    t = dict(zip(TAIL, struct.unpack('<2f12i', b[-56:]))); return [struct.unpack('<3d', b[POS:POS + 24]), [round(t[k], 3) for k in ('prev_yaw', 'prev_pitch')] + [t[k] for k in ('tile_x', 'tile_y', 'tile_z', 'in_tile', 'in_data', 'in_ground', 'player')]]
def saving(yaw, ex, ez):
    d = [(0, 1), (-1, 0), (0, -1), (1, 0)]; q = round(yaw / 90) % 4; dx, dz = d[q]; bx, bz = int(ex // 1) + dx, int(ez // 1) + dz; by = ground(bx, bz)
    for i in range(3):
        for y in range(1, 4): put(bx + dx * i, by + y, bz + dz * i, 0)
        put(bx + dx * i, by, bz + dz * i, 2)
    hold(261); yield 3
    for i in range(12): calls.append(lambda i=i: look(yaw - 150 + 25 * i, 20 + i * 4)); calls.append(('mc_bow_release', 20)); yield 1
    yield 60; put(bx, by + 1, bz, 26, q); put(bx + dx, by + 1, bz + dz, 26, q + 8); g.set_time(14000); yield 4
    calls.append(('mc_bed_activate', bx, by + 1, bz)); yield 5; print('asleep', survival())
    (root / 'arrows.json').write_text(json.dumps(sorted(record(b) for b in arrows()))); print('arrows', len(arrows()), 'in the ground', sum(record(b)[1][7] for b in arrows()))
    calls.append(('mc_save_world', 1)); yield 3
def compare():
    was = json.loads((root / 'arrows.json').read_text()); now = json.loads(json.dumps(sorted(record(b) for b in arrows())))
    print('awake', survival(), 'eye', eye()); ok = survival()[0] == 0 and was == now
    for x, y in zip(was, now):
        if x != y: print('saved', x, 'loaded', y)
    print('RESULT', 'PASS' if ok else 'FAIL', len(was), 'saved', len(now), 'loaded')
def game():
    """Yields game ticks."""
    ex, ey, ez = eye(); st['log'] = 0; yield 3
    best = None
    for yaw in range(0, 360, 15):
        cx, cz = int(ex - math.sin(math.radians(yaw)) * 5 // 1), int(ez + math.cos(math.radians(yaw)) * 5 // 1)
        h = [ground(cx + i, cz + k) for i in range(-3, 4) for k in range(-3, 4) if block(cx + i, 60, cz + k) is not None]
        if len(h) == 49 and (best is None or max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3 < best[0]): best = (max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3, yaw, cx, h[24], cz)
    _, yaw, cx, cy, cz = best; look(yaw, a.pitch); print('place', cx, cy, cz, 'eye', eye(), 'yaw', yaw); st['log'] = 1
    if a.part in ('hand', 'third'):
        for mode in ((0,) if a.part == 'hand' else (1, 2)):
            g.wr('mc_third_mode', mode); hold(261); yield 12; snap(f'bow{mode}'); button(1)
            for n in (4, 12, 14): yield n; snap(f'drawn{n}_{mode}')
            button(0); yield 3; snap(f'shot{mode}'); yield 4
            yield 2; hold(276); yield 12; snap(f'sword{mode}'); button(1); yield 8; snap(f'block{mode}'); button(0); yield 3
            if mode < 2: hold(373); yield 12; snap(f'water{mode}'); yield 2; hold(373, 8197); yield 12; snap(f'potion{mode}'); yield 2; hold(374); yield 12; snap(f'bottle{mode}'); yield 2
    elif a.part == 'load':
        yield 5; compare()
    elif a.part == 'save':
        yield from saving(yaw, ex, ez)
    elif a.part in ('arrows', 'floor', 'flying'):
        for i in range(-3, 4):
            for k in range(-3, 4):
                for y in range(cy + 1, cy + 7):
                    if block(cx + i, y, cz + k): put(cx + i, y, cz + k, 0)
                put(cx + i, cy, cz + k, 1)
        dx, dz = -math.sin(math.radians(yaw)), math.cos(math.radians(yaw)); sx, sz = (int(math.copysign(1, dx)), 0) if abs(dx) > abs(dz) else (0, int(math.copysign(1, dz)))
        for i in range(-3, 4):
            for y in range(1, 4): put(cx + (3 * sx if sx else i), cy + y, cz + (3 * sz if sz else i), 5)
        hold(261); yield 12; snap('none'); yield 20; print('without arrows', f"{sorted(r[0] / 1000 for r in rows)[len(rows) // 2]:.1f} ms"); rows.clear()
        for i in range(a.arrows):
            t = (i * .618) % 1; calls.append(lambda t=t, i=i: look(yaw - 24 + 48 * t, {'arrows': -8, 'floor': 34, 'flying': -30}[a.part] + {'arrows': 34, 'floor': 26, 'flying': 28}[a.part] * ((i * .273) % 1))); calls.append(('mc_bow_release', 20))
            if i % 8 == 7 and a.part != 'flying': yield 1
        calls.append(lambda: look(yaw, a.pitch)); yield 2; snap('early'); rows.clear(); yield 2 if a.part == 'flying' else 40; snap('late'); print('arrows', g.rd('mc_arrow_count')); yield 25 if a.part == 'arrows' else 3
    else:
        d = [(0, 1), (-1, 0), (0, -1), (1, 0)]; q = round(yaw / 90) % 4; dx, dz = d[q]; bx, bz = int(ex // 1) + dx, int(ez // 1) + dz; by = ground(bx, bz)
        for i in range(-1, 3):
            for k in range(-1, 2):
                x, z = bx + dx * i - dz * k, bz + dz * i + dx * k
                for y in range(1, 5):
                    if block(x, by + y, z): put(x, by + y, z, 0)
                put(x, by, z, 2)
        put(bx, by + 1, bz, 26, q); put(bx + dx, by + 1, bz + dz, 26, q + 8); look(q * 90, 40); hold(355); yield 14; snap('bed')
        calls.append(('mc_bed_activate', bx, by + 1, bz)); yield 4; snap('by_day')
        yield 2; g.set_time(14000); yield 6; snap('night'); calls.append(('mc_bed_activate', bx, by + 1, bz))
        yield 4; snap('sleep5'); print('sleeping', survival()); yield 40; snap('sleep45'); yield 45; snap('sleep90'); print('sleeping', survival()); yield 18; snap('morning'); print('awake', survival(), 'eye', eye()); yield 14; snap('up'); g.wr('mc_third_mode', 1); yield 4; snap('up3')
def menus():
    while g.presents < 2: yield .2
    for x, y in ((160, 118), (160, 50), (160, 50)):
        g.wr('mc_menu_pointer_x', x); g.wr('mc_menu_pointer_y', y); g.keys.extend([(ENTER, 1), (ENTER, 2)]); yield .8 if y == 118 else .1
flow = {'menu': menus(), 'game': None}; rows = []; profs = []
def on_tick(_):
    t = g.now_us() / 1e6
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > a.limit: print('TIME LIMIT'); g.uc.emu_stop(); return
    if flow['menu'] and t > st['at']:
        try: st['at'] = t + next(flow['menu'])
        except StopIteration: flow['menu'] = None; st['at'] = 0; st['frames'] = 0
def on_frame(_):
    if flow['menu'] or 'frames' not in st or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3 or g.rd('mc_stream_status'): return
    if st.get('log'):
        rows.append((g.now_us() - st['last'], ticks() - st['ticks'], g.rd('mc_part_count') if 'mc_part_count' in g.globals else 0, 0, g.frames[-1].get('heap_bytes', 0)))
        if a.prof: profs.append(dict(g.prof)); g.prof = collections.Counter()
    elif a.prof: g.prof = collections.Counter()
    st['last'] = g.now_us(); st['ticks'] = ticks()
    if flow['game'] is None: flow['game'] = game(); st['wait'] = 0; g.late_hooks = [inject, lambda: g.uc.hook_add(UC_HOOK_CODE, tint, begin=start['mc_gpu_billboard'], end=start['mc_gpu_billboard'])]; g.flush_req = True; g.raw_stop(); return
    if ticks() < st['wait']: return
    try: st['wait'] = ticks() + next(flow['game'])
    except StopIteration: g.uc.emu_stop()
g.run(on_frame, on_tick)
if a.trace: (Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
v = sorted(r[0] / 1000 for r in rows); n = len(v)
if v and v[-1] > 3 * v[n // 2]: print('frames, ms:', ' '.join(f'{r[0] / 1000:.0f}/{r[1]}' for r in rows))
if v: print(f'{a.part}: {n} frames, median {v[n // 2]:.1f} ms, slowest {v[-1]:.1f}; {sum(r[4] for r in rows) / n / 1024:.1f} KB sent a frame')
if a.prof:
    by = collections.Counter()
    for q in profs:
        for at, k in q.items(): by[g.func_of(at)] += k * (a.cpi_fast if g.fast_text <= at < g.fast_text + 0x40000 else a.cpi_text) / 375000 / len(profs)
    print('a frame: ' + ', '.join(f'{k} {x:.2f}' for k, x in by.most_common(30)))
if a.part == 'flying':
    odd = [c for c in tints if max(c) - min(c) > 1]; print('particle colors', 'PASS' if odd and all(r >= g_ >= b for r, g_, b in odd) else 'FAIL', len(odd), 'colored of', len(tints), odd[:3])
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_tint_error', 'mc_render_list_error', 'mc_save_errors')}, f'{time.time() - wall:.0f} s')
