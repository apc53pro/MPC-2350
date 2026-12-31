"""Frame times while flying in a straight line across chunk borders.

The player moves --speed blocks a frame in +x at a fixed height, so chunks
load (or generate, when the save has none) while the game plays. Prints the
time between presents of every frame (emulated CPU clock: instructions only,
no GPU and no PSRAM model), what the streaming code did in it, and the
functions of the slowest frames. Works for builds that stop at a border too:
there the freeze is one long frame.

    python frame_times.py game.narm game.map --root ROOT [--frames 96] [--speed 0.4]
"""
import argparse, collections, statistics, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--frames', type=int, default=96); p.add_argument('--speed', type=float, default=0.4)
p.add_argument('--warm', type=int, default=6); p.add_argument('--worst', type=int, default=2)
p.add_argument('--height', type=float, default=90.0); p.add_argument('--report', type=int, default=14)
p.add_argument('--yaw', type=float, default=-90.0); p.add_argument('--pitch', type=float, default=20.0)
p.add_argument('--edit', type=int, default=0, help='break the block looked at every this many frames')
p.add_argument('--stay', action='store_true', help='keep the start height (with --edit: on the ground)')
p.add_argument('--skip', type=int, default=4, help='leave the first frames out of the slowest ones (the view just changed)')
p.add_argument('--spin', type=int, default=0, help='look around for this many frames first: the geometry pool fills')
p.add_argument('--forget', action='store_true', help='first forget every saved chunk outside the 3x3 around the player, so new terrain generates')
p.add_argument('--json', help='write the frame times here')
p.add_argument('--limit', type=float, default=75.0, help='stop after this many wall seconds')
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
if a.forget: forget(a.root)
g = Game(a); st = {'s': 0, 'n': 0}; rows = []; wall = time.time()

def rd(name, default=0):
    try: return g.rd(name)
    except Exception: return default
def on_tick(g):
    t = g.now_us() / 1e6
    waits = st['s'] == 3 and 'wait_for_return' in g.func_of(g.uc.reg_read(__import__('unicorn').arm_const.UC_ARM_REG_LR))
    if waits or time.time() - wall > a.limit:
        if waits: print('THE GAME STOPPED WITH AN ERROR', {k: rd(k) for k in ('mc_gpu_error', 'mc_render_list_error', 'mc_tint_error', 'mc_block_mesh_error', 'mc_render_cache_error', 'mc_render_error', 'mc_game_exit')})
        print('stopped at the time limit: presents', g.presents, 'state', st['s'], {k: rd(k) for k in ('mc_stream_status', 'mc_stream_job', 'mc_stream_job_part', 'mc_surface_updates', 'mc_runtime_loaded', 'mc_player_status', 'mc_game_paused', 'mc_surface_failed')})
        from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR
        print('at', g.func_of(g.uc.reg_read(UC_ARM_REG_LR)), 'clock', t, 'frame started', st.get('t', 0) / 1e6, dict(g.frame))
        if g.prof: print('in the unfinished frame:'); print('\n'.join(g.report(g.prof, 14).splitlines()[:16]))
        g.uc.emu_stop(); return
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2
steps = []  # (start us, job, generation step or part, file calls so far)
def add_hooks():
    from unicorn import UC_HOOK_CODE
    at = {n: x for x, n in g.funcs}
    def enter(u, x, z, d):
        job = rd('mc_stream_job'); steps.append((g.now_us(), job, rd('mc_pop_step') if job == 2 else rd('mc_stream_job_part'), g.frame['file_calls']))
    def leave(u, x, z, d): steps.append((g.now_us(), None, 0, g.frame['file_calls']))
    for name, f in (('mc_stream_job_step', enter), ('mc_render_begin_frame', leave)):
        if name in at: g.uc.hook_add(UC_HOOK_CODE, f, begin=at[name], end=at[name])
        else: print('no function', name)
def pos(slot): return struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + slot * 8, 8)))[0]
def put(slot, v): g.uc.mem_write(g.gaddr('mc_fp_values') + slot * 8, struct.pack('<d', v))
def on_frame(g):
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0):
        st['n'] += 1
        if st['n'] < a.warm: return
        st['s'] = 3; st['t'] = g.now_us(); g.prof = collections.Counter()
        g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', a.yaw, a.pitch))
        dy = 0 if a.stay else a.height - pos(1)
        for s in (1, 7, 10): put(s, pos(s) + dy)
        g.wr('mc_inventory_creative', 1); st['y'] = pos(1); st['x'] = pos(0)
        g.late_hooks = [add_hooks]; g.flush_req = True; g.raw_stop(); return
    if st['s'] != 3: return
    now = g.now_us(); i = len(rows)
    rows.append(dict(wall=time.time() - wall, ms=(now - st['t']) / 1000, x=pos(0), prof=g.prof, status=rd('mc_stream_status'), job=rd('mc_stream_job'),
                     missing=9 - rd('mc_runtime_loaded') if rd('mc_stream_job', None) is None else 0,
                     stream=rd('mc_stream_last_ms'), surface=rd('mc_surface_last_ms'), edits=rd('mc_edit_count'),
                     loaded=rd('mc_runtime_loaded'), tris=rd('mc_render_gpu_last_triangles'),
                     files=g.frames[-1].get('file_calls', 0), read=g.frames[-1].get('file_read', 0), who=dict(g.file_log or {}), written=g.frames[-1].get('file_write', 0),
                     steps=[(f'{"-LGP"[a[1]]}{a[2]}', round((b[0] - a[0]) / 1000, 1), b[3] - a[3]) for a, b in zip(steps, steps[1:]) if a[1]]))
    del steps[:-1]; g.file_log = collections.Counter()
    st['t'] = now; g.prof = collections.Counter()
    if len(rows) >= a.frames: g.uc.emu_stop(); return
    if a.spin and i <= a.spin:
        yaw, pitch = (a.yaw + 45 * (i + 1), (63, 20, 40, 5)[i // 8 % 4]) if i < a.spin else (a.yaw, a.pitch)
        g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
        if i == a.spin: print('looked around: geometry', rd('mc_render_geometry_count'), 'of', rd('mc_render_geometry_limit'))
    want = st['x'] + a.speed * (i + 1); dx = want - pos(0); dy = st['y'] - pos(1)
    for s in (0, 6, 9): put(s, pos(s) + dx)
    if not a.stay:
        for s in (1, 7, 10): put(s, pos(s) + dy)
        put(4, 0.0)
    if a.edit and i % a.edit == 0: g.wr('mc_edit_attack_presses', 1)
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()
print(f'{len(rows)} frames, {time.time() - wall:.0f} s; exit {g.exit_status}')
if rows:
    ms = [r['ms'] for r in rows]; s = sorted(ms)
    print(f'frame ms: median {statistics.median(ms):.1f}, p90 {s[int(len(s) * .9)]:.1f}, p99 {s[int(len(s) * .99)]:.1f}, max {s[-1]:.1f}; '
          f'over 1.5x median: {sum(m > 1.5 * statistics.median(ms) for m in ms)}')
    if a.json:
        import json
        kept = sorted(ms[a.skip:]); own = collections.Counter()
        for r in rows[a.skip:]:
            for at, c in r['prof'].items(): own[g.func_of(at)] += c
        Path(a.json).write_text(json.dumps({'frames': len(kept), 'median': statistics.median(kept), 'p90': kept[int(len(kept) * .9)], 'max': kept[-1],
            'first': max(ms[:a.skip]), 'edits': rows[-1]['edits'], 'chunks': sum(1 for r in rows for n, t, c in r['steps'] if n == 'P0'),
            'file_calls': sum(r['files'] for r in rows), 'functions': dict(own.most_common(60))}))
    for k in range(0, len(rows), 8):
        print(' '.join(f"{r['ms']:6.1f}{'*' if r['job'] else '!' if r['status'] else ' '}" for r in rows[k:k + 8]),
              f"  x {rows[k]['x']:.1f} loaded {rows[k]['loaded']} stream {max(r['stream'] for r in rows[k:k + 8])} "
              f"surface {max(r['surface'] for r in rows[k:k + 8])} ms, edits {rows[k]['edits']}, tris {rows[k]['tris']}")
    print('file calls:', ' '.join(str(r['files']) for r in rows))
    long = sorted(((t, n, c) for r in rows for n, t, c in r['steps']), reverse=True)[:12]
    print('longest streaming steps (L load, G generate, P populate):', ' '.join(f'{n}:{t}' + (f'/{c}' if c else '') for t, n, c in long))
    print('wall seconds at frames:', ' '.join(f"{r['wall']:.0f}" for r in rows))
    for r in sorted(rows[a.skip:], key=lambda r: -r['ms'])[:a.worst]:
        print(f"\nframe {rows.index(r)}: {r['ms']:.1f} ms, job {r['job']}, status {r['status']}, stream {r['stream']} surface {r['surface']}; {r['files']} file calls, {r['read']} bytes read, {r['written']} written {r['who'] or ''}; "
              'job steps (ms, file calls): ' + ' '.join(f'{n}:{t}' + (f'/{c}' if c else '') for n, t, c in r['steps']))
        print('\n'.join(g.report(r['prof'], a.report).splitlines()[:a.report + 3]))
