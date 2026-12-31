"""The sounds of the real MC10 image (Unicorn) through the firmware's own mixer
(sound.py): each action makes the sound of Minecraft 1.0, at its loudness and
pitch, and nothing else does.

    python run_sound.py game.narm game.map --root W --part hands|body|blocks|notes|jukebox|music

hands: steps, mining, picking up. body: eating, falling, standing (survival).
blocks: placing, breaking, a gate, a chest. notes: a note block's 25 notes.
jukebox: a record, and the save of a note block and a jukebox (creative).
music: a track of MC10/music against ffmpeg's decoding of the same file.
MC10_WAV=file.wav keeps what the speakers get.
"""
import argparse, gzip, math, shutil, struct, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
FW = Path(__file__).resolve().parents[2]
ENTER, ESC, W, U = 0x28, 0x29, 0x1a, 0x18
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--part', choices=('hands', 'body', 'blocks', 'notes', 'jukebox', 'music', 'mobs'), required=True)
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; failures = []; wall = time.time()
if root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
for f in (saves / 'New World').glob('level.dat*'):
    d = gzip.open(f).read(); at = d.index(b'\x03\x00\x08GameType') + 11
    f.write_bytes(gzip.compress(d[:at] + struct.pack('>i', a.part in ('blocks', 'notes', 'jukebox')) + d[at + 4:]))
(root / 'MC10/options.txt').write_text('key_key.use:22\n' + 'sound:0.0\n' * (a.part == 'music'))
if a.part in ('jukebox', 'music'): shutil.copytree(FW / 'MC10/music', root / 'MC10/music'); shutil.copytree(FW / 'MC10/records', root / 'MC10/records')
g = Game(a); st = {'frames': 0, 'wait': 0}
assert g.sound, 'needs a C++ compiler'
heard = g.sound.heard


def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failures.append(what)
def u32(at): return struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def stack(i, item, count=1, damage=0): g.uc.mem_write(g.gaddr('mc_inventory_slots') + i * 20, struct.pack('<5i', item, count, damage, 0, 0))
def eye(): return struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
def lift(blocks):
    for i in (1, 7, 10):
        at = g.gaddr('mc_fp_values') + i * 8; g.uc.mem_write(at, struct.pack('<d', struct.unpack('<d', bytes(g.uc.mem_read(at, 8)))[0] + blocks))
def block(x, y, z):
    for i in range(32):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if u32(b + 92) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4):
            at = (x & 15) << 11 | (z & 15) << 7 | y; m = g.uc.mem_read(u32(u32(b + 4)) + (at >> 1), 1)[0]
            return g.uc.mem_read(u32(b) + at, 1)[0], m >> 4 if at & 1 else m & 15
def hit(): return [g.rd('mc_edit_hit_' + n) for n in ('valid', 'x', 'y', 'z', 'side')]
def aim(x, y, z):
    dx, dy, dz = (q - r for r, q in zip(eye(), (x, y, z))); look(math.degrees(math.atan2(dz, dx)) - 90, -math.degrees(math.atan2(dy, math.hypot(dx, dz))))
STEPS = eval('[' + (FW / 'src/mc10_sound_table.tc').read_text().split('{')[1].split('}')[0] + ']')
def step_of(id): return g.sound.names[STEPS[id] & 7], 1.5 if STEPS[id] & 64 else 1.0
def broken_of(id): return g.sound.names[STEPS[id] >> 3 & 7], 1.5 if STEPS[id] & 64 else 1.0
AMBIENT = ('liquid_water', 'fire_fire', 'portal_portal', 'ambient_cave_cave', 'music')
def since(n, name=None): return [h for h in heard[n:] if h[1] not in AMBIENT and (name is None or h[1] == name)]
def loud(h): return math.hypot(h[2], h[3]) / .7
def close(x, y, by=.03): return abs(x - y) <= by


def hands():
    n = len(heard); x0, _, z0 = eye(); under = block(int(x0 // 1), int(eye()[1] - 1.62 - .2), int(z0 // 1))[0]
    for yaw in range(0, 360, 45):
        look(float(yaw), 0.0); g.keys.append((W, 1)); yield 14; g.keys.append((W, 2)); yield 3
        if len(since(n)) > 5: break
    steps = since(n); names = {h[1] for h in steps}
    check(len(steps) > 5 and all(x.startswith('step_') for x in names), f'steps over block {under}: {len(steps)} {names}')
    check(all(close(loud(h), .15 * (1 - 1.62 / 16)) for h in steps), f'steps: loudness {sorted({round(loud(h), 3) for h in steps})}, .15 heard from 1.62 above')
    check(all(close(h[2], h[3], .01) for h in steps), 'steps are in the middle'); yield 6
    # Mining the block below by hand: a hit every 4 ticks, then the break.
    for yaw in range(0, 360, 30):
        look(float(yaw), 60.0); yield 3
        if hit()[0] and block(*hit()[1:4])[0] in (2, 3, 12, 13): break
    v, x, y, z, side = hit(); id = block(x, y, z)[0]; n = len(heard); t = g.rd('mc_world_clock_ticks'); g.keys.append((ENTER, 1))
    for i in range(400):
        yield 1
        if block(x, y, z)[0] != id: break
    took = g.rd('mc_world_clock_ticks') - t; g.keys.append((ENTER, 2)); yield 4
    hits = [h for h in since(n, step_of(id)[0]) if close(h[4], step_of(id)[1] * .5)]; dist = math.dist(eye(), (x + .5, y + .5, z + .5))
    check(took // 4 - 1 <= len(hits) <= took // 4 + 2 and all(close(loud(h), .25 * (1 - dist / 16)) for h in hits), f'mining block {id} for {took} ticks: {len(hits)} hits, loudness {round(loud(hits[0]), 3) if hits else None}')
    b = [h for h in since(n, broken_of(id)[0]) if close(h[4], broken_of(id)[1] * .8)]
    check(len(b) == 1 and close(loud(b[0]), 1 - dist / 16, .06), f'it breaks: {b}')
    # The drop: walk to it.
    aim(x + .5, y + 1.6, z + .5); g.keys.append((W, 1)); yield 12; g.keys.append((W, 2)); yield 8
    check(len(since(n, 'random_pop')) == 1, f'picking up the drop pops: {since(n, "random_pop")}'); yield 5


def body():
    # Eating: every 4 ticks from 25 left, and a burp.
    stack(g.rd('mc_inventory_selected'), 297, 2); g.wr('mc_inventory_food', 8); look(0.0, -80.0); yield 3
    n = len(heard); g.keys.append((U, 1)); yield 36; g.keys.append((U, 2)); yield 3
    eat, burp = since(n, 'random_eat'), since(n, 'random_burp')
    check(6 <= len(eat) <= 9 and len(burp) == 1 and .9 <= burp[0][4] <= 1.001, f'eating: {len(eat)} bites, burp {burp}')
    # A fall of 9 blocks: 6 damage.
    n = len(heard); health = g.rd('mc_inventory_health'); lift(9); yield 40
    got = [h[1] for h in since(n)]; lost = health - g.rd('mc_inventory_health')
    check(got.count('damage_fallbig') == 1 and got.count('damage_hurtflesh') == 1 and any(h[1].startswith('step_') and close(h[4] % .75, 0) or close(h[4], .75) for h in since(n)), f'falling, {lost} hearts lost: {got}')
    n = len(heard); yield 30
    check(not since(n), f'standing still is silent: {since(n)}')


SIDES = ((0, -1, 0), (0, 1, 0), (0, 0, -1), (0, 0, 1), (-1, 0, 0), (1, 0, 0))
def creative():
    clicks = [h for h in heard if h[1] == 'random_click']
    check(len(clicks) >= 1 and all(close(loud(h), .25, .001) and h[2] == h[3] and close(h[4], 1, .001) for h in clicks), f'menu buttons click at a quarter: {clicks}')
    ex, ey, ez = eye()
    def ground(x, z):
        y = int(ey)
        while block(x, y, z)[0] == 0: y -= 1
        return y
    near = [(int(ex // 1) + i, int(ez // 1) + k) for i in range(-3, 4) for k in range(-3, 4) if 1.9 <= math.hypot(i, k) <= 3.2]
    free = [(x, ground(x, z), z) for x, z in near if block(x, ground(x, z), z)[0] in (1, 2, 3, 4, 13, 5) and int(ey) - 2 <= ground(x, z) <= int(ey) - 1]
    print('free ground', free)
    def put(x, y, z, item, count=5):
        """Use item on the top of (x, y, z)."""
        stack(0, item, count); aim(x + .5, y + .99, z + .5); yield 2
        if hit() == [1, x, y, z, 1]: g.wr('mc_edit_use_presses', 1); yield 4; st['put'] = 1
        else: st['put'] = 0
    def use(x, y, z, h=.5):
        stack(0, 0, 0); aim(x + .5, y + h, z + .5); yield 2; g.wr('mc_edit_use_presses', 1); yield 3
    todo = list(free); yaw = 0.0
    if a.part == 'blocks': yield from blocks(todo, put, use)
    if a.part == 'notes': yield from notes(todo, put, use, 25)
    if a.part == 'jukebox': yield from jukebox(todo, put, use)


def blocks(todo, put, use):
    for item, id in ((20, 20), (12, 12), (35, 35), (41, 41), (2, 2), (5, 5)):
        for x, y, z in list(todo):
            n = len(heard); yield from put(x, y, z, item)
            if not st['put'] or block(x, y + 1, z)[0] != id: continue
            s = since(n); dist = math.dist(eye(), (x + .5, y + 1.5, z + .5))
            check(len(s) == 1 and s[0][1] == step_of(id)[0] and close(s[0][4], step_of(id)[1] * .8) and close(loud(s[0]), 1 - dist / 16), f'placing {id}: {s}')
            n = len(heard); aim(x + .5, y + 1.5, z + .5); yield 2; g.wr('mc_edit_attack_presses', 1); yield 6; s = since(n)
            check(len(s) == 1 and s[0][1] == broken_of(id)[0] and close(s[0][4], broken_of(id)[1] * .8), f'breaking {id}: {s}'); break
        else: check(False, f'a place for {id}')
    # A door, a trapdoor needs a wall: doors and gates share the call.
    for x, y, z in list(todo):
        yield from put(x, y, z, 107)
        if not st['put'] or block(x, y + 1, z)[0] != 107: continue
        n = len(heard); yield from use(x, y + 1, z, .8); yield 3; s = since(n)
        check(len(s) == 1 and s[0][1] in ('random_door_open', 'random_door_close') and .9 <= s[0][4] <= 1.001, f'a gate: {s}'); todo.remove((x, y, z)); break
    else: check(False, 'a place for the gate')
    for x, y, z in list(todo):
        yield from put(x, y, z, 54)
        if not st['put'] or block(x, y + 1, z)[0] != 54: continue
        n = len(heard); yield from use(x, y + 1, z); yield 8; opened = since(n); n = len(heard); g.keys.extend([(ESC, 1), (ESC, 2)]); yield 14; closed = since(n)
        check([h[1] for h in opened] == ['random_chestopen'] and [h[1] for h in closed] == ['random_chestclosed'], f'a chest: {opened} {closed}'); todo.remove((x, y, z)); break
    else: check(False, 'a place for the chest')


def notes(todo, put, use, times):
    for x, y, z in list(todo):
        under = block(x, y, z)[0]; yield from put(x, y, z, 25)
        if not st['put'] or block(x, y + 1, z)[0] != 25: continue
        want = 'note_bd' if under in (1, 4) else 'note_bassattack' if under == 5 else 'note_snare' if under in (12, 13) else 'note_harp'; bad = 0; yield from use(x, y + 1, z); aimed = hit(); yield 2
        for i in range(2, times + 1):
            n = len(heard); g.wr('mc_edit_use_presses', 1); yield 2; s = since(n); pitch = 2 ** ((i % 25 - 12) / 12)
            if len(s) != 1 or s[0][1] != want or abs(s[0][4] / pitch - 1) > .002: bad += 1; print('  note', i, s, pitch)
        check(not bad, f'note block over {under}: {times} notes of {want}, each a semitone on, aimed at {aimed}'); todo.remove((x, y, z)); break
    else: check(False, 'a place for the note block')


def jukebox(todo, put, use):
    yield from notes(todo, put, use, 7)
    for x, y, z in list(todo):
        yield from put(x, y, z, 84)
        if not st['put'] or block(x, y + 1, z)[0] != 84: continue
        stack(0, 2257, 1); aim(x + .5, y + 1.5, z + .5); yield 2; n = len(heard); g.wr('mc_edit_use_presses', 1); yield 6
        dist = math.dist(eye(), (x, y + 1, z)); s = [h for h in heard[n:] if h[1] == 'music']; path = g.cstr(g.gaddr('mc_music_path'))
        check(len(s) == 1 and block(x, y + 1, z) == (84, 1) and path.endswith('/records/cat.adp') and close(s[0][2] / .7, .5 * (1 - dist / 64)), f'the jukebox plays {path}: {s}')
        text = bytes(g.uc.mem_read(g.gaddr('mc_edit_message'), 40)).split(b'\0')[0]; check(text == b'Now playing: C418 - cat', repr(text))
        yield 60; check(g.rd('mc_music') == 2, 'the record goes on'); yield from use(x, y + 1, z); yield 2
        check(block(x, y + 1, z) == (84, 0) and g.rd('mc_music') == 0, 'using it again takes the record out')
        stack(0, 2266, 1); aim(x + .5, y + 1.5, z + .5); yield 2; g.wr('mc_edit_use_presses', 1); yield 4; break
    else: check(False, 'a place for the jukebox')
    # What the save holds: Save and Quit, then read the region file.
    yield 45
    g.keys.extend([(ESC, 1), (ESC, 2)]); st['quit'] = 1; st['clicked'] = 0


def music():
    n = len(heard); at = g.gaddr('mc_music'); g.uc.mem_write(at + 8, struct.pack('<i', 0)); yield 3
    path = g.cstr(g.gaddr('mc_music_path')); check(g.rd('mc_music') == 1 and '/music/' in path, f'music starts when its wait is over: {path}'); st['from'] = len(g.sound.pcm) // 2
    wait = struct.unpack('<i', bytes(g.uc.mem_read(at + 8, 4)))[0]; check(12000 <= wait < 24000, f'the next in {wait} ticks')
    g.keys.append((W, 1)); yield 160; g.keys.append((W, 2)); st['track'] = path; g.uc.emu_stop()


def mobs():
    """The voices of animals and monsters: idle, hit, dying, an egg."""
    SIZE = 492; WALKED = 224; STAND = (1, 2, 3, 4, 5, 12, 13, 24)
    def at(k=0): return g.gaddr('mc_animals') + k * SIZE
    def set_(o, f, *v): g.uc.mem_write(at() + o, struct.pack('<' + f, *v))
    def place(kind):
        """The first animal turned into this kind, two blocks ahead, still and in good health."""
        g.wr('mc_animal_count', 1); x, y, z = eye(); x += 2; y -= 1.62; h = {90: .9, 91: 1.3, 92: 1.3, 93: .7, 50: 1.8, 54: 1.8, 51: 1.8, 52: .9}[kind]; w = .15 if kind == 93 else .7 if kind == 52 else .3 if kind < 90 else .45
        set_(4, 'i', kind); set_(24, '15d', x, y, z, x, y, z, 0, 0, 0, x - w, y, z - w, x + w, y + h, z + w); set_(156, '2i', {90: 10, 91: 8, 92: 10, 93: 4, 50: 20, 54: 20, 51: 20, 52: 16}[kind], -1)
        set_(276, '3i', 0, 0, 5000); set_(290, '4h', 0, 0, 0, 0); set_(302, 'h', 0); set_(320, 'h', 0); set_(268, 'i', 0); set_(456, '2h', 0, 0)  # nobody to go for
    for t in range(60):
        if g.rd('mc_animal_count'): break
        yield 5
    check(g.rd('mc_animal_count') > 0, 'an animal is there'); g.set_time(18000)  # no zombie burns
    for kind, idle, hurt, dead in ((90, 'mob_pig', 'mob_pig', 'mob_pigdeath'), (91, 'mob_sheep', 'mob_sheep', 'mob_sheep'), (92, 'mob_cow', 'mob_cowhurt', 'mob_cowhurt'), (93, 'mob_chicken', 'mob_chickenhurt', 'mob_chickenhurt'),
                                   (54, 'mob_zombie', 'mob_zombiehurt', 'mob_zombiedeath'), (50, '', 'mob_creeper', 'mob_creeperdeath'), (51, 'mob_skeleton', 'mob_skeletonhurt', 'mob_skeletonhurt'), (52, 'mob_spider', 'mob_spider', 'mob_spiderdeath')):
        place(kind); n = len(heard); set_(302, 'h', 1001); yield 3; h = since(n, idle)
        check(len(h) == 1 and .79 < h[0][4] < 1.21 if idle else not [s for s in since(n) if s[1].startswith('mob')], f'{idle or "a creeper is silent"}: {since(n)}')
        for what, name, health in (('hit', hurt, 100), ('killed', dead, 1)):
            place(kind); set_(156, 'i', health); stack(g.rd('mc_inventory_selected'), 0, 0)
            aim(eye()[0] + 2, eye()[1] - 1.3, eye()[2]); yield 2
            for t in range(6):
                if g.rd('mc_animal_aim'): break
                yield 1
            n = len(heard); g.wr('mc_edit_attack_presses', 1); yield 3; h = since(n, name)
            check(len(h) == 1, f'{what}: {name} {since(n)}'); len(h) == 1 or print('aim', g.rd('mc_animal_aim'), 'health', struct.unpack('<i', bytes(g.uc.mem_read(at() + 156, 4)))[0], 'arrows', g.rd('mc_arrow_count'), 'player', eye(), 'it', struct.unpack('<3d', bytes(g.uc.mem_read(at() + 24, 24))))
    place(93); n = len(heard); set_(284, 'i', 1); yield 3; check(len(since(n, 'mob_chickenplop')) == 1, f'an egg: {since(n)}')
    # A step sounds where the animal is, not where the player is. Looking along +z, +x is on the left.
    got = {}
    for name, dx, dz in (('left', 4, 0), ('right', -4, 0), ('near', 0, 2), ('far', 0, 10), ('out of hearing', 0, 18)):
        look(0, 0); yield 2; x, y, z = eye(); x += dx; z += dz; top = next((v for v in range(int(y) + 12, 0, -1) if block(math.floor(x), v, math.floor(z)) and block(math.floor(x), v, math.floor(z))[0] in STAND), None)
        if top is None: check(False, f'no ground {name}'); continue
        g.wr('mc_animal_count', 1); set_(4, 'i', 92); y = top + 1; set_(24, '15d', x, y, z, x, y, z, 0, 0, 0, x - .45, y, z - .45, x + .45, y + 1.3, z + .45)
        set_(156, '2i', 10, -1); set_(276, '3i', 0, 0, 5000); set_(302, 'h', -100); n = len(heard); set_(WALKED, 'f', 50.0); set_(264, 'i', 1); yield 3
        got[name] = [h for h in since(n) if h[1].startswith('step_')]; print(name, f'{math.dist((x, y, z), eye()):.1f} blocks', got[name])
    check(all(len(got.get(k, ())) == 1 for k in ('left', 'right', 'near', 'far')) and not got.get('out of hearing'), 'one step each, none out of hearing')
    if all(got.get(k) for k in ('left', 'right', 'near', 'far')):
        check(got['left'][0][2] > 3 * got['left'][0][3] and got['right'][0][3] > 3 * got['right'][0][2], 'left and right')
        check(loud(got['near'][0]) > 1.7 * loud(got['far'][0]), f'softer when far: {loud(got["near"][0]):.4f}, {loud(got["far"][0]):.4f}')


flow = {'game': None}
def on_tick(_):
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > 75: check(False, f'time limit, tick {g.rd("mc_world_clock_ticks")}'); g.uc.emu_stop(); return
    if flow['game'] is None and time.time() - wall > 40: check(False, f'the world did not open: {g.presents} presents'); g.uc.emu_stop(); return
    t = g.now_us() / 1e6
    if not st.get('opened') and g.presents >= 2 and t > st.get('at', 0):
        s = st['menu'] = st.get('menu', 0) + 1
        def pointer(x, y): g.wr('mc_menu_pointer_x', x); g.wr('mc_menu_pointer_y', y)
        if s == 1: pointer(160, 118); g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['at'] = t + .8
        else: pointer(160, 50); g.keys.extend([(ENTER, 1), (ENTER, 2)] * 2); st['opened'] = 1  # a double click
    if st.get('quit') and g.rd('mc_game_paused') and not st['clicked']:
        b = g.gaddr('mc_game_buttons'); st['clicked'] = 1
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 24 + 120 + 8 - 16 + 10); g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['end'] = t + 2
    if st.get('end') and t > st['end']: g.uc.emu_stop()
def on_frame(_):
    if not st.get('opened') or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3 or g.rd('mc_stream_status') or st.get('quit'): return
    if flow['game'] is None: flow['game'] = {'hands': hands, 'body': body, 'music': music, 'mobs': mobs}.get(a.part, creative)(); st['wait'] = 0
    if a.part != 'mobs': g.wr('mc_animal_count', 0)  # their steps would be heard
    if g.rd('mc_world_clock_ticks') < st['wait'] or g.rd('mc_edit_use_presses'): return
    try: st['wait'] = g.rd('mc_world_clock_ticks') + next(flow['game'])
    except StopIteration:
        if not st.get('quit'): g.uc.emu_stop()


if a.part == 'music': g.sound.wav = str(root / 'music.wav')
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc(); check(False, 'the program ran')
if a.part == 'music' and st.get('track'):
    import numpy as np
    raw = (root / st['track'].lstrip('/')).read_bytes(); head = struct.pack('<4sI4s4sIHHIIHHHH4sI', b'RIFF', len(raw) + 40, b'WAVE', b'fmt ', 20, 17, 2, 22050, 22200, 1024, 4, 2, 1017, b'data', len(raw))
    ref = np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', '-', '-f', 's16le', '-'], input=head + raw, capture_output=True).stdout, '<i2').reshape(-1, 2).astype(float)
    out = np.array(g.sound.pcm, float).reshape(-1, 2) / .7; start = next((i for i in range(st['from'] - 48000, len(out)) if i >= 0 and abs(out[i]).max() > 2), None)
    # Where the sound begins in both, then a second at a time.
    n = 48000; worst = 1.0; first = np.flatnonzero(np.abs(ref).max(1) > 60)[0]; at = np.arange(len(ref) * 48000 // 22050) * 22050 / 48000
    line = np.stack([np.interp(at, np.arange(len(ref)), ref[:, k]) for k in (0, 1)], 1); chunk = out[start + 24000:start + 24000 + n, 0]
    size = 1 << 21; far = line[:size // 2, 0]; match = np.fft.irfft(np.fft.rfft(far, size) * np.conj(np.fft.rfft(chunk, size)), size)[:size // 2 - n]
    power = np.concatenate([[0], np.cumsum(far ** 2)]); match = match[:len(power) - n]  # louder parts match more: per loudness
    lag = int(np.argmax(match / np.sqrt(np.maximum(power[n:n + len(match)] - power[:len(match)], 1e4)))) - 24000 - start
    good = []
    for i in range(start + 24000, len(out) - n, n):
        x, y = out[i:i + n].ravel(), line[i + lag:i + lag + n].ravel()
        good.append(float(x @ y / math.sqrt((x @ x) * (y @ y) + 1e-9)))
    print('likeness of each second', [round(v, 4) for v in good])
    check(len(good) >= 5 and min(good) > .97, f'{st["track"]}: {len(good)} s equal to ffmpeg, no gap (steps play over it)')
if a.part == 'jukebox':
    import zlib
    found = {}
    for f in saves.rglob('*.mcr'):
        d = f.read_bytes()
        for i in range(1024):
            o = struct.unpack_from('>I', d, i * 4)[0]
            if o >> 8: c = zlib.decompress(d[(o >> 8) * 4096 + 5:(o >> 8) * 4096 + 4 + struct.unpack_from('>I', d, (o >> 8) * 4096)[0]])
            else: continue
            for name, key, size in ((b'\x08\0\x02id\0\x05Music', b'\x01\0\x04note', 1), (b'\x08\0\x02id\0\x0cRecordPlayer', b'\x03\0\x06Record', 4)):
                k = c.find(name)
                if k >= 0: j = c.find(key, k); found[name[7:]] = int.from_bytes(c[j + len(key):j + len(key) + size], 'big')
    check(found == {b'Music': 7, b'RecordPlayer': 2266}, f'saved: {found}')
print('starts', len(heard), 'files read', g.rd('mc_gpu_error'), f'{time.time() - wall:.0f} s')
print('FAILED' if failures else 'ALL PASS', failures or ''); sys.exit(bool(failures))
