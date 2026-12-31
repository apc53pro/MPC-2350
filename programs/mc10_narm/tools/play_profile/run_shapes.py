"""Show everything that is drawn from the program's embedded data.

Loads New World, then writes one block of every kind with its own shape
(stairs, fences, bars, rails, redstone, vines...) in many metadata values
around the player, fills the inventory, wears armor, and goes through: the
views around, each hotbar item in hand, both third-person cameras, the
inventory, workbench, furnace, chest and large chest screens. The parts
are separate runs, so they can go side by side. With --trace the GPU command stream is written: two builds that draw the same
write identical files (use --fixed-clock).

    python run_shapes.py game.narm game.map --part shapes|hand|screens --root W --fixed-clock --trace t.bin
"""
import argparse, struct, sys, time
from unicorn.arm_const import UC_ARM_REG_LR
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

ENTER, ESC, E = 0x28, 0x29, 0x08
CHUNK_BYTES, STATE_OFFSET = 116, 92  # sizeof(struct MCResidentChunk), .state
SHAPES = (26, 27, 28, 29, 33, 34, 51, 55, 66, 69, 75, 76, 81, 85, 93, 94, 101, 102, 104, 105, 106, 107, 111, 113,
          117, 118, 120, 122)
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
p.add_argument('--part', choices=('shapes', 'hand', 'screens'), required=True); p.add_argument('--trace'); p.add_argument('--fixed-clock', action='store_true')
a = p.parse_args(); a.watch = ''; a.walk = 0
if a.fixed_clock: a.cpi_text = a.cpi_fast = 0.0
g = Game(a); g.trace = None
u32 = lambda at: struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
st = {'s': 0, 'at': 0, 'frames': 0, 'wait': 0}; failures = []; wall = time.time()


def slot_of(x, z):
    for i in range(26):  # MC_RUNTIME_CHUNKS
        b = g.gaddr('mc_runtime_chunks') + i * CHUNK_BYTES
        if u32(b + STATE_OFFSET) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4): return i, b
    raise SystemExit(f'no chunk at {x},{z}')


def put(x, y, z, block, meta=0):
    i, b = slot_of(x, z); at = (x & 15) << 11 | (z & 15) << 7 | y
    g.uc.mem_write(u32(b) + at, bytes([block]))
    cell = u32(u32(b + 4)) + (at >> 1); old = g.uc.mem_read(cell, 1)[0]
    g.uc.mem_write(cell, bytes([old & 0xf0 | meta if at & 1 == 0 else old & 15 | meta << 4]))
    # Rescan the chunk's columns before the next frame.
    g.uc.mem_write(g.gaddr('mc_surface_scan') + i * 32, b'\xff' * 32)
    work = g.gaddr('mc_surface_work') + i * WORK
    g.uc.mem_write(work, struct.pack({1: '<B', 4: '<I'}[WORK], g.uc.mem_read(work, 1)[0] | 10))


def slot(index, item, count=1, damage=0):
    g.uc.mem_write(g.gaddr('mc_inventory_slots') + index * 20, struct.pack('<5i', item, count, damage, 0, 0))


def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def press(key): g.keys.extend([(key, 1), (key, 2)])
def name(text): print(f'{text}: presents {g.presents}, {len(g.trace or b"")} trace bytes', flush=True)


def tour():
    """Each yield is the number of frames to wait."""
    look(0.0, 60.0); yield 3
    if not g.rd('mc_edit_hit_valid'): raise SystemExit('no block below the player')
    hx, hy, hz = (g.rd('mc_edit_hit_' + c) for c in 'xyz')
    ground = hy + 1
    g.trace = bytearray() if a.trace else None
    if a.part == 'shapes':
        # Rows of shapes: a block apart so that they do not connect, then a patch of each connecting kind.
        n = 0
        for meta in (0, 1, 2, 3, 5, 8, 12):
            for k, block in enumerate(SHAPES):
                put(hx - 14 + k, ground + 1 + n % 3 * 2, hz + 4 + n // 3 * 2, block, meta)
            n += 1
        for k, block in enumerate((55, 85, 101, 102, 104, 106, 113, 51)):
            for dx, dz in ((0, 0), (1, 0), (0, 1), (2, 0), (1, 2), (2, 2), (0, 2)): put(hx - 12 + k * 4 + dx, ground + 1, hz - 6 + dz, block, 7 if block == 104 else 1)
        yield 6
        for yaw in (0, 45, 90, 135, 180, 225, 270, 315): look(float(yaw), 5.0); yield 2
        name('shapes')
        return
    items = (54, 58, 61, 86, 2, 101, 276, 261, 50)
    for i, item in enumerate(items): slot(i, item, 3 if item < 256 else 1)
    for i, item in enumerate((256, 260, 298, 322, 351, 5, 17, 24, 35, 44, 47, 84, 91, 98, 103, 323, 325, 345)): slot(9 + i, item, 1, 5 if item in (35, 351) else 0)
    for i, item in enumerate((301, 308, 311, 314)): slot(36 + i, item)
    g.wr('mc_inventory_changed', 1)
    press(E); yield 6
    name('inventory'); press(ESC); yield 3
    if a.part == 'screens': yield from screens(); return
    look(180.0, 10.0)
    for i in range(9): g.wr('mc_inventory_selected', i); yield 3
    name('hand')
    for camera_no in (0, 1):
        g.wr('mc_game_camera_toggle_pending', 1)
        for i in range(9) if camera_no == 0 else (2, 5, 7): g.wr('mc_inventory_selected', i); yield 1
    slot(39, 86); yield 3
    g.wr('mc_game_camera_toggle_pending', 1); yield 3
    name('third person')


def screens():
    look(0.0, 60.0); yield 3
    hx, hy, hz = (g.rd('mc_edit_hit_' + c) for c in 'xyz')
    for title, blocks, kind in (('workbench', ((0, 58),), 1), ('furnace', ((0, 61),), 3), ('chest', ((0, 54),), 2), ('large chest', ((0, 54), (1, 54)), 2)):
        for y in (1, 2):
            for dx in (0, 1): put(hx + dx, hy + y, hz, 0)
        for dx, block in blocks: put(hx + dx, hy, hz, block, 2)
        look(0.0, 60.0); yield 4
        g.wr('mc_edit_use_presses', 1); yield 6
        open_kind = g.rd('mc_container_kind')
        ok = open_kind == kind and g.rd('mc_ui_panel_loaded') == {2: 2 + g.rd('mc_container_rows')}.get(kind, kind)
        name(f'{"PASS" if ok else "FAIL"} {title}: kind {open_kind}, rows {g.rd("mc_container_rows")}')
        if not ok: failures.append(title)
        press(ESC); yield 5


def on_tick(g_):
    t = g.now_us() / 1e6
    if g.presents != st.get('presents'): st['presents'] = g.presents; st['since'] = time.time()
    elif time.time() - st['since'] > 40:  # a menu that waits for input draws nothing
        print(f'STUCK at frame {g.presents} in {g.func_of(g.uc.reg_read(UC_ARM_REG_LR))}'); failures.append('stuck'); g.uc.emu_stop()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118); press(ENTER); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50); press(ENTER); press(ENTER); st['s'] = 2


def on_frame(g_):
    if a.fixed_clock: g.cycles += 375 * 50000  # one tick per frame
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0): st['frames'] += 1
    if st['frames'] < 4: return
    st['wait'] -= 1
    if st['wait'] > 0: return
    st.setdefault('tour', tour())
    st['wait'] = next(st['tour'], None)
    if st['wait'] is None: st['wait'] = 1 << 30; g.uc.emu_stop()


symbols = {l.split()[2]: int(l.split()[3]) for l in Path(a.map).read_text().splitlines() if len(l.split()) >= 4 and l.split()[0] in ('data', 'fdata')}
WORK = symbols['mc_surface_work'] // 16  # MC_SURFACE_SLOTS
g.run(on_frame, on_tick)
errors = {k: g.rd(k) for k in ('mc_gpu_error', 'mc_block_mesh_error', 'mc_tint_error', 'mc_render_list_error', 'mc_third_status', 'mc_viewmodel_status')}
print('errors', errors, f'wall {time.time() - wall:.0f}s')
if a.trace: Path(a.trace).write_bytes(bytes(g.trace or b''))
bad = failures or any(errors.values()) or 'tour' not in st or st['wait'] != 1 << 30
print('FAILED' if bad else 'OK'); sys.exit(1 if bad else 0)
