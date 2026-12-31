"""How long MC10's gameplay frames wait for PSRAM (board-closer CPU model).

Instruction counts hide the dominant board cost: program text and data live
in PSRAM behind the RP2350's 16 KB XIP cache. This runs the real image into
gameplay (like run_play.py), records every PSRAM access of the measured
frames (data reads/writes, code fetched from PSRAM text, and the firmware's
reads of each WRITE_HEAP source), and replays them through the model used by
programs/car_sim/tests/check_psram.py (16 KB, 2 ways, 8-byte lines,
write-back, one QSPI bus at 375 MHz / 4: a line read costs 132 cycles, a
dirty write-back 108). Instructions cost 1.3 cycles; SRAM code and SRAM data
cost no wait. The result is a model: compare builds with it.

    python psram_wait.py game.narm game.map --root ROOT [--frames 2] [--turn] [--f3] [--report 25]
    python psram_wait.py game.narm game.map --root ROOT --stream [--report 25]
    python psram_wait.py game.narm game.map --root ROOT --generate | --edit

--stream measures a chunk crossing instead of frames: after the warm-up the
player moves one chunk (+16 x, as run_play.py --teleport), and everything from
the start of the stream to its end is one measured span. Every report lists
the modelled time (instructions + PSRAM wait) by function.
"""
import argparse, array, bisect, collections, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_BLOCK, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE

READ_CYCLES, WRITE_BACK_CYCLES, CPI = 30 * 4 + 12, 24 * 4 + 12, 1.3
BOARD_TEXT = 0x11001000
MARK = 0xFFFFFFFF
ENTER, F3, LEFT = 0x28, 0x3c, 0x50

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--frames', type=int, default=2); p.add_argument('--warm', type=int, default=6)
p.add_argument('--turn', action='store_true'); p.add_argument('--f3', action='store_true')
p.add_argument('--report', type=int, default=20)
p.add_argument('--time', type=int, help='time of day in ticks (18000 is midnight)')
p.add_argument('--yaw', type=float); p.add_argument('--pitch', type=float, help='look this way from the second game frame on')
p.add_argument('--stream', action='store_true', help='measure one chunk crossing (teleport +16 x) instead of frames')
p.add_argument('--generate', action='store_true', help='jump 4096 blocks to unvisited land, settle, then measure one crossing that generates and populates new chunks')
p.add_argument('--edit', action='store_true', help='creative: look down, break the block below; measure until its rebuild is done')
p.add_argument('--span', default='', help='functions, with commas: the time from entering each to leaving it, and what it is made of')
p.add_argument('--no-animals', action='store_true', help='take the animals away before the measured frames')
p.add_argument('--monsters', type=int, default=0, help='turn so many of the loaded animals into monsters that hunt the player')
p.add_argument('--kinds', default='54', help='their kinds, in turn: 50 creeper, 51 skeleton, 52 spider, 54 zombie')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args()
SIZE = next(int(l.split()[3]) for l in open(a.map) if ' mc_animals ' in l) // 80  # sizeof(struct MCAnimal)
g = Game(a)
text_bytes = struct.unpack_from('<I', g.img, 0x20)[0]
data_syms = sorted((int(l.split()[1], 16), l.split()[2]) for l in open(a.map) if l.startswith('data '))
starts = [s for s, _ in data_syms]
fsyms = g.funcs; fstarts = g.fstarts

events = array.array('I'); clock = [0]; recording = [False]; current = [0]; caller = [0]
inside = []; span_instr = collections.Counter(); instr_by_block = collections.Counter(); instr_by_caller = collections.Counter(); builtin = {}
def is_builtin(address):
    b = builtin.get(address)
    if b is None: b = builtin[address] = g.func_of(address).startswith('builtin_')
    return b
arena_end = g.arena + 0x1000000

def block(u, address, size, d):
    if not recording[0]: return
    n = g.ninstr(address, size); clock[0] += n; current[0] = address; instr_by_block[address] += n
    if not is_builtin(address): caller[0] = address
    instr_by_caller[caller[0]] += n
    for k, _ in inside: span_instr[k, address] += n
    if g.text <= address < g.text + 0x100000:
        events.extend((clock[0], address, size | 0x80000000, caller[0]))
def access(u, kind, address, size, value, d):
    if recording[0]:
        events.extend((clock[0], address, size | (0x40000000 if kind == UC_MEM_WRITE else 0), caller[0]))
# The warm-up runs without these hooks (they cost most of the time); the
# recording starts where the emulator restarts with them.
def add_hooks():
    g.uc.hook_add(UC_HOOK_BLOCK, block)
    g.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, access, begin=g.arena, end=arena_end - 1)
def start_recording():
    recording[0] = True; events.extend((clock[0], 0, MARK, 0))
    g.late_hooks = [add_hooks]; g.flush_req = True; g.raw_stop()
# The firmware reads every WRITE_HEAP source it sends.
orig_video_frame = None

st = {'s': 0, 'game_frames': 0, 'measured': 0}
def on_tick(g):
    t = g.now_us() / 1e6
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2
def teleport(g, dx):
    """As run_play.py --teleport: move the player (position and box) in +x."""
    base = g.gaddr('mc_fp_values')
    for slot in (0, 6, 9):
        v = struct.unpack('<d', bytes(g.uc.mem_read(base + slot * 8, 8)))[0]
        g.uc.mem_write(base + slot * 8, struct.pack('<d', v + dx))
def world_busy(g):
    return (g.rd('mc_stream_status') != 0 or g.rd('mc_stream_dirty') != 0 or
            (a.edit and g.rd('mc_edit_render_slots') != 0))
def stream_tick(g):
    if st['s'] != 3 or not (a.stream or a.generate or a.edit): return
    busy = world_busy(g)
    if busy: st['busy'] = 1
    elif st.get('busy'):
        events.extend((clock[0], 0, MARK, 0)); recording[0] = False
        print(f"done {(g.now_us() - st['t_stream']) / 1e6:.2f} s after the start (emulated clock)"
              + (f", {g.rd('mc_edit_count', '<I') - st['count0']} block change(s)" if a.edit else ''), flush=True)
        g.uc.emu_stop()
def on_tick_all(g):
    on_tick(g); stream_tick(g)
    if st['s'] == 6 and world_busy(g): st['settle'] = 0; st['seen'] = 1  # no frame is presented while it blocks
def on_frame(g):
    f = g.frames[-1]
    if st['s'] == 2:
        if g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
            st['game_frames'] += 1
            if st['game_frames'] == 2 and a.time is not None: g.set_time(a.time)
            if st['game_frames'] == 2 and (a.yaw is not None or a.pitch is not None):
                v = g.gaddr('mc_player') + 24
                yaw, pitch = struct.unpack('<ff', bytes(g.uc.mem_read(v, 8)))
                g.uc.mem_write(v, struct.pack('<ff', yaw if a.yaw is None else a.yaw, pitch if a.pitch is None else a.pitch))
            if st['game_frames'] == 2:
                for i in range(min(a.monsters, g.rd('mc_animal_count'))):  # id, health, growing
                    m = g.gaddr('mc_animals') + SIZE * i; kind = [int(k) for k in a.kinds.split(',')]
                    for at, v in ((4, kind[i % len(kind)]), (156, 20), (276, 0)): g.uc.mem_write(m + at, struct.pack('<i', v))
            if a.f3 and st['game_frames'] == 1: g.keys.extend([(F3, 1), (F3, 2)])
            if st['game_frames'] == a.warm:
                if a.turn: g.keys.append((LEFT, 1))
                if a.stream:
                    teleport(g, 16.0); st['t_stream'] = g.now_us()
                elif a.generate:
                    teleport(g, 4096.0); st['s'] = 6; st['settle'] = 0; return
                elif a.edit:
                    g.wr('mc_inventory_creative', 1)
                    g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', 0.0, 90.0))  # look down
                    st['s'] = 4; st['wait'] = 3; return
                if a.no_animals: g.wr('mc_animal_count', 0)
                st['s'] = 3; start_recording()
                print('recording', flush=True)
    elif st['s'] == 4:  # edit: let the look-down settle, then break the block below
        st['wait'] -= 1
        if st['wait'] <= 0:
            st['count0'] = g.rd('mc_edit_count', '<I'); st['t_stream'] = g.now_us()
            g.wr('mc_edit_attack_presses', 1)
            st['s'] = 3; start_recording(); print('recording edit', flush=True)
    elif st['s'] == 6:  # generate: settle after the long jump, then cross one chunk into new land
        if world_busy(g): st['settle'] = 0; st['seen'] = 1; return
        if not st.get('seen'): return
        st['settle'] += 1
        if st['settle'] >= 3:
            teleport(g, 16.0); st['t_stream'] = g.now_us()
            st['s'] = 3; start_recording(); print('recording generation crossing', flush=True)
    elif st['s'] == 3 and not (a.stream or a.generate or a.edit):
        events.extend((clock[0], 0, MARK, 0)); st['measured'] += 1
        st.setdefault('gpu', []).append({k: f.get(k, 0) for k in ('heap_bytes', 'record_bytes', 'passes', 'heap_calls')})
        if st['measured'] >= a.frames: recording[0] = False; g.uc.emu_stop()

# Hook WRITE_HEAP sources: wrap the harness's video service via its frame counter is
# not possible, so read the request from the GPU API entry directly.
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R1, UC_ARM_REG_R2
def gpu_entry(u, address, size, d):
    if not recording[0] or u.reg_read(UC_ARM_REG_R1) not in (3, 0x10b): return
    dest, src, length = struct.unpack('<3I', bytes(u.mem_read(u.reg_read(UC_ARM_REG_R2), 12)))
    if g.arena <= src < arena_end:
        for x in range(src & ~7, src + length, 8): events.extend((clock[0], x, 4, caller[0]))
g.uc.hook_add(UC_HOOK_CODE, gpu_entry, begin=g.ctx + 0x1500, end=g.ctx + 0x1500)

# Entering and leaving the functions of --span.
SPAN, spans = 0xFFFFFFFE, [n for n in a.span.split(',') if n]
def span_hooks():
    from unicorn.arm_const import UC_ARM_REG_LR
    start = {n: x for x, n in g.funcs}
    def make(k):
        def leave(u, address, size, d):
            if recording[0] and inside and inside[-1] == (k, address): inside.pop(); events.extend((clock[0], k, SPAN, 1))
        def enter(u, address, size, d):
            if not recording[0]: return
            back = u.reg_read(UC_ARM_REG_LR) & ~1; inside.append((k, back)); events.extend((clock[0], k, SPAN, 0))
            if (k, back) not in made: made.add((k, back)); g.uc.hook_add(UC_HOOK_CODE, leave, begin=back, end=back)
        return enter
    made = set()
    for k, n in enumerate(spans): g.uc.hook_add(UC_HOOK_CODE, make(k), begin=start[n], end=start[n])
if spans: span_hooks()
wall = time.time()
g.run(on_frame, on_tick_all)
print(f'run {time.time() - wall:.0f}s, {len(events) // 4:,} events', flush=True)

# ---------------------------------------------------------------- replay
tags = [[-1, -1] for _ in range(1024)]; dirty = [[False, False] for _ in range(1024)]; last = [0] * 1024
bus_free = [0.0]
def cache(address, write, now):
    line = address >> 3; s = line & 1023; t, dt = tags[s], dirty[s]
    if t[0] == line: last[s] = 0; dt[0] |= write; return now
    if t[1] == line: last[s] = 1; dt[1] |= write; return now
    way = 1 - last[s]; tt = max(now, bus_free[0])
    if t[way] >= 0 and dt[way]: tt += WRITE_BACK_CYCLES
    tt += READ_CYCLES; t[way] = line; dt[way] = write; last[s] = way; bus_free[0] = tt
    return tt
base = BOARD_TEXT + ((text_bytes + 31) & ~31)
now = 0.0; prev = 0; frames = []; wait = 0.0; code = 0.0; start = 0.0; instr0 = 0
by_var = collections.Counter(); by_code = collections.Counter()
open_spans = []; span_sum = {}
by_func = collections.Counter(); by_pair = collections.Counter()
for i in range(0, len(events), 4):
    stamp, address, kind, pc = events[i], events[i + 1], events[i + 2], events[i + 3]
    now += (stamp - prev) * CPI; prev = stamp
    if kind == SPAN:
        if pc == 0: open_spans.append([address, now, wait, code, stamp, collections.Counter(), collections.Counter()])
        elif open_spans:
            k, t0, w0, c0, n0, funcs, names = open_spans.pop(); r = span_sum.setdefault(k, [0, 0.0, 0.0, 0.0, 0, collections.Counter(), collections.Counter()])
            for j, v in enumerate((1, now - t0, wait - w0, code - c0, stamp - n0)): r[j] += v
            r[5].update(funcs); r[6].update(names)
        continue
    if kind == MARK:
        if frames is not None and i: frames.append(((now - start) / 375e3, wait / 375e3, code / 375e3, (stamp - instr0)))
        start, wait, code, instr0 = now, 0.0, 0.0, stamp; continue
    if kind & 0x80000000:
        x0 = BOARD_TEXT + address - g.text
        for x in range(x0 & ~7, x0 + (kind & 0xFFFFFF), 8):
            done = cache(x, False, now); w = done - now
            if w:
                wait += w; code += w; by_code[g.func_of(address)] += w; by_func[g.func_of(pc)] += w
                for s in open_spans: s[5][g.func_of(address)] += w
            now = done
    else:
        done = cache(base + address - g.arena, bool(kind & 0x40000000), now); w = done - now
        if w:
            wait += w; off = address - g.arena; by_func[g.func_of(pc)] += w; pair_pc = pc
            si = max(0, bisect.bisect_right(starts, off) - 1)
            name = data_syms[si][1] if starts and off >= starts[0] else 'rodata/heap'
            if name == 'mc_gpu_log' and off - data_syms[si][0] >= 81920 * 4: name = 'mc_gpu_log (sky canvas tail)'
            for s in open_spans: s[6][name] += w
            by_var[name] += w; by_pair[(g.func_of(pair_pc), name)] += w
        now = done
print()
label = 'stream' if (a.stream or a.generate) else 'edit' if a.edit else 'frame'
for k, (ms, w, c, n) in enumerate(frames):
    gpu = st['gpu'][k] if k < len(st.get('gpu', [])) else {}
    print(f'{label} {k + 1}: {ms:6.1f} ms modelled = {n * CPI / 375e3:5.1f} ms instructions ({n:,}) + '
          f'{w:5.1f} ms PSRAM wait (code {c:4.1f}, data {w - c:4.1f}); '
          f'{gpu.get("heap_bytes", 0) // 1024} KB uploaded, {gpu.get("record_bytes", 0) // 1024} KB of them records')
nf = max(len(frames), 1)
for k, (calls, t, w, c, n, funcs, names) in sorted(span_sum.items()):
    print(f'\n{spans[k]}: {calls} calls in {nf} {label}s, {t / 375e3 / calls:.2f} ms each = {n * CPI / 375e3 / calls:.2f} instructions + {c / 375e3 / calls:.2f} waiting for code + {(w - c) / 375e3 / calls:.2f} for data')
    per = collections.Counter()
    for (j, x), v in span_instr.items():
        if j == k: per[g.func_of(x)] += v
    size = dict((n, (fstarts[i + 1] if i + 1 < len(fstarts) else x) - x) for i, (x, n) in enumerate(fsyms))
    print('  instructions: ' + ', '.join(f'{x} {v * CPI / 375e3 / calls:.2f}' for x, v in per.most_common(24)))
    print('  functions by total, ms and bytes: ' + ', '.join(f'{x} {(per[x] * CPI + funcs[x]) / 375e3 / calls:.2f}/{size.get(x, 0)}{"" if funcs[x] else "s"}' for x, v in sorted(per.items(), key=lambda q: -(q[1] * CPI + funcs[q[0]]))[:70]))
    print('  code: ' + ', '.join(f'{x} {v / 375e3 / calls:.2f}' for x, v in funcs.most_common(16)))
    print('  data: ' + ', '.join(f'{x} {v / 375e3 / calls:.2f}' for x, v in names.most_common(12)))
print(f'\nPSRAM wait by data variable (ms per frame):')
for name, w in by_var.most_common(a.report): print(f'  {w / 375e3 / nf:7.2f}  {name}')
print(f'PSRAM wait fetching code from PSRAM, by function (ms per frame):')
for name, w in by_code.most_common(10): print(f'  {w / 375e3 / nf:7.2f}  {name}')
# Instructions (measured span only: the profile counted while recording)
# plus PSRAM waits, by function.
for addr, n in instr_by_caller.items(): by_func[g.func_of(addr)] += n * CPI
print(f'Modelled time by function, builtins (memcpy, memset, ...) charged to their caller '
      f'(instructions + PSRAM wait, ms per {label}):')
total = sum(by_func.values()) or 1
for name, w in by_func.most_common(a.report): print(f'  {w / 375e3 / nf:7.2f}  {100 * w / total:5.1f}%  {name}')
print(f'PSRAM data wait by (function, variable), ms per {label}:')
for (fn, var), w in by_pair.most_common(a.report): print(f'  {w / 375e3 / nf:7.2f}  {fn} -> {var}')
