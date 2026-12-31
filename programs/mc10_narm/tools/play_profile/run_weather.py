"""What rain, snow, lightning and particles cost in the real MC10 image.

    python run_weather.py game.narm game.map --root W --part P [--trace DIR] [--prof] [--dry]

P is rain, snow (every rainy column made a snowy one), storm, torches (24 torches
and 2 burning furnaces), fire (nine fires), or break (blocks broken one after
another), in the saved world in Creative mode. --dry does the same without the
rain or the blocks, to compare with. Prints the CPU's time per frame as
mc10_play.py models it and how many particles there were.
"""
import argparse, collections, gzip, math, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
FW = Path(__file__).resolve().parents[2]; ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--part', choices=('rain', 'snow', 'storm', 'torches', 'fire', 'break'), required=True)
p.add_argument('--ticks', type=int, default=60); p.add_argument('--prof', action='store_true'); p.add_argument('--dry', action='store_true')
p.add_argument('--limit', type=int, default=85); p.add_argument('--pitch', type=float, default=8.0)
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; wall = time.time(); pictures = []
if root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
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
        if not calls and not keep: return
        if not keep:
            keep['lr'] = u.reg_read(UC_ARM_REG_LR); keep['sp'] = u.reg_read(UC_ARM_REG_SP); keep['args'] = [u.reg_read(r) for r in ARGS]; u.reg_write(UC_ARM_REG_SP, (keep['sp'] & ~7) - 16)
        if not calls:
            u.reg_write(UC_ARM_REG_LR, keep['lr']); u.reg_write(UC_ARM_REG_SP, keep['sp'])
            for r, v in zip(ARGS, keep['args']): u.reg_write(r, v)
            keep.clear(); return
        name, *args = calls.popleft()
        for r, v in zip(ARGS, args): u.reg_write(r, v & 0xffffffff)
        u.reg_write(UC_ARM_REG_LR, at | 1); u.reg_write(UC_ARM_REG_PC, start[name] | 1)
    g.uc.hook_add(UC_HOOK_CODE, enter, begin=at, end=at)
def put(x, y, z, b, m=None): calls.append(('mc_edit_set_notify', x, y, z, b)); m is None or calls.append(('mc_edit_set_metadata', x, y, z, m))
def weather():
    if a.dry or a.part not in ('rain', 'snow', 'storm'): return
    wf('mc_world_rain_strength', 1.0)
    if a.part == 'snow':
        c = g.gaddr('mc_rain_columns'); v = struct.unpack('<1024I', bytes(g.uc.mem_read(c, 4096)))
        g.uc.mem_write(c, struct.pack('<1024I', *(q & ~768 | 512 if q & 255 != 255 and q & 768 else q for q in v)))
    if a.part == 'storm': wf('mc_world_thunder_strength', 1.0)
def game():
    """Yields game ticks."""
    ex, ey, ez = eye(); st['log'] = 0; yield 3
    best = None
    for yaw in range(0, 360, 15):
        cx, cz = int(ex - math.sin(math.radians(yaw)) * 6 // 1), int(ez + math.cos(math.radians(yaw)) * 6 // 1)
        h = [ground(cx + i, cz + k) for i in range(-3, 4) for k in range(-3, 4) if block(cx + i, 60, cz + k) is not None]
        if len(h) == 49 and (best is None or max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3 < best[0]): best = (max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3, yaw, cx, h[24], cz)
    _, yaw, cx, cy, cz = best; g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', float(yaw), a.pitch)); print('place', cx, cy, cz, 'eye', eye(), 'yaw', yaw)
    if a.part in ('torches', 'fire', 'break'):
        for i in range(-3, 4):
            for k in range(-3, 4):
                for y in range(cy + 1, cy + 7):
                    if block(cx + i, y, cz + k): put(cx + i, y, cz + k, 0)
                put(cx + i, cy, cz + k, 1)
        yield 3
        if a.part == 'torches' and not a.dry:
            for i in range(-3, 4, 2):
                for k in range(-3, 4): put(cx + i, cy + 1, cz + k, 50, 5) if (i + k) % 2 or abs(k) == 3 else 0
            for i in (-1, 1):
                put(cx + i, cy + 1, cz, 62)
                calls.extend(('mc_edit_set_metadata', cx + i, cy + 1, cz, m) for m in ([4, 5, 2, 3][[(-1, 0), (1, 0), (0, -1), (0, 1)].index(min([(-1, 0), (1, 0), (0, -1), (0, 1)], key=lambda q: math.hypot(cx + q[0] * 3 - ex, cz + q[1] * 3 - ez)))],))
        if a.part == 'fire' and not a.dry:
            for i in (-2, 0, 2):
                for k in (-2, 0, 2): put(cx + i, cy, cz + k, 87); put(cx + i, cy + 1, cz + k, 51)
    yield 40; pictures.append(('before', g.presents)); st['log'] = 1; t = ticks(); seen = set()
    if a.part == 'storm' and not a.dry: calls.append(('mc_bolt_new', cx, ground(cx, cz) + 1, cz, 1)) ; st['bolt'] = 1
    n = 0
    while n < a.ticks:
        if a.part == 'break' and not a.dry and n // 12 != st.get('dug'):
            st['dug'] = n // 12; q = [2, 1, 3, 17, 18, 12][st['dug'] % 6]; put(cx + 1, cy + 1, cz, q); calls.append(('mc_edit_remove_block', cx + 1, cy + 1, cz))
        yield 1; n = ticks() - t
        for at in ((1, 3, 5, 9, 14, 30) if a.part in ('storm', 'break') else (2, 30, 55)):
            if n >= at and at not in seen: seen.add(at); pictures.append((f't{n}', g.presents))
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
    if flow['game'] is not None: weather()
    if st.get('log'):
        rows.append((g.now_us() - st['last'], ticks() - st['ticks'], g.rd('mc_part_count') if 'mc_part_count' in g.globals else 0, 0, g.frames[-1].get('heap_bytes', 0)))
        if a.prof: profs.append(dict(g.prof)); g.prof = collections.Counter()
    elif a.prof: g.prof = collections.Counter()
    st['last'] = g.now_us(); st['ticks'] = ticks()
    if flow['game'] is None: flow['game'] = game(); st['wait'] = 0; g.late_hooks = [inject]; g.flush_req = True; g.raw_stop(); return
    if ticks() < st['wait']: return
    try: st['wait'] = ticks() + next(flow['game'])
    except StopIteration: g.uc.emu_stop()
# Where the drops come down: the places across each column that its strips take, and where they splash.
drops = collections.defaultdict(set); splashes = []
def watch():
    from unicorn.arm_const import UC_ARM_REG_LR
    lo, hi = start['mc_weather_draw'], min(x for x, n in g.funcs if x > start['mc_weather_draw'])
    def quad(u, address, size, d):
        if not lo <= u.reg_read(UC_ARM_REG_LR) < hi: return
        v = struct.unpack('<20f', bytes(u.mem_read(u.reg_read(UC_ARM_REG_R0), 80))); x, z = (v[0] + v[5]) / 2, (v[2] + v[7]) / 2
        drops[math.floor(x), math.floor(z)].add((round(x, 2), round(z, 2)))
    def splash(u, address, size, d):
        if u.reg_read(UC_ARM_REG_R0) == 9: splashes.append((u.reg_read(UC_ARM_REG_R1), u.reg_read(UC_ARM_REG_R3)) + struct.unpack('<f', bytes(u.mem_read(u.reg_read(UC_ARM_REG_SP), 4))))
    g.uc.hook_add(UC_HOOK_CODE, quad, begin=start['mc_gpu_world_quad'], end=start['mc_gpu_world_quad']); g.uc.hook_add(UC_HOOK_CODE, splash, begin=start['mc_part_at'], end=start['mc_part_at'])
if a.part in ('rain', 'snow') and not a.dry: watch()
g.run(on_frame, on_tick)
if a.part in ('rain', 'snow') and not a.dry:
    n = sorted(len(q) for q in drops.values()); m = n[len(n) // 2]
    print('PASS' if m >= 8 else 'FAIL', f'{len(n)} columns; places across a column: middle {m}, least {n[0]}, most {n[-1]}')
    if splashes: print(f'splashes: {len(splashes)}, in {len({q[:2] for q in splashes})} columns, {len({(q[0], q[1], round(q[2], 3)) for q in splashes})} places')
if a.trace: (Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
v = sorted(r[0] / 1000 for r in rows); n = len(v)
if v and v[-1] > 3 * v[n // 2] or a.part == 'break': print('frames, ms:', ' '.join(f'{r[0] / 1000:.0f}/{r[1]}' for r in rows))
if v: print(f'{a.part}{" dry" if a.dry else ""}: {n} frames, median {v[n // 2]:.1f} ms, slowest {v[-1]:.1f}; particles {sum(r[2] for r in rows) / n:.0f}, at most {max(r[2] for r in rows)}; {sum(r[4] for r in rows) / n / 1024:.1f} KB sent a frame')
if a.prof:
    by = collections.Counter()
    for q in profs:
        for at, k in q.items(): by[g.func_of(at)] += k * (a.cpi_fast if g.fast_text <= at < g.fast_text + 0x40000 else a.cpi_text) / 375000 / len(profs)
    print('a frame: ' + ', '.join(f'{k} {x:.2f}' for k, x in by.most_common(30)))
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_tint_error', 'mc_render_list_error', 'mc_save_errors')}, f'{time.time() - wall:.0f} s')
