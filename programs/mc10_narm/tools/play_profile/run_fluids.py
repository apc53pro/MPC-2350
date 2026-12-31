"""Flowing water, buckets and saved updates in the real MC10 image (Unicorn).

    python run_fluids.py game.narm game.map --root W --part bucket
        # pours a bucket by clicking, waits, takes the water back, waits
    python run_fluids.py game.narm game.map --root W --part flood
        # 100 water sources fall 12 blocks: frame times and the costly
        # functions; quits in the middle and checks the saved TileTicks;
        # adds 1500 more to the record, loads the world again and lets the
        # water settle
Each part starts from the game's own New World.
"""
import argparse, collections, shutil, struct, sys, time, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER = 0x28
CHUNK_BYTES, STATE_OFFSET = 116, 92  # sizeof(struct MCResidentChunk), .state
MANY = 1500

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--part', choices=('bucket', 'flood'), required=True)
p.add_argument('--sources', type=int, default=10, help='the flood starts from N x N sources')
p.add_argument('--trace', help='write the GPU trace of the bucket part')
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); failures = []; wall = time.time()
trace = a.trace; a.trace = None


def check(cond, what):
    print(('PASS ' if cond else 'FAIL ') + what, flush=True)
    if not cond: failures.append(what)


class Run:
    def __init__(self, play):
        self.g = g = Game(a); self.s = 0; self.frames = 0; self.at = 0
        if trace: g.trace = bytearray()
        self.steps = play(self); self.wait_tick = None; self.exiting = None
        try: g.run(self.on_frame, self.on_tick)
        except Exception:
            import traceback; traceback.print_exc(); check(False, 'the program ran')
        if trace: Path(trace).write_bytes(bytes(g.trace))

    def on_tick(self, g):
        t = g.now_us() / 1e6
        if self.s == 0 and g.presents >= 2:
            g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
            g.keys.extend([(ENTER, 1), (ENTER, 2)]); self.s = 1; self.at = t
        elif self.s == 1 and t > self.at + 0.5:
            g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
            g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); self.s = 2
        elif self.exiting is not None and t > self.exiting + 4:
            check(g.rd('mc_save_errors') == 0, 'no save errors'); self.exiting = None; g.uc.emu_stop()

    def on_frame(self, g):
        if self.exiting is not None: return
        if self.s == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0): self.frames += 1
        if self.frames < 3 or g.rd('mc_stream_status') or g.rd('mc_stream_dirty'): return
        if self.wait_tick is not None and self.ticks() < self.wait_tick: return
        if g.rd('mc_edit_attack_presses') or g.rd('mc_edit_use_presses'): return
        try: self.wait_tick = self.ticks() + next(self.steps)
        except StopIteration:
            if self.exiting is None: g.uc.emu_stop()

    def ticks(self): return self.g.rd('mc_world_clock_ticks')
    def quit(self): self.g.wr('mc_game_exit', 1); self.exiting = self.g.now_us() / 1e6
    def u32(self, at): return struct.unpack('<I', bytes(self.g.uc.mem_read(at, 4)))[0]
    def cell(self, x, y, z):
        g = self.g; i = 0
        while True:
            b = g.gaddr('mc_runtime_chunks') + i * CHUNK_BYTES; i += 1
            if i > 32: raise SystemExit(f'no chunk at {x},{z}')
            if self.u32(b + STATE_OFFSET) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4): break
        at = (x & 15) << 11 | (z & 15) << 7 | y
        return self.u32(b) + at, self.u32(self.u32(b + 4)) + (at >> 1), at & 1
    def block(self, x, y, z): return self.g.uc.mem_read(self.cell(x, y, z)[0], 1)[0]
    def put(self, x, y, z, block):
        b, m, odd = self.cell(x, y, z); self.g.uc.mem_write(b, bytes([block]))
        old = self.g.uc.mem_read(m, 1)[0]; self.g.uc.mem_write(m, bytes([old & 15 if odd else old & 0xf0]))
    def fluid(self, x, y, z, r, low=-3, high=16):
        return collections.Counter(b for i in range(-r, r + 1) for k in range(-r, r + 1) for j in range(low, high)
                                   for b in [self.block(x + i, y + j, z + k)] if 8 <= b <= 11)
    def slot(self, item): self.g.uc.mem_write(self.g.gaddr('mc_inventory_slots'), struct.pack('<5i', item, 1, 0, 0, 0)); self.g.wr('mc_inventory_selected', 0)
    def held(self): return self.u32(self.g.gaddr('mc_inventory_slots'))
    def look(self, yaw, pitch): self.g.uc.mem_write(self.g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
    def eye(self): return struct.unpack('<3d', bytes(self.g.uc.mem_read(self.g.gaddr('mc_fp_values'), 24)))
    def move(self, eye):
        """The eye and the player's box, whose six bounds are numbers of the same table."""
        g = self.g; table = g.gaddr('mc_fp_values'); d = [b - a for a, b in zip(self.eye(), eye)]
        for n, i in enumerate((0, 1, 2) + struct.unpack('<6i', bytes(g.uc.mem_read(g.gaddr('mc_player'), 24)))):
            v = struct.unpack('<d', bytes(g.uc.mem_read(table + i * 8, 8)))[0]; g.uc.mem_write(table + i * 8, struct.pack('<d', v + d[n % 3]))
    def hit(self): return [self.g.rd('mc_edit_hit_' + n) for n in ('valid', 'x', 'y', 'z', 'side')]
    def pending(self):
        g = self.g; n = g.rd('mc_sched_count'); out = []
        for e in struct.unpack(f'<{n}H', bytes(g.uc.mem_read(g.gaddr('mc_sched_heap'), n * 2))):
            x, z, key, t, order = struct.unpack('<2i3I', bytes(g.uc.mem_read(g.gaddr('mc_sched') + e * 20, 20)))
            out.append((x, key & 255, z, key >> 8))
        return out
    def wake(self, cells):
        """scheduleBlockUpdate for each cell, due now; nothing else may wait."""
        g = self.g; assert g.rd('mc_sched_count') == 0
        if not g.rd('mc_sched_ready'): raise SystemExit('the queue is not set up')
        first = g.rd('mc_sched_free') - 1; now = None
        for n, (x, y, z, block) in enumerate(cells):
            e = g.rd('mc_sched_free') - 1; key = y | block << 8
            free = struct.unpack('<H', bytes(g.uc.mem_read(g.gaddr('mc_sched_next') + e * 2, 2)))[0]; g.wr('mc_sched_free', free)
            h = (((x * 73856093) ^ (z * 19349663) ^ (key * 83492791)) & 0xffffffff) >> 22
            bucket = g.gaddr('mc_sched_bucket') + h * 2
            g.uc.mem_write(g.gaddr('mc_sched_next') + e * 2, bytes(g.uc.mem_read(bucket, 2))); g.uc.mem_write(bucket, struct.pack('<H', e + 1))
            g.uc.mem_write(g.gaddr('mc_sched') + e * 20, struct.pack('<2i3I', x, z, key, 0, n))
            g.uc.mem_write(g.gaddr('mc_sched_heap') + n * 2, struct.pack('<H', e))
        g.wr('mc_sched_count', len(cells)); g.wr('mc_sched_order', len(cells))


def bucket(r):
    g = r.g; g.wr('mc_inventory_creative', 0)
    for pitch in (60, 45, 72):
        for yaw in range(0, 360, 45):
            r.look(float(yaw), float(pitch)); yield 2
            v, x, y, z, side = r.hit()
            if v and side == 1 and r.block(x, y + 1, z) == 0 and r.block(x, y, z) in (1, 2, 3, 12, 24): break
        else: continue
        break
    else: check(False, 'free ground within reach'); return
    before = r.fluid(x, y + 1, z, 8); eye = r.eye(); r.slot(326); g.wr('mc_edit_use_presses', 1); yield 3
    check(r.block(x, y + 1, z) in (8, 9) and r.held() == 325, f'water poured at {x, y + 1, z}: id {r.block(x, y + 1, z)}, bucket {r.held()}')
    yield 60
    n = r.fluid(x, y + 1, z, 8); print('  spread', dict(n), 'pending', g.rd('mc_sched_count'), flush=True)
    check(n[8] + n[9] > 8, 'the water spread')
    r.move(eye); r.look(float(yaw), float(pitch)); yield 1  # the current moved the player
    g.wr('mc_edit_use_presses', 1); yield 3
    check(r.held() == 326 and r.block(x, y + 1, z) != 9, f'taken back: bucket {r.held()}, id {r.block(x, y + 1, z)}')
    yield 110
    n = r.fluid(x, y + 1, z, 8); check(n == before and not g.rd('mc_sched_count'), f'it dried up: {dict(n)}, before pouring {dict(before)}, pending {g.rd("mc_sched_count")}')
    check(g.rd('mc_sched_lost') == 0 and g.rd('mc_fluid_dropped') == 0, 'no update lost')


def flood(r):
    g = r.g; pos = struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
    px, py, pz = (int(v // 1) for v in pos); n = a.sources
    r.look(0.0, 20.0); yield 20
    base = [f['t_us'] for f in g.frames[-12:]]; quiet = (base[-1] - base[0]) / 11e3
    while g.rd('mc_sched_count'): yield 5
    cells = [(px - n // 2 + i, min(py + 12, 120), pz + 3 + k, 8) for i in range(n) for k in range(n)]
    for c in cells: r.put(*c)
    r.wake(cells); g.prof = collections.Counter(); start = len(g.frames); most = 0; t0 = r.ticks(); shown = 0
    updates = g.rd('mc_fluid_updates')
    while r.ticks() < t0 + 80:
        most = max(most, g.rd('mc_sched_count')); yield 0
    t = [f['t_us'] for f in g.frames[start:]]; d = [(y - x) / 1e3 for x, y in zip(t, t[1:])]
    print(f'  {n * n} sources: {g.rd("mc_fluid_updates") - updates} fluid updates in 80 ticks, up to {most} pending; '
          f'frame {quiet:.1f} ms before, {sum(d) / len(d):.1f} ms during, worst {max(d):.1f} ms ({len(d)} frames)', flush=True)
    print(g.report(g.prof, 22), flush=True)
    check(g.rd('mc_sched_lost') == 0 and g.rd('mc_fluid_dropped') == 0, 'no update lost')
    r.wanted = set(r.pending()); check(len(r.wanted) > 20, f'{len(r.wanted)} updates pending on quitting')
    r.quit(); yield 0


def reload(r):
    g = r.g; n = g.rd('mc_sched_count')
    check(n > MANY // 2, f'{n} updates pending after loading (fluid updates so far {g.rd("mc_fluid_updates")})')
    for _ in range(80):
        yield 10
        if g.rd('mc_sched_count') < 40: break
    n = r.pending(); print('  left', len(n), collections.Counter(c[3] for c in n), flush=True)
    check(len(n) < 200 and g.rd('mc_fluid_updates') > 50, f'the flood went on and settled: {g.rd("mc_fluid_updates")} updates')
    check(g.rd('mc_sched_lost') == 0 and g.rd('mc_fluid_dropped') == 0, 'no update lost')


def nbt(d, at, t):
    if t in (1, 2, 3, 4): n = 1 << t - 1; return int.from_bytes(d[at:at + n], 'big', signed=True), at + n
    if t in (5, 6): n = 4 if t == 5 else 8; return d[at:at + n], at + n
    if t == 7: n = int.from_bytes(d[at:at + 4], 'big'); return d[at + 4:at + 4 + n], at + 4 + n
    if t == 8: n = int.from_bytes(d[at:at + 2], 'big'); return d[at + 2:at + 2 + n], at + 2 + n
    if t == 9:
        n = int.from_bytes(d[at + 1:at + 5], 'big'); e = d[at]; at += 5; out = []
        for _ in range(n): v, at = nbt(d, at, e); out.append(v)
        return out, at
    out = {}
    while d[at]:
        n = int.from_bytes(d[at + 1:at + 3], 'big'); k = d[at + 3:at + 3 + n].decode(); out[k], at = nbt(d, at + 3 + n, d[at])
    return out, at + 1


def saved_ticks():
    """Every TileTicks entry of the world, and the records' places."""
    found = {}; world = next((root / 'MC10/saves').iterdir())
    for region in (world / 'region').glob('*.mcr'):
        raw = region.read_bytes()
        for i in range(1024):
            loc = struct.unpack_from('>I', raw, i * 4)[0]
            if not loc: continue
            at = (loc >> 8) * 4096; length = struct.unpack_from('>I', raw, at)[0]
            data = zlib.decompress(raw[at + 5:at + 4 + length], 15 + 32); level = nbt(data, 3, 10)[0]['Level']
            for t in level.get('TileTicks', ()):
                assert set(t) == set('ixyzt') and (t['x'] >> 4, t['z'] >> 4) == (level['xPos'], level['zPos']), t
                found[t['x'], t['y'], t['z'], t['i']] = (region, i, data, level)
    return found


def add_ticks(where):
    """MANY more updates in one chunk's record, as a flooded world would have."""
    region, entry, data, level = where; ticks = level.get('TileTicks', ()); raw = bytearray(region.read_bytes())
    def one(i, x, y, z, t): return b''.join(b'\3\0\1' + k + struct.pack('>i', v) for k, v in zip((b'i', b'x', b'y', b'z', b't'), (i, x, y, z, t))) + b'\0'
    more = b''.join(one(8, level['xPos'] * 16 + n % 16, 1 + n // 256, level['zPos'] * 16 + n // 16 % 16, 50) for n in range(MANY))
    at = data.index(b'\x09\0\x09TileTicks') + 12; assert data[at] == 10
    data = data[:at + 1] + struct.pack('>I', len(ticks) + MANY) + data[at + 5:at + 5] + more + data[at + 5:]
    packed = zlib.compress(data); record = struct.pack('>IB', len(packed) + 1, 2) + packed; record += bytes(-len(record) % 4096)
    struct.pack_into('>I', raw, entry * 4, len(raw) // 4096 << 8 | len(record) // 4096)
    region.write_bytes(bytes(raw) + record)


if root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True); shutil.copytree(FW / 'MC10/saves', root / 'MC10/saves')
shutil.copy(a.image, root / 'MC10/mc10_narm.narm')
if a.part == 'bucket': Run(bucket)
else:
    r = Run(flood); ticks = saved_ticks()
    if hasattr(r, 'wanted'):
        mine = {k: v for k, v in ticks.items() if k in r.wanted}  # the world has old ones of its own
        good = sum(v[3]['Blocks'][(x & 15) << 11 | (z & 15) << 7 | y] == i for (x, y, z, i), v in mine.items())
        check(len(mine) >= good > len(r.wanted) * 3 // 4, f'{len(mine)} of the {len(r.wanted)} updates seen before quitting are saved, {good} on their blocks')
        add_ticks(mine[min(mine)]); Run(reload)
print(f'{time.time() - wall:.0f}s wall')
print('RESULT', 'FAIL' if failures else 'PASS', failures)
