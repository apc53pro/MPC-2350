"""Draw one scene for everything that Minecraft 1.0 blends.

Loads New World, builds a small stage in front of the player (water, ice,
portal) and steps through the scenes listed in `scenes`. The GPU trace of a
part is written with a list of its pictures: <out>.json {scene: present}.
The parts are separate runs, so they can go side by side. Replay a picture
with tools/rtl_replay: rtl-replay.exe <out>.bin 1 picture.raw <present>.

    python run_blend.py game.narm game.map --part world|held|person|menus|animated --root W --out P
"""
import os, argparse, json, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

ENTER, ESC, E = 0x28, 0x29, 0x08
CHUNK_BYTES, STATE_OFFSET = 116, 92  # sizeof(struct MCResidentChunk), .state
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--out', required=True)
p.add_argument('--part', choices=('world', 'held', 'person', 'menus', 'animated'), required=True)
p.add_argument('--fast', action='store_true', help='fast graphics')
a = p.parse_args(); a.watch = ''; a.walk = 0; a.fixed_clock = True; a.cpi_text = a.cpi_fast = 0.0
g = Game(a); g.trace = bytearray()
u32 = lambda at: struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
st = {'s': 0, 'at': 0, 'frames': 0, 'wait': 0}; shots = {}; wall = time.time()
symbols = {l.split()[2]: int(l.split()[3]) for l in Path(a.map).read_text().splitlines()
           if len(l.split()) >= 4 and l.split()[0] in ('data', 'fdata')}
WORK = symbols['mc_surface_work'] // 16  # MC_SURFACE_SLOTS
SURVIVAL = ('hurt_time hearts_life last_damage prev_health death_time dead attack_time fire').split()


SOLID = (1, 12, 49)


def put(x, y, z, block, meta=0):
    for i in range(26):  # MC_RUNTIME_CHUNKS
        b = g.gaddr('mc_runtime_chunks') + i * CHUNK_BYTES
        if u32(b + STATE_OFFSET) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4): break
    else: raise SystemExit(f'no chunk at {x},{z}')
    at = (x & 15) << 11 | (z & 15) << 7 | y
    g.uc.mem_write(u32(b) + at, bytes([block]))
    cell = u32(u32(b + 4)) + (at >> 1); old = g.uc.mem_read(cell, 1)[0]
    g.uc.mem_write(cell, bytes([old & 0xf0 | meta if at & 1 == 0 else old & 15 | meta << 4]))
    if block not in SOLID:  # sky light, as on open ground
        cell = u32(u32(b + 8)) + (at >> 1); old = g.uc.mem_read(cell, 1)[0]
        g.uc.mem_write(cell, bytes([old | (15 if at & 1 == 0 else 0xf0)]))
    g.uc.mem_write(g.gaddr('mc_surface_scan') + i * 32, b'\xff' * 32)
    work = g.gaddr('mc_surface_work') + i * WORK
    g.uc.mem_write(work, struct.pack({1: '<B', 4: '<I'}[WORK], g.uc.mem_read(work, 1)[0] | 10))


def slot(index, item, count=1, damage=0, enchanted=0):
    # The tag of an enchanted item: {ench:[{id:16s,lvl:1s}]}, at the end of the tag store.
    tag = bytes.fromhex('0a0000' '0900046' '56e6368' '0a00000001' '020002' '6964' '0010' '020003' '6c766c' '0001' '00' '00')
    at = symbols['mc_inventory_tags'] - 64
    g.uc.mem_write(g.gaddr('mc_inventory_tags') + at, tag)
    g.uc.mem_write(g.gaddr('mc_inventory_slots') + index * 20,
                   struct.pack('<5i', item, count, damage, at if enchanted else 0, len(tag) if enchanted else 0))


def survival(**fields):
    for k, v in fields.items(): g.uc.mem_write(g.gaddr('mc_survival') + SURVIVAL.index(k) * 4, struct.pack('<i', v))
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def press(key): g.keys.extend([(key, 1), (key, 2)])
def shot(name): shots[name] = g.presents; print(f'{name}: present {g.presents}, {len(g.trace)} trace bytes, wall {time.time() - wall:.0f}s', flush=True)


def scenes():
    """Each yield is the number of frames to wait."""
    g.set_time(6000); look(0.0, 60.0); yield 3
    g.wr('mc_fx_vignette_value', 0.0, '<f')  # as after some time in daylight; it starts at 1
    fp = struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
    px, py, pz = (int(v // 1) for v in fp); ground = py - 2
    print('player', fp, 'ground', ground)
    if a.part == 'world':
        for x in range(-3, 4):  # a level stage: pool of water, ice, a portal
            for z in range(1, 9):
                for y in range(1, 5): put(px + x, ground + y, pz + z, 0)
                put(px + x, ground, pz + z, 12 if z < 7 else 1)
                if -3 < x < 3 and 2 < z < 7: put(px + x, ground, pz + z, 9 if x < 1 else 79); put(px + x, ground - 1, pz + z, 1)
        for x in (-1, 0):
            for y in (1, 2, 3): put(px + x, ground + y, pz + 8, 90)
            put(px + x, ground + 4, pz + 8, 49)
        for x in (-2, 1):
            for y in range(1, 5): put(px + x, ground + y, pz + 8, 49)
        look(0.0, 25.0); yield 8; shot('water')
        look(0.0, 55.0); yield 3; shot('pool')
        put(px, ground, pz + 1, 1); look(0.0, 62.0); yield 4
        hit = [g.rd('mc_edit_hit_' + c) for c in 'xyz']
        for c, v in zip('xyz', hit): g.wr('mc_mine_' + c, v)
        g.keys.append((ENTER, 1))  # attack held: a tick without it clears the damage
        for _ in range(4):
            for n in ('damage', 'previous'): g.wr('mc_mine_' + n, .75, '<f')
            yield 1
        shot('cracks'); g.keys.append((ENTER, 2)); yield 2
        for time_, yaw, pitch, name in ((1500, -90.0, -20.0, 'sun'), (12700, 90.0, -5.0, 'sunset'), (18000, 0.0, -80.0, 'moon')):
            g.wr('mc_fx_vignette_value', float(name == 'moon'), '<f'); g.set_time(time_); look(yaw, pitch); yield 4; shot(name)
        g.set_time(6000); look(0.0, 10.0)
        for x in range(-2, 3):
            for z in range(-2, 5):
                for y in range(1, 4): put(px + x, ground + y, pz + z, 9)
        yield 4; shot('underwater')
    elif a.part == 'animated':
        for x in range(-4, 5):  # lava and water that flow to the player, fire, a portal
            for z in range(1, 9):
                for y in range(1, 6): put(px + x, ground + y, pz + z, 0)
                put(px + x, ground, pz + z, 1)
        for z in range(2, 8):
            for x in (-3, -2): put(px + x, ground + 1, pz + z, 10 if z < 7 else 11, 7 - z)
            for x in (2, 3): put(px + x, ground + 1, pz + z, 8 if z < 7 else 9, 7 - z)
        for z in (3, 5): put(px, ground + 1, pz + z, 51)
        for x in (-1, 0):
            for y in (1, 2, 3): put(px + x, ground + y, pz + 8, 90)
            put(px + x, ground + 4, pz + 8, 49)
        for x in (-2, 1):
            for y in range(1, 5): put(px + x, ground + y, pz + 8, 49)
        look(0.0, 25.0); yield 8
        for n in range(6): shot(f'tick{n}'); yield 1  # one tick per frame
        look(0.0, 50.0); yield 2; shot('down')
        survival(fire=200); look(0.0, 0.0); yield 2; shot('burning')
    elif a.part == 'held':
        for i, item in enumerate((276, 322, 261, 298, 1, 50, 278)): slot(i, item, 1, 0, item in (276, 278))
        g.wr('mc_inventory_changed', 1); press(E); yield 4; press(ESC); look(0.0, 20.0); yield 4  # loads the icons
        for i, name in ((0, 'sword'), (1, 'apple')): g.wr('mc_inventory_selected', i); yield 5; shot(name)
        survival(fire=200); yield 2; shot('fire')
        survival(fire=0); slot(39, 86); yield 3; shot('pumpkin'); slot(39, 0, 0)
        for y in range(1, 5):
            for x in range(-2, 3):
                for z in range(-2, 3):
                    if max(abs(x), abs(z)) == 2 or y == 4: put(px + x, ground + y, pz + z, 1)
        g.wr('mc_fx_vignette_value', 1.0, '<f'); look(0.0, 5.0); yield 2; shot('vignette')
    elif a.part == 'person':
        slot(0, 276, 1, 0, 1); slot(39, 310, 1, 0, 1); slot(38, 307); slot(37, 304); g.wr('mc_inventory_selected', 0); g.wr('mc_inventory_changed', 1)
        press(E); yield 4; press(ESC); yield 4
        g.wr('mc_game_camera_toggle_pending', 1); look(0.0, 25.0); yield 4; shot('back')
        survival(hurt_time=9); yield 1; shot('hurt'); survival(hurt_time=0)
        g.wr('mc_game_camera_toggle_pending', 1); yield 3; shot('front')
        g.wr('mc_game_camera_toggle_pending', 1); look(0.0, 60.0); slot(1, 276, 1, 0, 1); g.wr('mc_inventory_selected', 1); yield 2
        for drop in range(2): g.keys.extend([(0x14, 1), (0x14, 2)]); g.wr('mc_inventory_selected', 0); yield 12
        shot('dropped')
    else:
        slot(0, 276, 1, 0, 1); slot(9, 322); slot(39, 310, 1, 0, 1); g.wr('mc_inventory_changed', 1)
        press(E); yield 6; shot('inventory'); press(ESC); yield 4
        press(ESC); yield 6; shot('pause'); press(ESC); yield 6
        g.wr('mc_inventory_health', 0); survival(death_time=19); yield 8; shot('died')


def on_tick(g_):
    t = g.now_us() / 1e6
    if g.presents != st.get('presents'): st['presents'] = g.presents; st['since'] = time.time()
    elif 'scenes' in st and st['frames'] >= 4 and time.time() - st['since'] > (4 if os.environ.get('NOGUARD') else 60):  # a screen that waits for input draws nothing
        st['since'] = time.time(); st['wait'] = 0; step()
    elif time.time() - st['since'] > (100 if os.environ.get('NOGUARD') else 900): print(f'STUCK at present {g.presents}'); g.uc.emu_stop()
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118); press(ENTER); st['s'] = 1; st['at'] = t
    elif st['s'] == 1 and t > st['at'] + 0.5:
        if a.part == 'menus' and 'worlds' not in shots: shot('worlds')
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50); press(ENTER); press(ENTER); st['s'] = 2


def on_frame(g_):
    g.cycles += 375 * 50000  # one tick per frame
    if st['s'] == 2 and g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and g.frames[-1].get('passes', 0): st['frames'] += 1
    if st['frames'] < 4: return
    if st['frames'] == 4: g.wr('mc_stream_dirty', g.rd('mc_stream_dirty'))
    st['wait'] -= 1
    if st['wait'] <= 0: step()


def step():
    st.setdefault('scenes', scenes())
    st['wait'] = next(st['scenes'], None)
    if st['wait'] is None: st['wait'] = 1 << 30; g.uc.emu_stop()


root = Path(a.root)
(root / 'MC10/options.txt').write_text(f'worldBehindMenus:true\nfancyGraphics:{"false" if a.fast else "true"}\n')
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()
errors = {k: g.rd(k) for k in ('mc_gpu_error', 'mc_block_mesh_error', 'mc_tint_error', 'mc_render_list_error', 'mc_third_status', 'mc_viewmodel_status')}
print('errors', errors, f'wall {time.time() - wall:.0f}s')
Path(a.out + '.bin').write_bytes(bytes(g.trace)); Path(a.out + '.json').write_text(json.dumps(shots))
bad = any(errors.values()) or st['wait'] != 1 << 30
print('FAILED' if bad else 'OK'); sys.exit(1 if bad else 0)
