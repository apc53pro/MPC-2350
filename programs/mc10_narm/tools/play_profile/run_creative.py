"""Creative mode in the real MC10 image (Unicorn), through the game's own input.

Loads New World with its GameType changed to 1. Checks the starting hotbar,
flying (double tap jump, up, down, landing), placing and breaking, pick
block, and the item selection screen: taking stacks, the wheel, the scroll
bar, Page Down, and closing. --trace DIR writes GPU command streams with one
picture for each page of the list.

    python run_creative.py game.narm game.map --root W [--trace DIR]
"""
import argparse, gzip, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
FW = Path(__file__).resolve().parents[2]
ENTER, ESC, SPACE, SHIFT, E, PAGE_DOWN = 0x28, 0x29, 0x2c, 0xe1, 0x08, 0x4e
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
a = p.parse_args(); a.watch = ''; a.walk = 0
root = Path(a.root)
if root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(FW / 'MC10/saves', root / 'MC10/saves')
for f in (root / 'MC10/saves').glob('*/level.dat*'):
    d = gzip.open(f).read(); at = d.index(b'\x03\x00\x08GameType') + 11
    f.write_bytes(gzip.compress(d[:at] + struct.pack('>i', 1) + d[at + 4:]))
g = Game(a); st = {'s': 0, 'frames': 0, 'wait': 0}; failures = []; pictures = []; wall = time.time()
if a.trace: g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True)


def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failures.append(what)
def stack(i, name='mc_inventory_slots'): return struct.unpack('<3i', bytes(g.uc.mem_read(g.gaddr(name) + i * 20, 12)))
def player(offset, fmt='<i'): return struct.unpack(fmt, bytes(g.uc.mem_read(g.gaddr('mc_player') + offset, 4)))[0]
def height(): return struct.unpack('<d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values') + 8, 8)))[0]
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def press(key): g.keys.extend([(key, 1), (key, 2)])
def pointer(x, y): g.wr('mc_menu_pointer_x', 72 + x); g.wr('mc_menu_pointer_y', 16 + y)
def click(slot, right=0):
    pointer(16 + slot % 8 * 18, 26 + slot // 8 * 18) if slot < 72 else pointer(16 + (slot - 72) * 18, 192)
    press(SPACE if right else ENTER)
def picture(name): pictures.append((name, g.presents))
FLYING, MAYFLY, GROUND = 96, 112, 52


def tour():
    """Each yield is the number of presents (or 50 ms waits) to go on for."""
    blocks = (1, 4, 45, 3, 5, 17, 18, 50, 44); filled = [i for i in range(9) if stack(i) == (blocks[i], 1, 0)]
    check(filled == [2, 4, 5, 6, 7, 8], f'blocks fill the empty hotbar slots {filled}; the save has 0, 1 and 3: {[stack(i) for i in (0, 1, 3)]}')
    check(g.rd('mc_inventory_creative') == 1 and player(MAYFLY) == 1, 'creative, may fly')
    picture('hotbar')
    # Flying: PlayerControllerSP's double tap within 7 ticks.
    start = height()
    for action in (1, 2, 1): g.keys.append((SPACE, action)); yield 3
    check(player(FLYING) == 1, 'a double tap on jump starts flying'); yield 12
    up = height(); check(up > start + 1.5, f'jump flies up: {start:.2f} to {up:.2f}')
    g.keys.append((SPACE, 2)); yield 20
    rest = height(); yield 10
    check(abs(height() - rest) < .02 and player(FLYING) == 1, f'released: stays at {rest:.2f}')
    g.keys.append((SHIFT, 1)); yield 8
    check(height() < rest - .5, f'sneak flies down: {height():.2f}')
    for _ in range(40):
        if player(GROUND) and not player(FLYING): break
        yield 4
    g.keys.append((SHIFT, 2)); check(player(FLYING) == 0 and abs(height() - start) < 1.1, f'landing ends it at {height():.2f}'); yield 3
    # Fire goes out at once.
    fire = g.gaddr('mc_survival') + 28; g.uc.mem_write(fire, struct.pack('<i', 100)); yield 4
    check(struct.unpack('<i', bytes(g.uc.mem_read(fire, 4)))[0] <= 0 and g.rd('mc_inventory_health') == 20, 'burning ends without damage')
    # Place, pick and break.
    for pitch, yaw in ((50.0, y) for y in range(0, 360, 45)):
        look(float(yaw), pitch); yield 3
        if g.rd('mc_edit_hit_valid') and g.rd('mc_edit_hit_side') == 1: break
    g.wr('mc_inventory_selected', 2); yield 2
    n = g.rd('mc_edit_count'); g.wr('mc_edit_use_presses', 1); yield 5
    check(g.rd('mc_edit_count') > n and stack(2) == (45, 1, 0), f'placing keeps the stack {stack(2)}'); picture('placed')
    g.wr('mc_inventory_selected', 0); yield 2
    g.wr('mc_edit_pick_presses', 1); yield 3
    check(g.rd('mc_inventory_selected') == 2, f'pick block selects the bricks: slot {g.rd("mc_inventory_selected")}')
    n = g.rd('mc_edit_count'); g.wr('mc_edit_attack_presses', 1); yield 4
    check(g.rd('mc_edit_count') > n, 'one click breaks')
    g.wr('mc_edit_pick_presses', 1); yield 3
    print('     then picking the ground selects slot', g.rd('mc_inventory_selected'))
    # The item selection screen.
    t = g.now_us(); press(E); yield 4
    check(g.rd('mc_container_kind') == 4 and g.rd('mc_ui_panel_loaded') == 4, 'E opens the item selection')
    print('     icons made', g.rd('mc_ui_icon_used'))
    click(1); yield 3
    check(stack(0, 'mc_inventory_carried') == (1, 1, 0), f'a click takes one {stack(0, "mc_inventory_carried")}')
    click(1); yield 2; click(1); yield 2; click(1, 1); yield 2
    check(stack(0, 'mc_inventory_carried') == (1, 2, 0), 'more clicks add, a right click takes away')
    click(72 + 8); yield 3
    check(stack(8) == (1, 2, 0) and stack(0, 'mc_inventory_carried') == (44, 1, 0), f'the hotbar slot swaps {stack(8)}')
    click(5); yield 3
    check(stack(0, 'mc_inventory_carried')[1] <= 0, 'another item clears the hand')
    pointer(300, 100); picture('page 0'); yield 3
    rows = 265 // 8 - 7
    for page in range(1, 5):
        press(PAGE_DOWN); yield 3
        row = min(8 * page, rows); shown = [struct.unpack('<3i', bytes(g.uc.mem_read(g.gaddr('mc_creative_shown') + i * 20, 12))) for i in range(72)]
        table = struct.unpack('<530h', bytes(g.uc.mem_read(g.gaddr('mc_creative_items'), 1060)))
        want = [(table[2 * k], 1, table[2 * k + 1]) if k < 265 else (0, 0, 0) for k in range(row * 8, row * 8 + 72)]
        check(shown == want, f'Page Down {page}: from row {row}'); picture(f'page {page}')
    # Mouse events: the wheel up a row, then the bar dragged to its middle.
    scroll = lambda: g.rd('mc_creative_scroll', '<f')
    if 'mc_mouse_ui_pending' in g.globals:
        g.uc.mem_write(g.gaddr('mc_mouse_ui_packet') + 20, struct.pack('<i', 1)); g.wr('mc_mouse_ui_pending', 32); yield 3  # NarmMouseEvent.wheel
        check(abs(scroll() * rows - (rows - 1)) < .01, f'the wheel moves one row: {scroll() * rows:.2f}')
        pointer(160, 98); g.wr('mc_mouse_ui_pending', 1); yield 3
        check(abs(scroll() - .5) < .001 and g.rd('mc_creative_dragging') == 1, f'the bar follows the pointer: {scroll():.3f}'); picture('dragged')
        g.wr('mc_mouse_ui_pending', 8); yield 3
        check(g.rd('mc_creative_dragging') == 0, 'and lets go')
    press(E); yield 6
    check(g.rd('mc_container_kind') == 0 and g.rd('mc_game_screen') == 0, 'E closes it'); picture('closed'); yield 3
    print('     icons made', g.rd('mc_ui_icon_used'))


def on_tick(g_):
    t = g.now_us() / 1e6
    if time.time() - wall > 200: failures.append('time limit'); g.uc.emu_stop()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118); press(ENTER); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50); press(ENTER); press(ENTER); st['s'] = 2
    elif st.get('tour') and g.presents == st['seen'] and t > st['at'] + .05: step()
def step():
    st['at'] = g.now_us() / 1e6; st['seen'] = g.presents; st['wait'] -= 1
    if st['wait'] > 0: return
    st['wait'] = next(st['tour'], None)
    if st['wait'] is None: st['wait'] = 1 << 30; st['done'] = 1; g.uc.emu_stop()
def on_frame(g_):
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0): st['frames'] += 1
    if st['frames'] < 4 or st.get('done'): return
    if 'tour' not in st: st['tour'] = tour()
    step()


g.run(on_frame, on_tick)
errors = {k: g.rd(k) for k in ('mc_gpu_error', 'mc_block_mesh_error', 'mc_tint_error', 'mc_render_list_error', 'mc_third_status', 'mc_viewmodel_status')}
if a.trace:
    Path(a.trace, 'trace.bin').write_bytes(bytes(g.trace)); Path(a.trace, 'pictures.txt').write_text('\n'.join(f'{n}\t{i + 2}' for n, i in pictures))
bad = failures or any(errors.values()) or not st.get('done')
print('errors', errors, f'presents {g.presents}, wall {time.time() - wall:.0f}s'); print('FAILED' if bad else 'OK'); sys.exit(1 if bad else 0)
