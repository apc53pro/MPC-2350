"""Pictures of the main menu's view and of distance fog, off and on, in the
real MC10 image (Unicorn), for the RTL renderer.

    python run_fog.py game.narm game.map --root W --trace DIR [--distance 0..3] [--views day,dusk,...]

Every view is drawn without fog (name-off) and with it (name-on).
"""
import argparse, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
FW = Path(__file__).resolve().parents[2]; ENTER = 0x28
VIEWS = {  # ticks of the day, yaw, pitch, blocks up
    'day': (6000, 200, 5, 0), 'high': (6000, 120, 25, 14), 'up': (6000, 200, -60, 0), 'down': (6000, 30, 70, 14),
    'dusk': (12600, 90, 0, 14), 'dawn': (23200, 270, -5, 14), 'night': (18000, 200, -10, 14),
    'sky': (6000, 200, -35, 14), 'evening': (12600, 60, -30, 14), 'above': (6000, 200, 35, 75), 'water': (6000, 200, 5, 0), 'lava': (6000, 200, 5, 0)}
p = argparse.ArgumentParser(); p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace', required=True)
p.add_argument('--distance', type=int, default=1); p.add_argument('--views', default=','.join(VIEWS)); p.add_argument('--menu', action='store_true'); p.add_argument('--no-fog', action='store_true', help='only without fog (images before Build 83 have none)'); p.add_argument('--fixed', action='store_true', help='30 ms a frame whatever the image takes: pictures of two images can be compared'); p.add_argument('--fast', action='store_true'); p.add_argument('--clouds', choices=('true', 'false'), default='true')
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); wall = time.time(); shutil.rmtree(root, ignore_errors=True); (root / 'MC10').mkdir(parents=True)
shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(FW / 'MC10/saves/New World', root / 'MC10/saves/New World')
(root / 'MC10/options.txt').write_text(f'viewDistance:{a.distance}\nfarChunks:true\nclouds:{a.clouds}\ndistanceFog:{str(not a.no_fog).lower()}\nfancyGraphics:{str(not a.fast).lower()}\n')
if a.fixed: a.fixed_clock = True; a.cpi_text = a.cpi_fast = 0.0
g = Game(a); g.fixed_pass_us = 30000 * a.fixed; g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True); pictures = []; st = {'opened': 0, 'frames': 0, 'wait': 0}; times = {}
FOG = a.no_fog or g.gaddr('mc_options') + 4 * (19 + 13 + 2)  # MCGameSettings.distance_fog
assert a.no_fog or struct.unpack('<i', bytes(g.uc.mem_read(FOG, 4)))[0] in (0, 1)
def lift(b):
    for i in (1, 7, 10): at = g.gaddr('mc_fp_values') + i * 8; g.uc.mem_write(at, struct.pack('<d', struct.unpack('<d', bytes(g.uc.mem_read(at, 8)))[0] + b))
def fill(block):
    """The cells at and under the eye."""
    CHUNK_BYTES, STATE_OFFSET = 116, 92  # struct MCResidentChunk, .state
    x, y, z = (int(v // 1) for v in struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24))))
    for i in range(26):
        b = g.gaddr('mc_runtime_chunks') + i * CHUNK_BYTES; u = lambda o: struct.unpack('<i', bytes(g.uc.mem_read(b + o, 4)))[0]
        if u(STATE_OFFSET) == 1 and (u(20), u(24)) == (x >> 4, z >> 4):
            for k in (y - 1, y, y + 1): g.uc.mem_write((u(0) & 0xffffffff) + ((x & 15) << 11 | (z & 15) << 7 | k), bytes([block]))
def game():
    base = struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + 8, 8)))[0]
    for v in [v for v in a.views.split(',') if v]:
        t, yaw, pitch, up = VIEWS[v]
        for fog in (0,) if a.no_fog else (0, 1):
            if not a.no_fog: g.uc.mem_write(FOG, struct.pack('<i', fog)); g.wr('mc_fog_bright', -1.0, '<f')
            g.set_time(t); g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
            now = struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + 8, 8)))[0]; lift(base + up - now); yield 3
            lift(base + up - struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + 8, 8)))[0]); g.set_time(t)
            if v in ('water', 'lava'): fill(9 if v == 'water' else 11)
            yield 2
            pictures.append((f'{v}-{"on" if fog else "off"}', g.presents)); f = g.frames[-1]; print(v, fog, {k: f[k] for k in ('record_bytes', 'instr_text', 'instr_fast', 'passes')}, flush=True)
flow = {'g': None}
def on_tick(_):
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > (70 if flow['g'] else 40): print('TIME LIMIT'); g.uc.emu_stop(); return
    t = g.now_us() / 1e6
    if not a.menu and not st['opened'] and g.presents >= 2 and t > st.get('at', 0):
        s = st['menu'] = st.get('menu', 0) + 1; g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118 if s == 1 else 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2)] * s); st['at'] = t + .8; st['opened'] = s == 2
def on_frame(_):
    t = g.now_us() / 1e6
    if not st['opened']:
        if a.menu:
            times.setdefault('menu', []).append(t)
            if g.presents in (3, 6, 9): pictures.append((f'menu{g.presents}', g.presents)); g.wr('mc_panorama_timer', {3: 700, 6: 2500, 9: 0}[g.presents])
            if g.presents == 14:
                m = times['menu']; f = g.frames[-1]; print('menu frames at', [round(x, 4) for x in m], dict(f)); g.uc.emu_stop()
            return
        return
    if not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or g.rd('mc_stream_status') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3: return
    if flow['g'] is None: flow['g'] = game()
    if st['wait']: st['wait'] -= 1; return
    try: st['wait'] = next(flow['g']) - 1
    except StopIteration: g.uc.emu_stop()
g.run(on_frame, on_tick)
(Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_render_list_error')}, f'{time.time() - wall:.0f} s', len(pictures), 'pictures')
