"""How long chunks stay on the screen before they are finished.

A chunk (x,z) is finished once the chunks (x,z), (x-1,z), (x,z-1) and
(x-1,z-1) have been populated (features land up to 8 blocks over the +x/+z
border) and its surface was rebuilt after that. The player moves in a
straight line over terrain the save does not hold, at --speed blocks per
second (4.3 walking, 5.6 sprinting), then stands still for --stand seconds.

Frames last at least --frame-ms, as on the board where the GPU sets the
pace; SD calls cost MC10_FILE_CALL_US (10000 by default here).

    python chunk_ready.py game.narm game.map --root ROOT [--speed 4.3]
        [--yaw -90] [--seconds 14] [--stand 8]
"""
import argparse, collections, math, os, struct, sys, time
os.environ.setdefault('MC10_FILE_CALL_US', '10000'); os.environ.setdefault('NOGUARD', '1')
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--speed', type=float, default=4.3); p.add_argument('--yaw', type=float, default=-90.0)
p.add_argument('--seconds', type=float, default=14.0); p.add_argument('--stand', type=float, default=8.0)
p.add_argument('--frame-ms', type=float, default=45.0); p.add_argument('--height', type=float, default=90.0)
p.add_argument('--keep', action='store_true', help='keep the saved chunks (default: forget all but the 3x3 around the player)')
p.add_argument('--world-hash', help='write a hash of every finished chunk here (to compare builds)')
p.add_argument('--profile', help='write the functions of each kind of streaming work here')
p.add_argument('--limit', type=float, default=100.0, help='wall seconds')
p.add_argument('--slow', type=float, default=0, help='print a profile of every frame with more CPU ms than this')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args()

def forget(root):
    import gzip, re
    world = next((Path(root) / 'MC10/saves').iterdir()); d = gzip.open(world / 'level.dat').read()
    i = d.index(b'\x09\x00\x03Pos') + 6; x, y, z = struct.unpack('>3d', d[i + 5:i + 29]); cx, cz = int(x // 16), int(z // 16)
    for f in (world / 'region').glob('*.mcr'):
        rx, rz = map(int, re.match(r'r\.(-?\d+)\.(-?\d+)', f.name).groups()); b = bytearray(f.read_bytes())
        for e in range(1024):
            if abs(rx * 32 + e % 32 - cx) > 1 or abs(rz * 32 + e // 32 - cz) > 1: b[e * 4:e * 4 + 4] = bytes(4)
        f.write_bytes(b)
if not a.keep: forget(a.root)

g = Game(a); st = {'s': 0, 'n': 0}; wall = time.time()
def rd(n):
    try: return g.rd(n)
    except KeyError: return 0
SIZE = 56 + 36 + 24  # struct MCResidentChunk
def slots():
    n = (min(v for v in g.globals.values() if v > g.gaddr('mc_runtime_chunks')) - g.gaddr('mc_runtime_chunks')) // SIZE
    raw = bytes(g.uc.mem_read(g.gaddr('mc_runtime_chunks'), n * SIZE)); out = []
    for i in range(n):
        w = struct.unpack_from('<29i', raw, i * SIZE)
        out.append(dict(slot=i, blocks=w[0] & 0xffffffff, x=w[5], z=w[6], populated=w[9], state=w[23]))
    return out
def ints(name, n): return struct.unpack('<%di' % n, bytes(g.uc.mem_read(g.gaddr(name), 4 * n)))
def pos(i): return struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + i * 8, 8)))[0]
def put(i, v): g.uc.mem_write(g.gaddr('mc_fp_values') + i * 8, struct.pack('<d', v))

profs = collections.defaultdict(collections.Counter)
drawable = min(16, len(slots()))  # MC_SURFACE_SLOTS; all 12 in older builds
spent = collections.Counter(); calls = collections.Counter(); open_ = [None]
frames = []; seen = {}; done = {}; hashes = {}; undecorated = 0.0; blocked = 0
def add_hooks():
    if a.slow: g.prof = collections.Counter(); return
    at = {n: x for x, n in g.funcs}
    def enter(u, x, z, d):
        job = rd('mc_stream_job'); end()
        open_[0] = ('load' if job == 1 else 'generate' if job == 2 else 'populate', g.now_us())
        if a.profile: g.prof = profs[open_[0][0]]
    def end(*_):
        if open_[0]: spent[open_[0][0]] += (g.now_us() - open_[0][1]) / 1000; calls[open_[0][0]] += 1; open_[0] = None
        if a.profile: g.prof = None
    g.uc.hook_add(UC_HOOK_CODE, enter, begin=at['mc_stream_job_step'], end=at['mc_stream_job_step'])
    for name in ('mc_render_begin_frame', 'mc_surface_update', 'mc_save_chunk', 'mc_edit_pick'):
        if name in at: g.uc.hook_add(UC_HOOK_CODE, end, begin=at[name], end=at[name])
def on_tick(g):
    t = g.now_us() / 1e6
    if time.time() - wall > a.limit: print('wall limit'); g.uc.emu_stop(); return
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2; st['open'] = t
def on_frame(g):
    global undecorated
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0):
        st['n'] += 1
        if st['n'] < 4: return
        print(f"world opened and drawn in {g.now_us()/1e6 - st['open']:.2f} s")
        st['s'] = 3; st['t'] = st['t0'] = g.now_us(); st['y'] = pos(1) + 0; dy = a.height - pos(1)
        g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', a.yaw, 20.0))
        for s in (1, 7, 10): put(s, pos(s) + dy)
        st['y'] = pos(1); st['x'], st['z'] = pos(0), pos(2)
        g.wr('mc_inventory_creative', 1); g.late_hooks = [add_hooks]; g.flush_req = True; g.raw_stop(); return
    if st['s'] != 3: return
    cpu = (g.now_us() - st['t']) / 1000
    if a.slow:
        prof, g.prof = g.prof, None
        if cpu > a.slow:
            print(f'SLOW {cpu:.0f} ms at {(g.now_us() - st["t0"])/1e6:.2f} s: job {rd("mc_stream_job")} pop {rd("mc_pop_stage")} files {g.frame["file_calls"]}'); print(g.report(prof, 12), flush=True)
        g.prof = collections.Counter()
    if cpu < a.frame_ms: g.cycles += (a.frame_ms - cpu) * 375000
    now = g.now_us(); dt = (now - st['t']) / 1e6; t = (now - st['t0']) / 1e6; st['t'] = now; frames.append(cpu)
    rows = [r for r in slots() if r['state'] == 1]; by = {(r['x'], r['z']): r for r in rows}
    cx, cz = rd('mc_runtime_center_x'), rd('mc_runtime_center_z')
    built = ints('mc_surface_built', drawable); work = ints('mc_surface_work', drawable)
    active = (rd('mc_pop_bx') >> 4, rd('mc_pop_bz') >> 4) if rd('mc_pop_active') else None
    for dz in (-1, 0, 1):
        for dx in (-1, 0, 1):
            k = (cx + dx, cz + dz); r = by.get(k)
            if not r: continue
            i = r.get('surface', r['slot'])
            if i >= drawable or not built[i]: continue
            need = [(k[0] - i_, k[1] - j) for i_ in (0, 1) for j in (0, 1)]
            ok = all(n in by and by[n]['populated'] and n != active for n in need) and not work[i]
            seen.setdefault(k, t)
            if ok and k not in done:
                done[k] = t
                if a.world_hash: hashes[k] = __import__('zlib').crc32(bytes(g.uc.mem_read(r['blocks'], 32768)))
            if k not in done: undecorated += dt
    moving = t < a.seconds
    if t > a.seconds + a.stand: st['end'] = t; g.uc.emu_stop(); return
    d = a.speed * min(t, a.seconds); yaw = math.radians(a.yaw)
    wx, wz = st['x'] - math.sin(yaw) * d, st['z'] + math.cos(yaw) * d
    for base, w in ((0, wx), (2, wz)):
        e = w - pos(base)
        for s in ((0, 6, 9) if base == 0 else (2, 8, 11)): put(s, pos(s) + e)
    e = st['y'] - pos(1)
    for s in (1, 7, 10): put(s, pos(s) + e)
    put(4, 0.0)
    v = a.speed / 20 if moving else 0.0
    put(3, -math.sin(yaw) * v); put(5, math.cos(yaw) * v)
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()
end = st.get('end', (g.now_us() - st.get('t0', 0)) / 1e6)
waits = sorted(done[k] - seen[k] for k in done); never = [k for k in seen if k not in done]
s = sorted(frames) or [0]
print(f'{len(frames)} frames in {end:.1f} s simulated ({time.time() - wall:.0f} s wall); CPU per frame median {s[len(s)//2]:.1f} p90 {s[int(len(s)*.9)]:.1f} max {s[-1]:.1f} ms')
print(f'chunks shown {len(seen)}: finished before shown {sum(w < .001 for w in waits)}, later {sum(w >= .001 for w in waits)}, never {len(never)}')
print('shown at, seconds to finish:', ' '.join(f'{seen[k]:.1f}:{done[k]-seen[k]:.1f}' if k in done else f'{seen[k]:.1f}:never' for k in sorted(seen, key=lambda k: seen[k])))
if waits: print('seconds from shown to finished:', ' '.join(f'{w:.1f}' for w in waits if w >= .001))
print('never finished, shown for:', ' '.join(f'({k[0]},{k[1]}) {end - seen[k]:.1f}s' for k in sorted(never, key=lambda k: seen[k])))
print(f'unfinished chunk-seconds on the screen: {undecorated:.1f}')
print('streaming ms:', ' '.join(f'{k} {v:.0f}/{calls[k]}' for k, v in spent.items()), '; generated', rd('mc_pop_generated'), 'populated', rd('mc_pop_populated'))
if a.world_hash: Path(a.world_hash).write_text('\n'.join(f'{k[0]} {k[1]} {h:08x}' for k, h in sorted(hashes.items())))
if a.profile:
    g.prof = None
    Path(a.profile).write_text('\n\n'.join(k + '\n' + g.report(v, 45) for k, v in profs.items()))
