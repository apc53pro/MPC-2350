"""Does the terrain skip only what cannot be seen? (Unicorn, the real MC10 image.)

mc_render_run_hidden drops a whole column piece (a run) with one test. Every
time it says "hidden", each block of the run is tested here on its own: it
must lie outside the view, or behind the occlusion buffer of that moment.
Columns with a gap (leaves over ground, caves) are what this is for.

    python check_runs.py game.narm game.map --root W [--world SAVE_FOLDER] [--options options.txt]
"""
import argparse, shutil, struct, sys, time
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_R0
FW = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser(); p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--world', default=str(FW / 'MC10/saves/New World')); p.add_argument('--options'); p.add_argument('--limit', type=float, default=70)
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = a.cpi_fast = 0.0; a.fixed_clock = True
root = Path(a.root); wall = time.time(); shutil.rmtree(root, ignore_errors=True); (root / 'MC10').mkdir(parents=True)
shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(a.world, root / 'MC10/saves' / Path(a.world).name)
if a.options: shutil.copy(a.options, root / 'MC10/options.txt')
g = Game(a); g.fixed_pass_us = 30000; views = [(y, t) for t in (35, 10, 60, -10) for y in range(0, 360, 60)]
st = {'n': 0, 'opened': 0, 'ret': 0, 'hidden': 0, 'gaps': 0, 'wrong': 0}; bad = {}
def words(name, n, at=0, f='<i4'): return np.frombuffer(bytes(g.uc.mem_read(g.gaddr(name) + at * 4, n * 4)), f)
def enter(u, ad, size, _):
    at, n, step = g.rd('mc_render_run_cursor'), g.rd('mc_render_run_left'), g.rd('mc_render_run_step')
    st['run'] = (at if step > 0 else at - n + 1, n); st['ret'] = u.reg_read(UC_ARM_REG_LR) & ~1
def leave(u, ad, size, _):
    if ad != st['ret']: return
    st['ret'] = 0
    if not u.reg_read(UC_ARM_REG_R0): return
    first, n = st['run']; key = words('mc_render_cached_keys', n, first, '<u4').astype(np.int64); m = words('mc_render_camera', 18, 0, '<f4').astype(float); slot = int(key[0] >> 15 & 15)
    y = key & 127; st['hidden'] += 1; st['gaps'] += int(y[-1] - y[0] != n - 1)
    x = words('mc_render_slot_x', 1, slot, '<f4')[0] + (key >> 11 & 15); z = words('mc_render_slot_z', 1, slot, '<f4')[0] + (key >> 7 & 15); y = y + .5
    # the eight corners of each cell; the view and the screen in pixels
    c = np.array([(i & 1, i >> 1 & 1, i >> 2) for i in range(8)]) - .5
    X, Y, Z = x[:, None] + c[:, 0], y[:, None] + c[:, 1], z[:, None] + c[:, 2]
    r, up, w = (X * m[i] + Y * m[i + 1] + Z * m[i + 2] + m[i + 3] for i in (0, 4, 8))
    for k in range(n):
        if w[k].max() < m[16] or w[k].min() > m[17]: continue
        px, py = r[k] * m[12], up[k] * m[13]
        if (px > 160 * w[k]).all() or (-px > 160 * w[k]).all() or (py > 120 * w[k]).all() or (-py > 120 * w[k]).all(): continue
        if w[k].min() <= m[16]: wrong = True
        else:
            sx, sy = 2 * (m[14] + px / w[k]), 2 * (m[15] - py / w[k])
            x0, x1 = max(0, int(sx.min() // 4)), min(159, int(sx.max() // 4)); y0, y1 = max(0, int(sy.min() // 4)), min(119, int(sy.max() // 4))
            if x0 > x1 or y0 > y1: continue
            cells = np.frombuffer(bytes(g.uc.mem_read(g.gaddr('mc_occ_words'), 160 * 120 * 2)), '<u2').reshape(120, 160)
            wrong = bool((cells[y0:y1 + 1, x0:x1 + 1] / 512 > w[k].min() + .01).any())
        if wrong: st['wrong'] += 1; bad.setdefault(st['view'], []).append((int(key[k]) >> 19 & 255, float(x[k]), int(key[k]) & 127, float(z[k])))
sites = [ad & ~1 for ad, n in g.funcs if n == 'mc_render_run_hidden']
step = sorted(ad & ~1 for ad, n in g.funcs); start = next(ad & ~1 for ad, n in g.funcs if n == 'mc_render_step_frame'); end = next(ad for ad in step if ad > start)
def hook():
    for ad in sites: g.uc.hook_add(UC_HOOK_CODE, enter, begin=ad, end=ad)
    g.uc.hook_add(UC_HOOK_CODE, leave, begin=start, end=end - 1)
def on_tick(_):
    if time.time() - st.get('fl', wall) > 4: st['fl'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > a.limit: print('TIME LIMIT'); st['late'] = 1; g.uc.emu_stop(); return
    t = g.now_us() / 1e6
    if not st['opened'] and g.presents >= 2 and t > st.get('at', 0):
        s = st['m'] = st.get('m', 0) + 1; g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118 if s == 1 else 50)
        g.keys.extend([(0x28, 1), (0x28, 2)] * s); st['at'] = t + .8; st['opened'] = s == 2
def on_frame(_):
    if not st['opened'] or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or g.rd('mc_stream_status'): return
    st['n'] += 1
    if st['n'] < 8: return
    if st['n'] == 8: hook()
    if st['n'] - 8 >= len(views): g.uc.emu_stop(); return
    st['view'] = views[st['n'] - 8]; g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', *map(float, st['view'])))
g.run(on_frame, on_tick)
print(f"{st['hidden']} runs skipped, {st['gaps']} of them with a gap; {st['wrong']} visible blocks lost {time.time() - wall:.0f} s")
for v, b in list(bad.items())[:6]: print('  yaw, pitch', v, len(b), 'blocks (id, x, y, z):', b[:4])
ok = not st['wrong'] and st['gaps'] > 0 and not st.get('late'); print('PASS' if ok else 'FAIL'); sys.exit(not ok)
