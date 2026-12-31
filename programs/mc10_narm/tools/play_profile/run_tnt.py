"""What fire and explosions cost in the real MC10 image (Unicorn).

    python run_tnt.py game.narm game.map --root W --part one|cube|field|fire [--trace DIR] [--prof]
    python run_tnt.py game.narm game.map --root W --part strike|load [--trace DIR]

Opens the saved world in Creative mode, puts TNT or wood and fire some blocks
in front of the player by calling mc_edit_set_notify between two ticks, and
prints the time from each frame to the next while it burns: the CPU's, as
mc10_play.py models it. --prof lists the functions of the slowest frames.

strike plays in Survival mode through the game's own controls: flint and steel
on stone, a hit that puts the fire out, a struck block of TNT, a portal frame,
an explosion that hurts, and lit TNT in the saved world. load opens that world
again (same --root) and finds it still lit.
"""
import argparse, collections, gzip, math, os, shutil, struct, sys, time, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
FW = Path(__file__).resolve().parents[2]
ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--part', choices=('one', 'cube', 'field', 'fire', 'rest', 'strike', 'load'), required=True)
p.add_argument('--ticks', type=int, default=150); p.add_argument('--prof', action='store_true'); p.add_argument('--survival', action='store_true')
p.add_argument('--far', type=int); p.add_argument('--limit', type=int, default=85)
a = p.parse_args(); play = a.part in ('strike', 'load'); a.survival |= play; a.far = a.far or (4 if play else 11); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; wall = time.time(); pictures = []
failures = []; checked = []
if a.part != 'load' and root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True, exist_ok=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm')
if a.part != 'load': shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
for f in (saves / 'New World').glob('level.dat*'):
    d = gzip.open(f).read(); at = d.index(b'\x03\0\x08GameType') + 11
    f.write_bytes(gzip.compress(d[:at] + struct.pack('>i', 0 if a.survival else 1) + d[at + 4:]))
g = Game(a); st = {'wait': 0, 'at': 0.0}
if a.trace: g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True)
start = dict((n, x) for x, n in g.funcs)
calls = collections.deque(); ARGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
def u32(at): return struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
def block(x, y, z):
    for i in range(32):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if u32(b + 92) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4):
            return g.uc.mem_read(u32(b) + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    checked.append(what)
    if not ok: failures.append(what)
def slot(): return struct.unpack('<3i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots'), 12)))
def look(x, y, z):
    dx, dy, dz = (q - p for p, q in zip(eye(), (x, y, z)))
    g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', math.degrees(math.atan2(dz, dx)) - 90, -math.degrees(math.atan2(dy, math.hypot(dx, dz)))))
def tnt(): return [struct.unpack('<i', bytes(g.uc.mem_read(g.gaddr('mc_tnt') + i * ITEM + AGE, 4)))[0] for i in range(g.rd('mc_tnt_count'))]
ITEM = 184; AGE = 148  # struct MCWorldItem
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
            for r, v in zip(ARGS, keep['args']): u.reg_write(r, v)  # the clicks held down
            keep.clear(); return
        name, *args = calls.popleft()
        for r, v in zip(ARGS, args): u.reg_write(r, v & 0xffffffff)
        u.reg_write(UC_ARM_REG_LR, at | 1); u.reg_write(UC_ARM_REG_PC, start[name] | 1)
    g.uc.hook_add(UC_HOOK_CODE, enter, begin=at, end=at)
def put(x, y, z, b): calls.append(('mc_edit_set_notify', x, y, z, b))
def strike(cx, cy, cz):
    use = lambda: g.wr('mc_edit_use_presses', 1); hit = lambda: g.wr('mc_edit_attack_presses', 1)
    ex, ey, ez = eye()
    for i in range(-3, 4):
        for k in range(-3, 4):
            put(cx + i, cy, cz + k, 1)
            for y in range(cy + 1, cy + 8): put(cx + i, y, cz + k, 0) if block(cx + i, y, cz + k) else 0
    g.uc.mem_write(g.gaddr('mc_inventory_slots'), struct.pack('<5i', 259, 1, 0, 0, 0)); yield 4
    look(cx + .5, cy + 1, cz + .5); yield 2; use(); yield 2
    check(block(cx, cy + 1, cz) == 51 and slot() == (259, 1, 1), f'flint and steel lights the stone: block {block(cx, cy + 1, cz)}, item {slot()}'); pictures.append(('fire', g.presents)); yield 3
    hit(); yield 2; check(block(cx, cy + 1, cz) == 0 and block(cx, cy, cz) == 1, 'a hit on the stone puts the fire out')
    put(cx, cy + 1, cz, 46); yield 2; look(cx + .5, cy + 1.5, cz + .5); yield 2; hit(); yield 2
    check(block(cx, cy + 1, cz) == 0 and g.rd('mc_tnt_count') == 1 and slot() == (259, 1, 1), f'TNT struck with it is lit: {tnt()}, item {slot()}')
    for i in range(16): pictures.append((f'lit{i}', g.presents)) if i % 5 == 1 else 0; yield 1
    while tnt() and tnt()[0] > 5: yield 1
    pictures.append(('last', g.presents)); yield 2; g.wr('mc_tnt_count', 0)
    ax, az = (0, 1) if abs(cx - ex) > abs(cz - ez) else (1, 0)
    for i in range(-1, 3):
        for y in range(5):
            if i in (-1, 2) or y in (0, 4): put(cx + i * ax, cy + y, cz + i * az, 49)
    yield 3; look(cx + .5, cy + 1, cz + .5); yield 2; use(); yield 2; inside = lambda: [block(cx + i * ax, cy + y, cz + i * az) for i in (0, 1) for y in (1, 2, 3)]
    check(inside() == [90] * 6, f'a frame of obsidian becomes a portal: {inside()}'); pictures.append(('portal', g.presents + 1)); yield 5
    put(cx - ax, cy + 2, cz - az, 0); yield 3; check(inside() == [0] * 6, f'and goes out without its frame: {inside()}')
    health = g.rd('mc_inventory_health'); s = 7 / math.hypot(cx + .5 - ex, cz + .5 - ez); x, z = int((ex + (cx + .5 - ex) * s) // 1), int((ez + (cz + .5 - ez) * s) // 1); y = ground(x, z) + 1
    calls.append(('mc_tnt_light', x, y, z)); yield 78
    before = g.rd('mc_blast_total')
    for i in range(12):
        if g.rd('mc_blast_total') > before: break
        yield 1
    yield 1; check(g.rd('mc_blast_total') == before + 1 and 0 < g.rd('mc_inventory_health') < health, f'an explosion 7 blocks away: health {health} to {g.rd("mc_inventory_health")}'); pictures.append(('after', g.presents))
    g.wr('mc_inventory_health', 20); yield 4; calls.append(('mc_tnt_light', x, y + 3, z)); yield 8; fuse = tnt(); calls.append(('mc_save_world', 1)); yield 1
    for f in (saves / 'New World/region').glob('*'):
        raw = f.read_bytes()
        for i in range(1024):
            at = struct.unpack_from('>I', raw, i * 4)[0] >> 8
            if not at: continue
            try: d = zlib.decompress(raw[at * 4096 + 5:at * 4096 + 4 + struct.unpack_from('>I', raw, at * 4096)[0]])
            except zlib.error: continue
            if b'PrimedTnt' in d: st['saved'] = d[d.index(b'\x01\0\x04Fuse') + 7]
    check('saved' in st and fuse and 0 <= fuse[0] - st['saved'] <= 3, f'the saved world has it, fuse {st.get("saved")}, in the game {fuse}')
def game():
    """Yields game ticks."""
    ex, ey, ez = eye(); st['log'] = 0
    if a.part == 'load': check(len(tnt()) == 1 and 40 < tnt()[0] < 80, f'lit TNT is back, fuse {tnt()}'); return
    yield 3
    best = None
    for yaw in range(0, 360, 15):  # the most level view
        cx, cz = int(ex - math.sin(math.radians(yaw)) * a.far // 1), int(ez + math.cos(math.radians(yaw)) * a.far // 1)
        h = [ground(cx + i, cz + k) for i in range(-3, 4) for k in range(-3, 4) if block(cx + i, 60, cz + k) is not None]
        if len(h) == 49 and (best is None or max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3 < best[0]): best = (max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3, yaw, cx, h[24], cz)
    _, yaw, cx, cy, cz = best; g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', float(yaw), 12.0)); print('place', cx, cy, cz, 'eye', eye(), 'yaw', yaw)
    if a.part == 'strike': yield from strike(cx, cy, cz); return
    for i in range(-4, 5):
        for k in range(-4, 5):
            for y in range(cy + 1, cy + 8):
                if block(cx + i, y, cz + k): put(cx + i, y, cz + k, 0)
    spots = {'one': [(0, 1, 0)], 'cube': [(i, y, k) for i in range(-2, 3) for y in range(1, 6) for k in range(-2, 3)],
             'field': [(i, 1, k) for i in range(-4, 5) for k in range(-4, 5)], 'fire': [], 'rest': []}[a.part]
    for i, y, k in spots: put(cx + i, cy + y, cz + k, 46)
    if a.part == 'fire':
        for i in range(-4, 5):
            for k in range(-4, 5):
                for y in range(1, 5):
                    if abs(i) == 4 or abs(k) == 4 or y == 4: put(cx + i, cy + y, cz + k, 5 if y < 4 else 35)
    yield 14; pictures.append(('before', g.presents)); st['log'] = 1; st['from'] = len(g.frames); yield 6
    if a.part == 'fire':
        for i in (-4, 0, 4): put(cx + i, cy + 5, cz, 51)
    elif spots: put(cx, cy + 1, cz, 0); calls.append(('mc_tnt_light', cx, cy + 1, cz))
    t = ticks(); seen = set()
    while ticks() < t + a.ticks:
        yield 1; n = ticks() - t
        for at in (3, 40, 76, 84, 90, 100, 120, 145):
            if n >= at and at not in seen: seen.add(at); pictures.append((f't{n}', g.presents))
def menus():
    while g.presents < 2: yield .2
    for x, y in ((160, 118), (160, 50), (160, 50)):
        g.wr('mc_menu_pointer_x', x); g.wr('mc_menu_pointer_y', y); g.keys.extend([(ENTER, 1), (ENTER, 2)]); yield .8 if y == 118 else .1
flow = {'menu': menus(), 'game': None}; rows = []; profs = []
def on_tick(_):
    t = g.now_us() / 1e6
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > a.limit: print('TIME LIMIT'); failures.append('time limit') if play else None; g.uc.emu_stop(); return
    if flow['menu'] and t > st['at']:
        try: st['at'] = t + next(flow['menu'])
        except StopIteration: flow['menu'] = None; st['at'] = 0; st['frames'] = 0
def on_frame(_):
    if flow['menu'] or 'frames' not in st or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3 or g.rd('mc_stream_status'): return
    if st.get('log'):
        now = g.now_us()
        row = (now - st['last'], ticks() - st['ticks'], g.rd('mc_tnt_count') if 'mc_tnt_count' in g.globals else 0, g.rd('mc_blast_total') if 'mc_blast_total' in g.globals else 0, g.rd('mc_sched_count'), g.frames[-1].get('heap_bytes', 0))
        rows.append(row)
        if a.prof: profs.append(dict(g.prof)); g.prof = collections.Counter()
    elif a.prof: g.prof = collections.Counter()
    st['last'] = g.now_us(); st['ticks'] = ticks()
    if flow['game'] is None: flow['game'] = game(); st['wait'] = 0; g.late_hooks = [inject]; g.flush_req = True; g.raw_stop(); return
    if ticks() < st['wait']: return
    try: st['wait'] = ticks() + next(flow['game'])
    except StopIteration: g.uc.emu_stop()
g.run(on_frame, on_tick)
if a.trace: (Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
last = 0
for i, r in enumerate(rows):
    mark = f' <- {r[3] - last} explosions' if r[3] != last and i else ''; last = r[3]
    if i < 3 or mark or r[0] > 1.5 * sorted(x[0] for x in rows)[len(rows) // 2]: print(f'frame {i}: {r[0] / 1000:.1f} ms, {r[1]} ticks, {r[2]} lit, {r[4]} pending updates, {r[5] // 1024} KB sent{mark}')
v = sorted(r[0] / 1000 for r in rows)
if v: print(f'{a.part}: {len(v)} frames, median {v[len(v) // 2]:.1f} ms, slowest {v[-1]:.1f}, {v[-2]:.1f}, {v[-3]:.1f} ms; {sum(v) / 1000:.2f} s for {sum(r[1] for r in rows)} ticks; items {g.rd("mc_items_count") if "mc_items_count" in g.globals else ""}')
if a.prof:
    for i in sorted(range(len(rows)), key=lambda i: -rows[i][0])[:2]:
        by = collections.Counter()
        for at, n in profs[i].items(): by[g.func_of(at)] += n * (a.cpi_fast if g.fast_text <= at < g.fast_text + 0x40000 else a.cpi_text) / 375000
        print(f'frame {i}: ' + ', '.join(f'{k} {n:.1f}' for k, n in by.most_common(28)))
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_tint_error', 'mc_render_list_error', 'mc_save_errors')}, f'{time.time() - wall:.0f} s')
if play and not checked: failures.append('nothing was checked')
if play: print('FAILED' if failures else 'ALL PASS', failures or ''); sys.exit(bool(failures))
