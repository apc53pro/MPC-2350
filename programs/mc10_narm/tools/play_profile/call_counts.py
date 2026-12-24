"""Calls per frame of chosen functions, and chosen globals at the end of each
frame, in a settled scene: how much work each stage of the renderer is given.
usage: call_counts.py IMAGE MAP --root R [--warm N] [--frames N] [--turn]
                      [--yaw D] [--pitch D] --functions a,b --globals x,y"""
import argparse, collections, struct
from mc10_play import Game
from unicorn import UC_HOOK_CODE
ENTER, LEFT = 0x28, 0x50
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--warm', type=int, default=20); p.add_argument('--frames', type=int, default=2)
p.add_argument('--turn', action='store_true')
p.add_argument('--time', type=int, help='time of day in ticks (18000 is midnight)')
p.add_argument('--yaw', type=float); p.add_argument('--pitch', type=float)
p.add_argument('--functions', default=''); p.add_argument('--globals', default='')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args()
g = Game(a); st = {'s': 0, 'n': 0}; counts = collections.Counter()
names = [n for n in a.functions.split(',') if n]; at = {n: s for s, n in g.funcs}
def add_hooks():
    for n in names:
        if n in at:
            g.uc.hook_add(UC_HOOK_CODE, lambda u, x, z, d: counts.update((d,)), n, begin=at[n], end=at[n])
        else: print('no function', n)
def on_tick(g):
    t = g.now_us() / 1e6
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2
def on_frame(g):
    if st['s'] == 2:
        if not (g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0)): return
        st['n'] += 1
        if st['n'] == 2 and a.time is not None: g.set_time(a.time)
        if st['n'] == 2 and (a.yaw is not None or a.pitch is not None):
            v = g.gaddr('mc_player') + 24
            yaw, pitch = struct.unpack('<ff', bytes(g.uc.mem_read(v, 8)))
            g.uc.mem_write(v, struct.pack('<ff', yaw if a.yaw is None else a.yaw, pitch if a.pitch is None else a.pitch))
        if st['n'] == a.warm:
            if a.turn: g.keys.append((LEFT, 1))
            g.late_hooks = [add_hooks]; g.flush_req = True; g.raw_stop(); st['s'] = 3; st['n'] = 0
    elif st['s'] == 3:
        st['n'] += 1
        print(f'frame {st["n"]}:', ' '.join(f'{n}={counts[n]}' for n in names),
              ' '.join(f'{v}={g.rd(v)}' for v in a.globals.split(',') if v), flush=True)
        counts.clear()
        if st['n'] == a.frames: g.uc.emu_stop()
g.run(on_frame, on_tick)
