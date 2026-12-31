"""Pigs, sheep, cows, chickens and monsters in the real MC10 image.

    python run_animals.py game.narm game.map --root W --part P [--trace DIR] [--prof]

P is kinds (all four, grown and young, from the front and the side), coats
(sheared, dyed, saddled), harm (hurt, dying, burning), ride (on a pig, first and
third person), clicks (wheat, a calf born, shears, a bucket, a blow, with the
mouse button), danger (an arrow, TNT and lightning), wild (what spawns in time and
on new land), monsters (zombies and creepers from four sides, about to explode,
charged, hurt, burning), hunt (they come for the player, by night and in Survival:
blows), bones (skeletons, spiders and one riding the other from four sides), shoot
(a skeleton's arrows), leap (a spider by night), cage (a monster spawner, broken,
saved), bang (a creeper explodes), night (what appears in the dark), sun (what it
and Peaceful do to zombies), crowd (--animals N of them walking in the view, or with --away out of it; frame times),
or save and then load with the same --root. In the saved world in Creative mode.
Prints the CPU's time per frame.
"""
import argparse, collections, gzip, json, math, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
FW = Path(__file__).resolve().parents[2]; ENTER = 0x28
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--part', choices=('kinds', 'coats', 'harm', 'ride', 'clicks', 'danger', 'wild', 'monsters', 'bones', 'shoot', 'leap', 'cage', 'hunt', 'bang', 'night', 'sun', 'crowd', 'far', 'save', 'load'), required=True)
p.add_argument('--prof', action='store_true'); p.add_argument('--animals', type=int, default=16); p.add_argument('--away', action='store_true')
p.add_argument('--monsters', type=int, default=0, help='so many of the crowd are zombies'); p.add_argument('--limit', type=int, default=85); p.add_argument('--pitch', type=float, default=8.0)
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; wall = time.time(); pictures = []
if a.part != 'load' and root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True, exist_ok=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); a.part == 'load' or shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
for f in (saves / 'New World').glob('level.dat*'):
    d = gzip.open(f).read(); at = d.index(b'\x03\0\x08GameType') + 11
    f.write_bytes(gzip.compress(d[:at] + struct.pack('>i', a.part not in ('hunt', 'bang', 'shoot', 'leap')) + d[at + 4:]))
g = Game(a); st = {'wait': 0, 'at': 0.0}
if a.trace: g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True)
start = dict((n, x) for x, n in g.funcs)
calls = collections.deque(); ARGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
def u32(at): return struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
def wf(name, v): g.uc.mem_write(g.gaddr(name), struct.pack('<f', v))
def block(x, y, z):
    for i in range(32):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if u32(b + 92) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4):
            return g.uc.mem_read(u32(b) + ((x & 15) << 11 | (z & 15) << 7 | y), 1)[0]
def ground(x, z):
    y = 100
    while block(x, y, z) in (0, 18, 17, 31, 37, 38): y -= 1
    return y
def eye(): return struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
def ticks(): return g.rd('mc_world_clock_ticks')
def inject():
    """Calls waiting in the queue run before the next tick's clicks."""
    at = start['mc_edit_tick']; keep = {}
    def enter(u, x, z, d):
        if not calls and not keep:
            if st.get('use'): u.reg_write(UC_ARM_REG_R1, 1)
            return
        if not keep:
            keep['lr'] = u.reg_read(UC_ARM_REG_LR); keep['sp'] = u.reg_read(UC_ARM_REG_SP); keep['args'] = [u.reg_read(r) for r in ARGS]; u.reg_write(UC_ARM_REG_SP, (keep['sp'] & ~7) - 16)
        if not calls:
            u.reg_write(UC_ARM_REG_LR, keep['lr']); u.reg_write(UC_ARM_REG_SP, keep['sp'])
            for r, v in zip(ARGS, keep['args']): u.reg_write(r, v)
            keep.clear(); return enter(u, x, z, d)
        while calls and callable(calls[0]): calls.popleft()()
        if not calls: u.reg_write(UC_ARM_REG_PC, at | 1); return enter(u, x, z, d)
        name, *args = calls.popleft()
        for r, v in zip(ARGS, args): u.reg_write(r, v & 0xffffffff)
        if len(args) > 4: u.mem_write(u.reg_read(UC_ARM_REG_SP), struct.pack('<I', args[4] & 0xffffffff))
        u.reg_write(UC_ARM_REG_LR, at | 1); u.reg_write(UC_ARM_REG_PC, start[name] | 1)
    g.uc.hook_add(UC_HOOK_CODE, enter, begin=at, end=at)
def put(x, y, z, b, m=None): calls.append(('mc_edit_set_notify', x, y, z, b)); m is None or calls.append(('mc_edit_set_metadata', x, y, z, m))
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', float(yaw), float(pitch)))
def hold(item, damage=0, count=1): calls.append(('mc_items_need_icon', item, damage)); calls.append(lambda: g.uc.mem_write(g.gaddr('mc_inventory_slots') + 20 * g.rd('mc_inventory_selected'), struct.pack('<3i', item, count, damage)))
def button(down): st['use'] = down
SIZE = 492; NAMES = {50: 'creeper', 51: 'skeleton', 52: 'spider', 54: 'zombie', 90: 'pig', 91: 'sheep', 92: 'cow', 93: 'chicken'}  # sizeof(struct MCAnimal)
FIELD = {'id': (4, 'i'), 'health': (156, 'i'), 'fire': (160, 'i'), 'yaw': (176, 'f'), 'prev_yaw': (184, 'f'), 'pitch': (188, 'f'), 'prev_pitch': (192, 'f'), 'body': (196, 'f'), 'prev_body': (200, 'f'),
         'limb': (204, 'f'), 'old_limb': (208, 'f'), 'phase': (212, 'f'), 'wing': (240, 'f'), 'old_wing': (244, 'f'), 'spread': (248, 'f'), 'old_spread': (252, 'f'), 'serial': (260, 'i'), 'target': (268, 'i'), 'growing': (276, 'i'),
         'love': (280, 'i'), 'egg': (284, 'i'), 'hurt': (294, 'h'), 'death': (296, 'h'), 'saddle': (316, 'B'), 'sheared': (317, 'B'), 'color': (318, 'B'), 'way': (320, 'h'), 'fuse': (456, 'h'), 'old_fuse': (458, 'h'), 'charged': (461, 'B'), 'mount': (464, 'i'), 'rider': (468, 'i'), 'climbs': (488, 'i')}
def at(i): return g.gaddr('mc_animals') + i * SIZE
def get(i, name): o, f = FIELD[name]; return struct.unpack('<' + f, bytes(g.uc.mem_read(at(i) + o, struct.calcsize(f))))[0]
def let(i, **v):
    for name, x in v.items(): o, f = FIELD[name]; g.uc.mem_write(at(i) + o, struct.pack('<' + f, x))
def where(i): return struct.unpack('<3d', bytes(g.uc.mem_read(at(i) + 24, 24)))
def count(): return g.rd('mc_animal_count')
def turn(i, yaw, **v): let(i, yaw=yaw, prev_yaw=yaw, body=yaw, prev_body=yaw, **v)
def animal(kind, x, y, z, yaw=0.0): calls.append(('mc_animal_put', kind, x, y, z, struct.unpack('<i', struct.pack('<f', yaw))[0]))
def snap(name): pictures.append((name, g.presents + 1))
def held(): return struct.unpack('<3i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots') + 20 * g.rd('mc_inventory_selected'), 12)))
def check(ok, what): print('PASS' if ok else 'FAIL', what); st['bad'] = st.get('bad', 0) + (not ok)
def record(i): return [NAMES[get(i, 'id')], [round(v, 6) for v in where(i)], get(i, 'health'), round(get(i, 'yaw'), 3), get(i, 'growing'), get(i, 'love'), get(i, 'saddle'), get(i, 'sheared') + 2 * get(i, 'charged'), get(i, 'color')]
def herd(): return sorted(record(i) for i in range(count()) if math.dist(where(i), eye()) < 20)  # and not what appears far off meanwhile
def chunks(d):
    import zlib
    for i in range(1024):
        o = struct.unpack('>I', d[i * 4:i * 4 + 4])[0]
        if o: o = (o >> 8) * 4096; n = struct.unpack('>I', d[o:o + 4])[0]; yield zlib.decompress(d[o + 5:o + 4 + n])
def game():
    """Yields game ticks."""
    ex, ey, ez = eye(); st['log'] = 0; yield 3
    if a.part == 'load':
        was = json.loads((root / 'animals.json').read_text()); now = json.loads(json.dumps(herd())); calls.append(lambda: 0)
        # they may have walked for the few ticks since: what is kept must be equal, the place near
        key = lambda r: [r[0]] + r[2:3] + [r[6], r[7], r[8]]
        check(sorted(map(key, was)) == sorted(map(key, now)), f'{len(was)} saved, {len(now)} loaded'); print(was); print(now); return
    best = None
    for yaw in range(0, 360, 15):
        cx, cz = int(ex - math.sin(math.radians(yaw)) * 5 // 1), int(ez + math.cos(math.radians(yaw)) * 5 // 1)
        h = [ground(cx + i, cz + k) for i in range(-3, 4) for k in range(-3, 4) if block(cx + i, 60, cz + k) is not None]
        if len(h) == 49 and (best is None or max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3 < best[0]): best = (max(h) - min(h) + abs(h[24] + 1 - ey + 1.62) * .3, yaw, cx, h[24], cz)
    _, yaw, cx, cy, cz = best; cy = round(ey - 1.62) - 1; yaw = round(yaw / 90) % 4 * 90; dx, dz = [(0, 1), (-1, 0), (0, -1), (1, 0)][yaw // 90]; bx, bz = int(ex // 1), int(ez // 1); fence = 85
    def spot(f, s): return bx + dx * f - dz * s, bz + dz * f + dx * s  # f blocks ahead, s to the right
    wide = 5
    for f in range(-1, 10):
        for s in range(-wide, wide + 1):
            x, z = spot(f, s)
            if block(x, cy, z) != 2: put(x, cy, z, 2)
            for y in range(cy + 1, cy + 6):
                if block(x, y, z): put(x, y, z, 0)
        if f % 3 == 2: yield 1
    look(yaw, 14); hold(0, 0, 0); yield 30; print('place', bx, cy, bz, 'eye', eye(), 'yaw', yaw)
    facing = (yaw + 180) % 360; calls.append(('mc_animal_reset',)); yield 1
    if a.part in ('kinds', 'coats', 'harm'):
        kinds = {'kinds': (90, 91, 92, 93) * 2, 'coats': (91, 91, 91, 91, 91, 90, 90, 93), 'harm': (90, 91, 92, 93) * 2}[a.part]
        for i, k in enumerate(kinds):
            x, z = spot(4 if i < 4 else (3 if a.part == 'kinds' else 6), (i % 4) * 2 - 3); animal(k, x, cy + 1, z, facing)
        yield 2; n = count(); check(n == len(kinds), f'{n} animals')
        def dress():
            for i in range(count()):
                if a.part == 'kinds' and i >= 4: let(i, growing=-24000)
                if a.part == 'coats':
                    if i in (0, 5): let(i, sheared=1)
                    if i < 5: let(i, color=(0, 0, 14, 11, 4)[i])
                    if i == 5: let(i, saddle=1)
                    if i == 6: let(i, saddle=1, growing=-24000)
                    if i == 7: let(i, wing=1.2, old_wing=1.2, spread=1.0, old_spread=1.0)
        for name, off in (('front', 0), ('quarter', 40), ('side', 90), ('back', 180)):
            calls.append(lambda off=off: [dress()] + [turn(i, facing + off + (i % 3) * 7, limb=.7, old_limb=.7, phase=i * 1.1) for i in range(count())])
            if a.part == 'harm': calls.append(lambda: [let(i, hurt=8) for i in range(4)] + [let(i, health=0, death=9) for i in range(4, 6)] + [let(i, fire=100) for i in (0, 6, 7)])
            yield 1; snap(name); yield 2
            if a.part == 'harm': break
        if a.part == 'harm': print('states', [(NAMES[get(i, 'id')], get(i, 'health'), get(i, 'hurt'), get(i, 'death'), get(i, 'fire')) for i in range(count())]); yield 12; snap('later'); print('left', count())
    elif a.part == 'ride':
        x, z = spot(2, 0); animal(90, x, cy + 1, z, facing + 90); yield 2; let(0, saddle=1); yield 1
        for tries in range(20):
            aim(0); yield 1
            if g.rd('mc_animal_aim'): break
        button(1); yield 1; button(0); yield 2; check(g.rd('mc_animal_ride') == get(0, 'serial'), 'on the pig'); print('eye', eye(), 'pig', where(0))
        for mode in (0, 1, 2): g.wr('mc_third_mode', mode); yield 14; snap(f'ride{mode}')
        yield 40; far = max(abs(eye()[k] - where(0)[k]) for k in (0, 2)); check(far < 1, f'still on it after a while, {far:.2f} apart'); g.wr('mc_third_mode', 0)
        aim(0); button(1); yield 1; button(0); yield 2; print('ride now', g.rd('mc_animal_ride'))
    elif a.part == 'clicks':
        def click(i, item, damage=0, n=1, many=1):
            hold(item, damage, n)
            for t in range(30):
                near(i, t); yield 1
                if g.rd('mc_animal_aim') == get(i, 'serial'): break
            for t in range(many): button(1); yield 1; button(0); yield 4
        def near(i, t):
            """The player beside it, looking at it."""
            if t > 5 and math.dist(where(i), eye()) > 3.2:
                x, y, z = where(i); vals = g.gaddr('mc_fp_values'); x += 1.6
                for slot, v in ((0, x), (6, x - .3), (9, x + .3), (1, y + 1.62), (7, y), (10, y + 1.8), (2, z), (8, z - .3), (11, z + .3)): g.uc.mem_write(vals + slot * 8, struct.pack('<d', v))
            aim(i)
        for k, (f, s) in ((92, (2, 0)), (92, (3, 1)), (91, (2, -2))): x, z = spot(f, s); animal(k, x, cy + 1, z, facing)
        yield 3; yield from click(0, 325); check(held()[0] == 335, f'milk: holds {held()}')
        yield from click(2, 359); check(get(2, 'sheared') == 1, f'shorn, holds {held()}'); print('items', g.rd('mc_item_count') if 'mc_item_count' in g.globals else '?')
        yield from click(0, 296, 0, 5); yield from click(1, 296, 0, 5); check(get(0, 'love') > 0 and get(1, 'love') > 0, f"in love {get(0, 'love')} {get(1, 'love')}, holds {held()}"); hold(0, 0, 0); yield 6; look(yaw, 20); yield 2; snap('hearts')
        for t in range(40):
            yield 5
            if count() > 3: break
        check(count() == 4 and get(3, 'growing') < 0, f'{count()} animals, the last {record(count() - 1)}'); yield 10; aim(3) if count() > 3 else 0; yield 2; snap('calf')
        hold(276); yield 2; was = get(2, 'health')
        for t in range(30):
            aim(2); yield 1
            if g.rd('mc_animal_aim') == get(2, 'serial'): break
        g.wr('mc_edit_attack_presses', 1); yield 1; snap('blow'); yield 3; print('sheep', was, '->', get(2, 'health') if count() > 2 else None)
    elif a.part == 'danger':
        for k, (f, s) in ((92, (3, 4)), (90, (8, -3)), (91, (1, 5))): x, z = spot(f, s); animal(k, x, cy + 1, z, facing)
        yield 2; look(yaw, 10)
        pig = [i for i in range(count()) if get(i, 'id') == 90][0]; x, y, z = (int(v // 1) for v in where(pig)); calls.append(('mc_tnt_prime', x + 1, y, z, 15))
        yield 6; snap('fuse'); yield 14; left = [NAMES[get(i, 'id')] for i in range(count()) if get(i, 'health') > 0]; check('pig' not in left, f'TNT: left {left}'); yield 25
        hold(261); yield 3; was = [10]
        for t in range(3): aim([i for i in range(count()) if get(i, 'id') == 92][0]) if any(get(i, 'id') == 92 and get(i, 'health') > 0 for i in range(count())) else None; calls.append(('mc_bow_release', 20)); yield 8
        cow = [get(i, 'health') for i in range(count()) if get(i, 'id') == 92]; check(not cow or cow[0] < was[0], f'arrows: the cow has {cow} of {was[0]}'); snap('arrows')
        if 'sheep' in left:
            i = [i for i in range(count()) if get(i, 'id') == 91][0]; n = get(i, 'health'); x, y, z = (int(v // 1) for v in where(i)); calls.append(('mc_bolt_new', x, y, z, 1)); yield 3; snap('bolt'); yield 4
            i = [i for i in range(count()) if get(i, 'id') == 91]; check(not i or get(i[0], 'health') < n and get(i[0], 'fire') > 0, f"lightning: the sheep has {get(i[0], 'health') if i else 0} of {n}, burns {get(i[0], 'fire') if i else ''}")
        items = g.rd('mc_item_count') if 'mc_item_count' in g.globals else 0; print('items', items); yield 5
    elif a.part == 'wild':
        def stand():
            bad = 0
            for i in range(count()):
                x, y, z = where(i); under = [block(int((x + dx) // 1), int(y - .01) , int((z + dz) // 1)) for dx in (-.44, .44) for dz in (-.44, .44)]
                if get(i, 'growing') == 0 and not any(under): bad += 1
            return bad
        for t in range(12): g.set_time(400 * (15 + t) - 1); yield 3
        n = count(); near = [i for i in range(n) if math.dist(where(i), eye()) < 20]; print('spawned', collections.Counter(NAMES[get(i, 'id')] for i in range(n)), 'nearest', min((round(math.dist(where(i), eye())) for i in range(n)), default=None)); yield 30; check(stand() <= 1, f'{stand()} of {count()} in the air')
        was = count(); vals = g.gaddr('mc_fp_values'); x0 = eye()[0]; look(0, -90)
        for t in range(70):
            x = eye()[0] + 2.5
            for slot, v in ((0, x), (6, x - .3), (9, x + .3), (1, 110.0), (7, 108.38), (10, 110.18), (4, 0.0)): g.uc.mem_write(vals + slot * 8, struct.pack('<d', v))
            yield 1
            if t % 10 == 9: print('flown', round(eye()[0] - x0), 'animals', count(), 'spawners', [struct.unpack('<6i', bytes(g.uc.mem_read(g.gaddr('mc_spawners') + 32 * i, 24))) for i in range(32) if u32(g.gaddr('mc_spawners') + 32 * i)])
        yield 20; print('on new land', collections.Counter(NAMES[get(i, 'id')] for i in range(count())), sum(get(i, 'color') > 0 for i in range(count())), 'colored'); check(count() > 0 and stand() <= 1, f'{stand()} of {count()} in the air')
    elif a.part == 'far':
        # Cows in a row away from the eyes: only those on the drawn land are drawn and move.
        vals = g.gaddr('mc_fp_values'); drawn = set(); off = []
        def inside(i): x, y, z = where(i); return g.rd('mc_window_x0') <= int(x // 16) <= g.rd('mc_window_x1') and g.rd('mc_window_z0') <= int(z // 16) <= g.rd('mc_window_z1')
        def draws(u, address, size, d):
            i = (u.reg_read(UC_ARM_REG_R0) - g.gaddr('mc_animals')) // SIZE; drawn.add(round(math.dist(where(i), eye()))); inside(i) or off.append(where(i))
        up = cy + 14; x0, _, z0 = eye()
        def hover():
            for slot, v in ((1, up + 1.62), (7, up), (10, up + 1.8), (4, 0.0)): g.uc.mem_write(vals + slot * 8, struct.pack('<d', v))
        hover(); look(yaw, 8); yield 1
        for i in range(10): x, z = spot(6 + i * 6, i % 3 * 2 - 2); animal(92, x, up - 2, z, yaw + 90.0)
        hover(); yield 1; g.uc.hook_add(UC_HOOK_CODE, draws, begin=start['mc_animal_draw_one'], end=start['mc_animal_draw_one']); hover(); snap('far'); yield 1; hover(); yield 1
        print('put', [(round(math.dist(where(i), eye())), inside(i)) for i in range(count())]); print('drawn at', sorted(drawn))
        was = [where(i) for i in range(count())]; kept = [inside(i) for i in range(count())]; hover(); yield 4
        check(not off, f'{len(off)} drawn off the land that is drawn'); check(any(kept) and not all(kept), f'{sum(kept)} of {len(kept)} on it')
        check(all((where(i) != was[i]) == kept[i] for i in range(min(count(), len(was)))), 'only those move')
    elif a.part == 'monsters':
        g.set_time(18000)
        for i, k in enumerate((54, 50, 54, 50, 54, 50, 50, 50)):
            x, z = spot(4 if i < 4 else 6, (i % 4) * 2 - 3); animal(k, x, cy + 1, z, facing)
        yield 2; n = count(); check(n == 8, f'{n} monsters'); g.set_time(6000)
        for name, off in (('front', 0), ('quarter', 40), ('side', 90), ('back', 180), ('states', 20), ('later', 20)):
            def pose(off=off, name=name):
                for i in range(count()): turn(i, facing + off + (i % 3) * 7, limb=.7, old_limb=.7, phase=i * 1.1)
                if name in ('states', 'later'):
                    for i, f in ((1, 9), (3, 15), (5, 21), (6, 27)): let(i, fuse=f, old_fuse=f - 1)
                    let(7, charged=1); let(0, hurt=8); let(2, fire=100); let(4, health=0, death=9)
            calls.append(pose); yield 1; snap(name); yield 2
    elif a.part == 'bones':
        g.set_time(18000)
        for i, k in enumerate((51, 52, 51, 52)): x, z = spot(4 + i // 2 * 2, i % 2 * 4 - 2); animal(k, x, cy + 1, z, facing)
        yield 2; mine = [i for i in range(count()) if math.dist(where(i), eye()) < 12]; check(len(mine) == 4, f'{len(mine)} monsters'); calls.append(('mc_monster_jockey', at(mine[3]))); yield 2; j = [i for i in range(count()) if get(i, 'mount') == get(mine[3], 'serial')]; check(j and where(j[0])[1] > where(mine[3])[1] + .1, f'one rides: {where(mine[3])} {[where(i) for i in j]}'); mine += j; g.set_time(6000)
        for name, off in (('front', 0), ('quarter', 40), ('side', 90), ('back', 180), ('dark', 20), ('states', 20)):
            def pose(off=off, name=name):
                for n, i in enumerate(mine): turn(i, facing + off + (n % 3) * 7, limb=.7, old_limb=.7, phase=n * 1.1)
                if name == 'dark': g.set_time(18000)
                if name == 'states': g.set_time(6000); let(mine[0], hurt=8); let(mine[1], health=0, death=9); let(mine[2], fire=100)
            calls.append(pose); yield 1; snap(name); yield 2
    elif a.part == 'shoot':
        def hp(): return g.rd('mc_inventory_health')
        g.set_time(18000); g.wr('mc_inventory_health', 20); look(yaw, 6); x, z = spot(7, 1); animal(51, x, cy + 1, z, facing); was = hp(); yield 2; most = 0
        for t in range(400):
            yield 1; aim(0); most = max(most, g.rd('mc_arrow_count'))
            if g.rd('mc_arrow_count') == 1 and 'flies' not in [p[0] for p in pictures]: snap('flies')
            if hp() < was: break
        check(most > 0 and hp() < was, f'a skeleton: {most} arrows, health {was} -> {hp()} after {t} ticks, {math.dist(where(0), eye()):.1f} away'); snap('hit'); yield 3
    elif a.part == 'leap':
        def hp(): return g.rd('mc_inventory_health')
        g.set_time(18000); g.wr('mc_inventory_health', 20); look(yaw, 6); x, z = spot(7, 1); animal(52, x, cy + 1, z, facing); was = hp(); yield 2; top = 0
        for t in range(400):
            yield 1; aim(0); top = max(top, where(0)[1] - cy - 1)
            if t == 12: snap('comes')
            if hp() < was: break
        check(hp() < was, f'a spider: health {was} -> {hp()} after {t} ticks, as high as {top:.2f}, {math.dist(where(0), eye()):.1f} away'); snap('bite'); yield 3
    elif a.part == 'cage':
        g.set_time(18000); x, z = spot(5, 0); put(x, cy + 1, z, 52); yield 1; calls.append(('mc_spawner_new', 51, x, cy + 1, z, 60)); g.set_time(6000); yield 3; look(yaw, 12); snap('cage')
        cages = lambda: [struct.unpack('<6i2f', bytes(g.uc.mem_read(g.gaddr('mc_spawners') + 32 * i, 32))) for i in range(32)]; cage = lambda: next((c for c in cages() if c[0] and c[2:5] == (x, cy + 1, z)), (0,) * 8); print('all', [c for c in cages() if c[0]]); print('cage', cage()); yield 30; snap('turned'); yield 1; g.set_time(18000); check(cage()[7] != cage()[6] or cage()[6] > 0, f'turns: {cage()}')
        for t in range(60):
            yield 5
            if any(get(i, 'id') == 51 and math.dist(where(i), (x, cy + 1, z)) < 7 for i in range(count())): break
        made = [i for i in range(count()) if get(i, 'id') == 51 and math.dist(where(i), (x, cy + 1, z)) < 7]
        check(made and cage()[5] > 150, f'{len(made)} made after {t * 5 + 33} ticks, again in {cage()[5]}'); snap('made'); yield 2; calls.append(('mc_save_world', 1)); yield 3
        raw = b''.join(p.read_bytes() for p in (saves / 'New World/region').glob('*.mcr')); import zlib
        found = [d for p in (saves / 'New World/region').glob('*.mcr') for d in chunks(p.read_bytes()) if b'MobSpawner' in d and b'Skeleton' in d]
        check(found and b'EntityId' in found[0] and b'Delay' in found[0], f'saved in {len(found)} chunks'); put(x, cy + 1, z, 0); yield 2; check(cage()[0] == 0, 'gone with its block')
    elif a.part == 'hunt':
        def hp(): return g.rd('mc_inventory_health')
        g.set_time(18000); g.wr('mc_inventory_health', 20); look(yaw, 6); x, z = spot(7, 1); animal(54, x, cy + 1, z, facing); was = hp(); yield 2
        for t in range(24):
            yield 5; aim(0)
            if t == 5: snap('comes')
            if hp() < was: break
        check(hp() < was, f'a zombie: health {was} -> {hp()} after {t * 5} ticks, {math.dist(where(0), eye()):.1f} away'); snap('blow'); yield 3
    elif a.part == 'bang':
        def hp(): return g.rd('mc_inventory_health')
        g.set_time(18000); g.wr('mc_inventory_health', 90); look(yaw, 6); x, z = spot(5, 0); animal(50, x, cy + 1, z, facing); yield 2; was = hp(); most = 0; st['log'] = 1; rows.clear(); mine = min((math.dist(where(i), eye()), get(i, 'serial')) for i in range(count()))[1]
        def left(): return [i for i in range(count()) if get(i, 'serial') == mine]
        for t in range(200):
            yield 1
            if not left(): break
            aim(left()[0]); f = get(left()[0], 'fuse'); most = max(most, f)
            if f == 20: snap('swells')
        snap('bang'); check(not left() and hp() < was, f'a creeper: fuse {most}, health {was} -> {hp()} after {t} ticks; a hole of {sum(block(bx + i, y, bz + k) == 0 for i in range(-8, 9) for k in range(-8, 9) for y in range(cy - 4, cy + 1))} blocks'); yield 12; snap('hole'); print('dead', g.uc.mem_read(g.gaddr('mc_survival'), 4).hex())
    elif a.part == 'night':
        seen = collections.Counter(); most = 0; near = 999; known = set()
        for t in range(30):
            g.set_time(18000); calls.extend([('mc_animal_spawn', 1)] * 20); yield 1
            if t % 10 == 9: calls.append(('mc_animal_reset',)); yield 1
            for i in range(count()):
                if get(i, 'serial') not in known: known.add(get(i, 'serial')); seen[NAMES[get(i, 'id')]] += 1; near = min(near, math.dist(where(i), eye())) if get(i, 'id') < 90 else near
            most = max(most, sum(get(i, 'id') < 90 for i in range(count())))
        check(all(seen[k] for k in ('zombie', 'creeper', 'skeleton', 'spider')), f'appeared in 3 times 200 searches: {dict(seen)}, at most {most} at once, first seen {near:.0f} away or more'); check(most <= 8, 'no more than the share of the land')
        print('heights', sorted(round(where(i)[1]) for i in range(count())))
    elif a.part == 'sun':
        g.set_time(18000)
        for x, z in (spot(5, -2), spot(5, 2)): animal(54, x, cy + 1, z, facing)
        yield 2; g.set_time(6000); mine = [s for d, s in sorted((math.dist(where(i), eye()), get(i, 'serial')) for i in range(count()) if get(i, 'id') == 54)[:2]]; burnt = 0
        for t in range(40):
            yield 4; burnt = max(burnt, sum(get(i, 'fire') > 0 for i in range(count()) if get(i, 'serial') in mine))
            if burnt: break
        yield 3; snap('sun')
        check(burnt > 0, f'{burnt} of 2 burn in the sun')
        g.set_time(18000); near = lambda: sum(get(i, 'id') < 90 and math.dist(where(i), eye()) < 28 for i in range(count()))  # those at the edge of the land stand still
        for x, z in (spot(5, -2), spot(5, 2)): animal(54, x, cy + 1, z, facing)
        yield 2; was = near()
        calls.extend([('mc_options_cycle', 11)] * 2); yield 6; check(was > 1 and not near(), f'Peaceful: {was} -> {near()}')
    elif a.part == 'crowd':
        st['log'] = 1; yield 25; print('without animals', f"{sorted(r[0] / 1000 for r in rows)[len(rows) // 2]:.1f} ms, {sum(r[4] for r in rows) / len(rows) / 1024:.1f} KB"); rows.clear(); profs.clear()
        for i in range(a.animals): x, z = spot(2 + i % 7, (i * 3) % 9 - 4); animal(54 if i < a.monsters else (90, 91, 92, 93)[i % 4], x, cy + 1, z, i * 77.0)
        if a.away: look(yaw, -89)
        yield 40 if a.away else 3; rows.clear(); profs.clear(); yield 60; snap('crowd'); print(f'{sum(r[1] for r in rows) / max(len(rows), 1):.2f} ticks a frame'); print('animals', count(), 'on their way', sum(get(i, 'way') > 0 for i in range(count()))); yield 2
    elif a.part == 'save':
        g.set_time(18000)
        for i in range(12): x, z = spot(1 + i // 4 * 2, (i % 4) * 2 - 3); animal((50, 52)[i % 2] if i > 9 else 90 + i % 4, x, cy + 1, z, i * 30.0)
        yield 2; let(10, charged=1); let(0, saddle=1); let(1, sheared=1, color=5); let(5, color=14); let(2, growing=-24000); let(3, health=2); let(6, growing=3000); yield 4
        calls.append(('mc_save_world', 1)); yield 1; (root / 'animals.json').write_text(json.dumps(herd())); print('saved', count()); yield 2
def aim(i):
    (ex, ey, ez), (x, y, z) = eye(), where(i); h = {90: .5, 91: .8, 92: .8, 93: .4, 50: 1.4, 54: 1.4, 51: 1.4, 52: .4}[get(i, 'id')]
    if get(i, 'growing') < 0: h *= .5
    look(-math.degrees(math.atan2(x - ex, z - ez)), -math.degrees(math.atan2(y + h - ey, math.hypot(x - ex, z - ez))))
def menus():
    while g.presents < 2: yield .2
    for x, y in ((160, 118), (160, 50), (160, 50)):
        g.wr('mc_menu_pointer_x', x); g.wr('mc_menu_pointer_y', y); g.keys.extend([(ENTER, 1), (ENTER, 2)]); yield .8 if y == 118 else .1
flow = {'menu': menus(), 'game': None}; rows = []; profs = []
def on_tick(_):
    t = g.now_us() / 1e6
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > a.limit: print('TIME LIMIT'); st['bad'] = 1; g.uc.emu_stop(); return
    if flow['menu'] and t > st['at']:
        try: st['at'] = t + next(flow['menu'])
        except StopIteration: flow['menu'] = None; st['at'] = 0; st['frames'] = 0
def on_frame(_):
    if flow['menu'] or 'frames' not in st or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3 or g.rd('mc_stream_status'): return
    if st.get('log'):
        rows.append((g.now_us() - st['last'], ticks() - st['ticks'], g.rd('mc_part_count') if 'mc_part_count' in g.globals else 0, 0, g.frames[-1].get('heap_bytes', 0)))
        if a.prof: profs.append(dict(g.prof)); g.prof = collections.Counter()
    elif a.prof: g.prof = collections.Counter()
    st['last'] = g.now_us(); st['ticks'] = ticks()
    if flow['game'] is None: flow['game'] = game(); st['wait'] = 0; g.late_hooks = [inject]; g.flush_req = True; g.raw_stop(); return
    if ticks() < st['wait']: return
    try: st['wait'] = ticks() + next(flow['game'])
    except StopIteration: g.uc.emu_stop()
g.run(on_frame, on_tick)
if a.trace: (Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
v = sorted(r[0] / 1000 for r in rows); n = len(v)
if v and v[-1] > 3 * v[n // 2]: print('frames, ms:', ' '.join(f'{r[0] / 1000:.0f}/{r[1]}' for r in rows))
if v: print(f'{a.part}: {n} frames, median {v[n // 2]:.1f} ms, slowest {v[-1]:.1f}; {sum(r[4] for r in rows) / n / 1024:.1f} KB sent a frame')
if a.prof:
    worst = max(range(len(profs)), key=lambda i: rows[i][0])
    for name, some in (('a frame', profs), ('the slowest', profs[worst:worst + 1])):
        by = collections.Counter()
        for q in some:
            for at, k in q.items(): by[g.func_of(at)] += k * (a.cpi_fast if g.fast_text <= at < g.fast_text + 0x40000 else a.cpi_text) / 375000 / len(some)
        print(name + ': ' + ', '.join(f'{k} {x:.2f}' for k, x in by.most_common(90 if some is profs else 30)))
print('RESULT', 'FAIL' if st.get('bad') else 'PASS')
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_tint_error', 'mc_render_list_error', 'mc_save_errors')}, f'{time.time() - wall:.0f} s')
