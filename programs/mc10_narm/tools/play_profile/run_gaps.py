"""Deleting and renaming worlds, item names, the compass and the clock, falling sand, lily
pads and cauldrons in the real MC10 image (Unicorn), through the game's input.

    python run_gaps.py game.narm game.map --root W --part delete|rename|items|hardcore [--trace DIR]

items compares the compass and clock pictures with TextureCompassFX and
TextureWatchFX of the local 1.0 classes, fed with the same ticks.
"""
import argparse, gzip, hashlib, math, os, shutil, struct, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game
from unicorn import UC_HOOK_CODE
FW = Path(__file__).resolve().parents[2]
ENTER, ESC, E = 0x28, 0x29, 0x08
p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True); p.add_argument('--trace')
p.add_argument('--part', choices=('delete', 'rename', 'items', 'hardcore'), required=True)
p.add_argument('--minecraft', type=Path, default=Path(os.environ.get('APPDATA', '')) / '.minecraft/versions/1.0')
a = p.parse_args(); a.watch = ''; a.walk = 0; a.cpi_text = 3.0; a.cpi_fast = 1.3
root = Path(a.root); saves = root / 'MC10/saves'; failures = []; pictures = []; wall = time.time()
if root.exists(): shutil.rmtree(root)
(root / 'MC10').mkdir(parents=True); shutil.copy(a.image, root / 'MC10/mc10_narm.narm'); shutil.copytree(FW / 'MC10/saves/New World', saves / 'New World')
def edit(world, **values):
    for f in world.glob('level.dat*'):
        d = gzip.open(f).read()
        for key, (tag, raw) in values.items():
            at = d.index(tag + struct.pack('>H', len(key)) + key.encode()) + 3 + len(key); d = d[:at] + raw + d[at + len(raw):]
        f.write_bytes(gzip.compress(d))
edit(saves / 'New World', GameType=(b'\x03', struct.pack('>i', 1 if a.part == 'items' else 0)))
if a.part == 'hardcore': edit(saves / 'New World', hardcore=(b'\x01', b'\x01'))
if a.part != 'items':
    shutil.copytree(saves / 'New World', saves / 'Other')
    for i in range(3): (saves / f'New World/DIM-1/region/deep{i}').mkdir(parents=True); (saves / f'New World/DIM-1/region/deep{i}/x.dat').write_bytes(b'x' * 100)
def tree(d): return {str(f.relative_to(d)): hashlib.sha256(f.read_bytes()).hexdigest() for f in sorted(d.rglob('*')) if f.is_file()}
g = Game(a); st = {'wait': 0, 'at': 0.0}
if a.trace: g.trace = bytearray(); Path(a.trace).mkdir(parents=True, exist_ok=True)
def check(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failures.append(what)
def pointer(x, y): g.wr('mc_menu_pointer_x', x); g.wr('mc_menu_pointer_y', y)
def click(x, y, times=1): pointer(x, y); g.keys.extend([(ENTER, 1), (ENTER, 2)] * times)
def picture(name): pictures.append((name, g.presents))
def look(yaw, pitch): g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<ff', yaw, pitch))
def ticks(): return g.rd('mc_world_clock_ticks')
def stack(i, item, count=1, damage=0, tag=0, size=0): g.uc.mem_write(g.gaddr('mc_inventory_slots') + i * 20, struct.pack('<5i', item, count, damage, tag, size))
def held(): return struct.unpack('<3i', bytes(g.uc.mem_read(g.gaddr('mc_inventory_slots'), 12)))
def u32(at): return struct.unpack('<I', bytes(g.uc.mem_read(at, 4)))[0]
def block(x, y, z):
    for i in range(32):
        b = g.gaddr('mc_runtime_chunks') + i * 116
        if u32(b + 92) == 1 and struct.unpack('<ii', bytes(g.uc.mem_read(b + 20, 8))) == (x >> 4, z >> 4):
            at = (x & 15) << 11 | (z & 15) << 7 | y; m = g.uc.mem_read(u32(u32(b + 4)) + (at >> 1), 1)[0]
            return g.uc.mem_read(u32(b) + at, 1)[0], m >> 4 if at & 1 else m & 15
def hit(): return [g.rd('mc_edit_hit_' + n) for n in ('valid', 'x', 'y', 'z', 'side')]
def use(): g.wr('mc_edit_use_presses', 1)
def tooltip(): return bytes(g.uc.mem_read(g.gaddr('mc_tooltip_text'), 64)).split(b'\0')[0].decode()

def menus():
    """Yields seconds while no world runs."""
    while g.presents < 2: yield .2
    click(160, 118); yield .8
    if a.part == 'items': click(160, 50, 2); return
    names = [bytes(g.uc.mem_read(g.gaddr('mc_world_list') + i * WORLD, 64)).split(b'\0')[0].decode() for i in range(g.rd('mc_world_count'))]
    check(sorted(names) == ['New World', 'Other'], f'two worlds: {names}')
    row = 50 + 36 * names.index('New World')
    if a.part == 'hardcore': click(160, row, 2); return
    others = tree(saves / 'Other'); mine = tree(saves / 'New World')
    if a.part == 'rename':
        f = saves / 'New World/level.dat'; before = gzip.open(f).read(); at = before.index(b'\x08\0\x09LevelName') + 12; size = struct.unpack_from('>H', before, at)[0]
        def erase(n): g.keys.extend([(0x2a, 1), (0x2a, 2)] * n)
        def write(text): g.keys.extend([(0, 1, ord(k)) for k in text])
        click(160, row); yield .5; click(41, 222); yield .6; picture('rename')
        write('x'); yield .3; click(160, 202); yield .6; check(tree(saves / 'New World') == mine and g.rd('mc_world_count') == 2, 'Cancel keeps the name')
        click(160, row); yield .5; click(41, 222); yield .5; erase(40); yield .3; click(160, 178); yield .4; check(tree(saves / 'New World') == mine, 'an empty name cannot be taken'); picture('empty')
        click(160, 70); yield .4  # a click elsewhere took the field's focus
        write('  My 2nd World! ' + 'w' * 40); yield .4; picture('typed'); erase(16); yield .3; click(160, 178); yield 3; picture('list')
        after = gzip.open(f).read(); want = b'My 2nd World!'
        check(after == before[:at] + struct.pack('>H', len(want)) + want + before[at + 2 + size:], f'only the name in level.dat changed: {after[at:at + 20]}')
        now = tree(saves / 'New World'); check({k: v for k, v in now.items() if not k.startswith('level.dat')} == {k: v for k, v in mine.items() if not k.startswith('level.dat')}, 'the other files are as before')
        check(set(now) <= set(mine) | {'level.dat_old'} and tree(saves / 'Other') == others, 'no file is left over, the other world is untouched')
        names = [bytes(g.uc.mem_read(g.gaddr('mc_world_list') + i * WORLD + 64, 80)).split(b'\0')[0].decode() for i in range(g.rd('mc_world_count'))]
        check('My 2nd World!' in names and len(names) == 2, f'the list shows it: {names}'); g.uc.emu_stop(); return
    click(160, row); yield .5; click(121, 222); yield .6; picture('question')
    click(240, 146); yield .6; check(tree(saves / 'New World') == mine and g.rd('mc_world_count') == 2, 'Cancel keeps the world')
    click(160, row); yield .5; click(121, 222); yield .5; g.keys.extend([(ESC, 1), (ESC, 2)]); yield .5
    check(tree(saves / 'New World') == mine, 'Escape keeps the world')
    click(121, 222); yield .5; click(80, 146); yield 1.5; picture('after')
    check(not (saves / 'New World').exists(), 'Delete removes the folder with all it holds')
    check(tree(saves / 'Other') == others and g.rd('mc_world_count') == 1, 'the other world is untouched and still listed')
    g.uc.emu_stop()
WORLD = 64 + 80 + 21 * 4  # sizeof(struct MCWorldInfo)


def nbt(entries):
    out = b'\x0a\0\0' + b'\x09\0\x04ench\x0a' + struct.pack('>i', len(entries))
    for i, l in entries: out += b'\x02\0\x02id' + struct.pack('>h', i) + b'\x02\0\x03lvl' + struct.pack('>h', l) + b'\0'
    return out + b'\0'
log, seen = [], []
def record():
    at = dict((n, x) for x, n in g.funcs)['mc_dial_tick']
    def tick(u, x, z, d):
        info = u32(g.gaddr('mc_runtime_world') + INFO); v = g.uc.mem_read(info, 200)
        spawn = struct.unpack_from('<3i', v, 144 + 16); t = struct.unpack_from('<q', v, 144 + 28)[0]; f = bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24))
        if not log: st['start'] = struct.unpack('<4f', bytes(g.uc.mem_read(g.gaddr('mc_dial_angle'), 8) + g.uc.mem_read(g.gaddr('mc_dial_speed'), 8)))
        log.append((struct.unpack('<f', bytes(g.uc.mem_read(g.gaddr('mc_player') + 24, 4)))[0], *struct.unpack_from('<d', f), *struct.unpack_from('<d', f, 16), spawn[0], spawn[2], t))
    g.uc.hook_add(UC_HOOK_CODE, tick, begin=at, end=at)
INFO = 0
def dials():
    made = struct.unpack('<2i', bytes(g.uc.mem_read(g.gaddr('mc_dial_made'), 8)))
    if made == (1, 1): seen.append((len(log), bytes(g.uc.mem_read(g.gaddr('mc_dial_pixels'), 1024)), bytes(g.uc.mem_read(g.gaddr('mc_dial_masks'), 64))))

def items():
    """Yields game ticks."""
    tag = nbt([(16, 5), (19, 2)]); at = 16000; g.uc.mem_write(g.gaddr('mc_inventory_tags') + at, tag)
    for i, s in enumerate([(345,), (347,), (276, 1, 0, at, len(tag)), (2256,), (322,), (111, 5), (380,), (12, 9), (326,)]): stack(i, *s)
    yield 4
    for i, yaw in enumerate((0, 90, 200, 300)): look(float(yaw), 10.0); yield 7; dials(); yield 9; dials()
    picture('hotbar')
    g.keys.extend([(E, 1), (E, 2)]); yield 6
    for i, want in enumerate(('Compass', 'Clock', 'Diamond Sword', 'Music Disc', 'Golden Apple', 'Lily Pad', 'Cauldron', 'Sand')):
        pointer(72 + 16 + i * 18, 16 + 192); g.wr('mc_game_screen_dirty', 1); yield 3
        check(tooltip() == want, f'name {tooltip()!r}, expected {want!r}'); picture(want)
        if want == 'Diamond Sword': check(bytes(g.uc.mem_read(g.gaddr('mc_tooltip_text') + 64, 64)).split(b'\0')[0] == b'Sharpness V', 'enchantment line')
    pointer(72 + 16 + 18, 16 + 26); yield 3; print('list item', tooltip()); picture('list')
    g.keys.extend([(ESC, 1), (ESC, 2)]); yield 6
    # A pillar two blocks away, sand against its top's side, a cauldron.
    def eye(): return struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
    def aim(x, y, z):
        dx, dy, dz = (b - a for a, b in zip(eye(), (x, y, z))); look(math.degrees(math.atan2(dz, dx)) - 90, -math.degrees(math.atan2(dy, math.hypot(dx, dz))))
    def place(want, item, count=5):
        """Aim at the middle of a side of (x, y, z) and use the item."""
        x, y, z, side = want; o = SIDES[side]; stack(0, item, count); aim(x + .5 + o[0] * .49, y + .5 + o[1] * .49, z + .5 + o[2] * .49); yield 2
        if hit() == [1, *want]: use(); yield 3; st['placed'] = 1
        else: st['placed'] = 0
    SIDES = ((0, -1, 0), (0, 1, 0), (0, 0, -1), (0, 0, 1), (-1, 0, 0), (1, 0, 0)); ex, ey, ez = eye(); top = None
    def ground(x, z):
        y = int(ey)
        while block(x, y, z)[0] == 0: y -= 1
        return y
    near = [(int(ex // 1) + i, int(ez // 1) + k) for i in range(-3, 4) for k in range(-3, 4) if 2 <= math.hypot(i, k) <= 2.9]
    free = [(x, ground(x, z), z) for x, z in near if block(x, ground(x, z), z)[0] in (1, 2, 3, 4, 13, 5) and int(ey) - 2 <= ground(x, z) <= int(ey) - 1]
    print('free ground', free)
    for x, y, z in free:
        yield from place((x, y, z, 1), 1)
        if not st['placed'] or block(x, y + 1, z)[0] != 1: continue
        yield from place((x, y + 1, z, 1), 1)
        if st['placed'] and block(x, y + 2, z)[0] == 1: top = (x, y + 2, z); break
    check(top is not None, f'a pillar of stone: {top}')
    for side in range(2, 6):
        q = tuple(a + b for a, b in zip(top, SIDES[side]))
        if block(*q)[0] or block(q[0], q[1] - 1, q[2])[0]: continue
        yield from place((*top, side), 12)
        if not st['placed']: continue
        n = 0
        for i in range(24):
            if g.rd('mc_falling_count') and not n: n = 1; picture('falling')
            yield 1
        y = q[1]
        while block(q[0], y, q[2])[0] == 0: y -= 1
        check(n and block(q[0], y, q[2])[0] == 12 and y < q[1], f'sand put at {q} fell to {y}: block {block(q[0], y, q[2])}, seen in the air {n}'); picture('landed'); break
    else: check(False, 'a free side for the sand')
    for x, y, z in free:
        if (x, z) == (top[0], top[2]) or block(x, y + 1, z)[0]: continue
        yield from place((x, y, z, 1), 380)
        if not st['placed']: continue
        check(block(x, y + 1, z)[0] == 118, f'cauldron placed at {x, y + 1, z}'); stack(0, 326); aim(x + .5, y + 1.9, z + .02); yield 2; print('aim', hit()); use(); yield 3
        check(block(x, y + 1, z) == (118, 3) and held()[0] == 326, f'filled: {block(x, y + 1, z)}, creative keeps {held()}'); aim(x + .5, y + 1.5, z + .5); yield 2; picture('cauldron'); break
    else: check(False, 'a place for the cauldron')
    for x, y, z in free:
        if (x, z) == (top[0], top[2]) or block(x, y + 1, z)[0]: continue
        stack(0, 326); aim(x + .5, y + 1, z + .5); yield 2
        if hit() != [1, x, y, z, 1]: continue
        use(); yield 12; stack(0, 111, 5); aim(x + .5, y + 1.8, z + .5); yield 2; before = block(x, y + 1, z); use(); yield 6
        check(block(x, y + 2, z)[0] == 111 and before[0] in (8, 9), f'lily pad on the water {before} at {x, y + 1, z}: {block(x, y + 2, z)}'); picture('lily pad'); break
    else: check(False, 'a place for the lily pad')

def hardcore():
    """Yields seconds."""
    others = tree(saves / 'Other')
    for i in (1, 7, 10):  # below the world
        at = g.gaddr('mc_fp_values') + i * 8; g.uc.mem_write(at, struct.pack('<d', struct.unpack('<d', bytes(g.uc.mem_read(at, 8)))[0] - 200))
    while g.rd('mc_game_screen') != 2: yield .2
    yield 1.2; picture('game over'); click(160, 166); yield 3; picture('title')
    check(not (saves / 'New World').exists() and tree(saves / 'Other') == others, 'the hardcore world is deleted, the other one is not'); g.uc.emu_stop()
JAVA = r'''
package net.minecraft.src;
import net.minecraft.client.Minecraft;import java.lang.reflect.*;import java.io.*;
public class DialOracle{
 static Object make(Class c)throws Exception{Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);return ((sun.misc.Unsafe)f.get(null)).allocateInstance(c);}
 static void set(Class c,Object o,String n,Object v)throws Exception{Field f=c.getDeclaredField(n);f.setAccessible(true);long at;Field u=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");u.setAccessible(true);sun.misc.Unsafe s=(sun.misc.Unsafe)u.get(null);s.putObject(o,s.objectFieldOffset(f),v);}
 public static abstract class M extends Minecraft{public M(){super(null,null,null,0,0,false);}}
 public static class W extends World{public W(){super(null,null,(WorldProvider)null,null);}protected IChunkProvider createChunkProvider(){return null;}}
 public static void main(String[] a)throws Exception{
  if(Block.stone.blockID!=1)throw new Error();
  Minecraft mc=(Minecraft)make(Class.forName("net.minecraft.src.DialMc"));World w=(World)make(World.class);
  set(World.class,w,"worldInfo",new WorldInfo(new NBTTagCompound()));set(World.class,w,"worldProvider",new WorldProviderSurface());
  EntityPlayerSP p=(EntityPlayerSP)make(EntityPlayerSP.class);mc.theWorld=w;mc.thePlayer=p;
  TextureFX[] t={new TextureCompassFX(mc),new TextureWatchFX(mc)};BufferedReader r=new BufferedReader(new InputStreamReader(System.in));String l;
  l=r.readLine();{String[] v=l.split(" ");String[] n={"field_4229_i","field_4222_j","field_4228_j","field_4221_k"};
   for(int i=0;i<4;i++){Field f=t[i&1].getClass().getDeclaredField(n[i]);f.setAccessible(true);f.setDouble(t[i&1],Float.parseFloat(v[i]));}}
  while((l=r.readLine())!=null){String[] v=l.split(" ");
   p.rotationYaw=Float.intBitsToFloat(Integer.parseInt(v[0]));p.posX=Double.longBitsToDouble(Long.parseLong(v[1]));p.posZ=Double.longBitsToDouble(Long.parseLong(v[2]));
   w.setSpawnPoint(new ChunkCoordinates(Integer.parseInt(v[3]),64,Integer.parseInt(v[4])));w.getWorldInfo().setWorldTime(Long.parseLong(v[5]));
   StringBuilder b=new StringBuilder();for(TextureFX x:t){x.onTick();for(byte c:x.imageData)b.append(String.format("%02x",c&255));}System.out.println(b);}
 }}
class DialMc extends Minecraft{DialMc(){super(null,null,null,0,0,false);}public void displayUnexpectedThrowable(UnexpectedThrowable t){}}
'''
def oracle():
    work = root / 'java'; work.mkdir(); (work / 'DialOracle.java').write_text(JAVA); m = a.minecraft
    cp = os.pathsep.join([str(m / 'minecraft/bin'), str(work), str(m / '1.0.jar'), *map(str, (m / 'minecraft').rglob('*.jar')), *map(str, (m / 'libraries').rglob('*.jar'))])
    r = subprocess.run(['javac', '-nowarn', '-cp', cp, '-d', str(work), str(work / 'DialOracle.java')], capture_output=True, text=True)
    if r.returncode: print(r.stderr[-1500:]); check(False, 'the oracle compiles'); return
    text = ' '.join(map(repr, st['start'])) + '\n' + ''.join(' '.join(map(str, (struct.unpack('<i', struct.pack('<f', y))[0], struct.unpack('<q', struct.pack('<d', x))[0], struct.unpack('<q', struct.pack('<d', z))[0], sx, sz, t))) + '\n' for y, x, z, sx, sz, t in log)
    r = subprocess.run(['java', '-cp', cp, 'net.minecraft.src.DialOracle'], input=text, capture_output=True, text=True)
    lines = [l for l in r.stdout.split() if len(l) == 4096]
    if len(lines) != len(log): print(r.stderr[-1500:]); check(False, 'the oracle runs'); return
    pictures, wrong = set(), 0
    for n, px, mk in seen:
        d = bytes.fromhex(lines[n - 1]); pictures.add(px)
        for i in range(512):
            r, gr, b, al = d[i * 4:i * 4 + 4]; have = struct.unpack_from('<H', px, i * 2)[0]; on = struct.unpack_from('<I', mk, (i >> 5) * 4)[0] >> (31 - (i & 31)) & 1
            if on != (al >= 128) or on and have != (r >> 3 << 11 | gr >> 2 << 5 | b >> 3): print('  tick', n, 'clock' if i > 255 else 'compass', 'pixel', i % 16, i // 16 % 16, hex(have), 'source', r, gr, b, al)
            wrong += on != (al >= 128) or on and have != (r >> 3 << 11 | gr >> 2 << 5 | b >> 3)
    check(len(seen) > 4 and not wrong, f'compass and clock equal the source after {len(log)} ticks: {len(seen)} samples, {len(pictures)} different, {wrong} wrong pixels')

flow = {'menu': menus(), 'game': None}
def on_tick(_):
    t = g.now_us() / 1e6
    if time.time() - st.get('flushed', wall) > 4: st['flushed'] = time.time(); g.flush_req = True; g.raw_stop()
    if time.time() - wall > 100: print('TIME LIMIT', {k: g.rd(k) for k in ('mc_inventory_health', 'mc_inventory_creative', 'mc_game_screen', 'mc_stream_status', 'mc_player_status', 'mc_game_paused', 'mc_world_clock_ticks')}, struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))); failures.append('time limit'); g.uc.emu_stop(); return
    if flow['menu'] and t > st['at']:
        try: st['at'] = t + next(flow['menu'])
        except StopIteration: flow['menu'] = None; st['at'] = 0; st['frames'] = 0
def on_frame(_):
    if flow['menu'] or 'frames' not in st or not g.rd('mc_render_cache_ready') or not g.rd('mc_render_terrain_ready') or not g.frames[-1].get('passes', 0): return
    st['frames'] += 1
    if st['frames'] < 3 or g.rd('mc_stream_status'): return
    if a.part == 'hardcore':
        if not st.setdefault('died', 0): st['died'] = 1; flow['menu'] = hardcore()
        return
    if flow['game'] is None: flow['game'] = items(); st['wait'] = 0; g.late_hooks = [record]; g.flush_req = True; g.raw_stop(); return
    if ticks() < st['wait'] or g.rd('mc_edit_use_presses'): return
    try: st['wait'] = ticks() + next(flow['game'])
    except StopIteration: g.uc.emu_stop()
try: g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc(); check(False, 'the program ran')
if a.part == 'items': oracle()
if a.trace: (Path(a.trace) / 'trace.bin').write_bytes(bytes(g.trace)); (Path(a.trace) / 'pictures.txt').write_text(''.join(f'{n}\t{i}\n' for n, i in pictures))
print('errors', {k: g.rd(k) for k in ('mc_gpu_error', 'mc_tint_error', 'mc_render_list_error', 'mc_save_errors')}, f'{time.time() - wall:.0f} s')
print('FAILED' if failures else 'ALL PASS', failures or ''); sys.exit(bool(failures))
