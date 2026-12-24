"""Far teleport, death and respawn on the real MC10 image (Unicorn).

Survival: the player is moved --far blocks in +x (the game must stop, load
or generate the nine chunks and go on), then below the world, dies, and
clicks Respawn; the window must come back around the spawn point with a
living player standing in a loaded chunk.

    python run_respawn.py game.narm game.map --root ROOT [--far 400]
"""
import argparse, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from check_regions import check_root
ENTER = 0x28
p = argparse.ArgumentParser(); p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--far', type=float, default=400); p.add_argument('--no-death', action='store_true', help='only the far teleport, then quit'); p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args(); g = Game(a); wall = time.time(); st = {'s': 0, 'n': 0, 'step': 0}; failures = []
def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what + f'  [{time.time() - wall:.0f} s]', flush=True)
    if not ok: failures.append(what)
def dbl(s): return struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + s * 8, 8)))[0]
def move(axis, v):
    d = v - dbl(axis)
    for s in (axis, axis + 6, axis + 9): g.uc.mem_write(g.gaddr('mc_fp_values') + s * 8, struct.pack('<d', dbl(s) + d))
def find_block():
    # MCPlayerState.block_x/y/z: the three ints equal to floor(position)
    raw = bytes(g.uc.mem_read(g.gaddr('mc_runtime_player'), 160)); want = tuple(int(v // 1) for v in struct.unpack_from('<3d', raw, 4))
    return next((o for o in range(40, 148, 4) if struct.unpack_from('<3i', raw, o) == want), None)
def look(pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', 0.0, pitch))
def window(x, z): return g.rd('mc_runtime_center_x') == int(x // 16) and g.rd('mc_runtime_center_z') == int(z // 16)
def on_tick(g):
    t = g.now_us() / 1e6
    if time.time() - st.get('said', wall) > 15:
        st['said'] = time.time(); print(f"  {time.time() - wall:.0f} s: presents {g.presents} step {st['step']} stream {g.rd('mc_stream_status')} paused {g.rd('mc_game_paused')} player {g.rd('mc_player_status')} health {g.rd('mc_inventory_health')} at {dbl(0):.1f} {dbl(1):.1f} {dbl(2):.1f}", flush=True)
    if time.time() - st.get('flushed', wall) > 4:
        # Unicorn corrupts host memory when its translation cache grows for
        # long; mc10_play flushes it at presents, and a long load has none.
        st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118); g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + .5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50); g.keys.extend([(ENTER, 1), (ENTER, 2)] * 2); st['s'] = 2
    elif st['step'] == 3 and t > st['next']:
        # Game over: the Respawn button works a second after death.
        st['next'] = t + 1; g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 142); g.keys.extend([(ENTER, 1), (ENTER, 2)])
        if g.rd('mc_sv_respawning') or g.rd('mc_inventory_health') > 0: st['step'] = 4
    elif st['step'] == 6 and t > st['next']: g.uc.emu_stop()
def on_frame(g):
    if st['s'] != 2 or not g.rd('mc_render_terrain_ready'): return
    st['n'] += 1
    if st['n'] < 4: return
    if g.rd('mc_stream_status') < 0: check(False, f"stream error {g.rd('mc_stream_status')}"); g.uc.emu_stop(); return
    step = st['step']; ready = g.rd('mc_stream_status') == 0 and g.rd('mc_runtime_access_ok')
    if step == 0:
        st['home'] = dbl(0), dbl(2); look(-90.0); move(1, 120.0); at = find_block(); move(0, dbl(0) + a.far)
        # as a respawn does: the window follows the block position
        g.uc.mem_write(g.gaddr('mc_runtime_player') + at, struct.pack('<i', int(dbl(0) // 1))); st['t'] = g.now_us(); st['step'] = 1
    elif step == 1 and ready and window(st['home'][0] + a.far, st['home'][1]):
        check(g.rd('mc_runtime_loaded') >= 9, f"{a.far:.0f} blocks away: window complete after {(g.now_us() - st['t']) / 1e6:.1f} s simulated")
        if a.no_death: st['step'] = 5; st['left'] = 1; return
        move(1, -70.0); g.wr('mc_inventory_health', 4); st['step'] = 2
    elif step == 2:
        if g.rd('mc_inventory_health') <= 0: check(True, 'died below the world'); st['step'] = 3; st['next'] = g.now_us() / 1e6 + 1.2
    elif step in (3, 4) and ready and g.rd('mc_inventory_health') > 0 and not g.rd('mc_sv_respawning'):
        x, y, z = dbl(0), dbl(1), dbl(2)
        check(g.rd('mc_inventory_health') == 20 and y > 1 and window(x, z) and g.rd('mc_player_status') == 0,
              f"respawned at {x:.1f} {y:.1f} {z:.1f}, health {g.rd('mc_inventory_health')}, player status {g.rd('mc_player_status')}")
        st['step'] = 5; st['left'] = 6
    elif step == 5:
        st['left'] -= 1
        if not st['left']: g.wr('mc_game_exit', 1); st['next'] = g.now_us() / 1e6 + 4; st['step'] = 6
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc(); failures.append('exception')
check(st['step'] == 6 and g.rd('mc_save_errors') == 0, f"played on and quit; {g.rd('mc_save_chunks_written')} chunks written")
n, bad = check_root(a.root); check(not bad, f'{n} saved chunks valid {bad[:3]}')
print('RESULT', 'FAIL' if failures else 'PASS', failures)
