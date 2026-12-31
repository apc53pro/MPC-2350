"""Weather and particles against Minecraft 1.0's own classes.

clock: World.updateWeather from many states (about to start or stop, long
before, with timers at 0): the four saved numbers, both strengths as bits and
World.rand must be equal after every tick.

motion: the real EntityFX classes in a real World of 3x3 chunks full of farms,
trees, walls, water and doors. The port gets the state that a constructor made
and must have the particle at the same place after every update until it ends,
to .002 of a block, and end it in the same tick. Rain and splashes end by
chance on the ground, there only the way until then counts. A particle that
grazes an edge can part from the original's, which counts in doubles: at most
1 of 100 may.

made: speed, size, life, color and picture that the constructors give, as means and
extremes of some thousand particles of each kind.

    python tests/test_weather.py --compiler narmcc.exe [--worlds N]
"""
from pathlib import Path
import argparse, collections, math, multiprocessing.pool, os, random, struct, tempfile
import test_ticks as base
from test_ticks import HERE, FLAGS, run, table_tool
from player_arm import execute

KINDS = {1: 'smoke', 2: 'largesmoke', 3: 'flame', 4: 'lava', 5: 'explode', 8: 'dig', 9: 'rain', 10: 'splash', 11: 'bubble', 12: 'portal', 13: 'reddust',
         14: 'dripWater', 15: 'dripLava', 16: 'crack', 17: 'suspended', 18: 'aura', 19: 'note', 20: 'enchant'}
J = base.JAVA
J = J.replace('TicksOracle', 'WeatherOracle')
cut = J.index('  DataOutputStream ops=')
J = J[:cut] + r'''
  mode=a[4];int per=count;DataOutputStream d=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/parts.bin")));
  int[] kinds={1,2,3,4,5,8,9,10,11,12,13,14,15,16,17,18,19,20};
  if(mode.equals("made")){
   for(int k:kinds)for(int i=0;i<per;i++){EntityFX e=make(k,BX+8,100,BZ+8,k==19?.3F:.25F,k==10?0:.5F,k==19?0:-.125F);
    for(float v:new float[]{(float)e.motionX,(float)e.motionY,(float)e.motionZ,gf(e,"particleScale"),gi(e,"particleMaxAge"),gf(e,"particleRed")*255,gf(e,"particleGreen")*255,gf(e,"particleBlue")*255,gi(e,"particleTextureIndex"),(float)e.posY})d.writeFloat(v);}
   d.close();return;}
  for(int i=0;i<count;i++){
   int k=kinds[i%kinds.length];int x=BX-4+r(24),z=BZ-4+r(24),y=top(x,z)+1;double fx=x+g.nextDouble(),fz=z+g.nextDouble(),fy=y+g.nextDouble()*2;
   if(k==11||k==17){int[] c=pick(new int[]{8,9});if(c!=null){fx=c[0]+g.nextDouble();fy=c[1]+g.nextDouble()*.7;fz=c[2]+g.nextDouble();}}
   EntityFX e=make(k,fx,fy,fz,(r(9)-4)*.05F,k==10?0:(r(9)-3)*.05F,(r(9)-4)*.05F);
   d.writeInt(k);d.writeInt(gi(e,"particleMaxAge"));for(double v:new double[]{e.posX-BX,e.posY,e.posZ-BZ,e.motionX,e.motionY,e.motionZ})d.writeFloat((float)v);
   set(e,"particleAge",0);
   for(int t=0;t<48;t++){if(!e.isDead)e.onUpdate();d.writeFloat((float)(e.posX-BX));d.writeFloat((float)e.posY);d.writeFloat((float)(e.posZ-BZ));d.writeInt((e.isDead?0:1)|(e.onGround?2:0));}
  }
  d.close();
 }
 static String mode;
 static float gf(Object o,String n)throws Exception{return field(o.getClass(),n).getFloat(o);}static int gi(Object o,String n)throws Exception{return field(o.getClass(),n).getInt(o);}
 static EntityFX make(int k,double x,double y,double z,float a,float b,float c)throws Exception{
  switch(k){case 1:return new EntitySmokeFX(w,x,y,z,a,b,c);case 2:return new EntitySmokeFX(w,x,y,z,a,b,c,2.5F);case 3:return new EntityFlameFX(w,x,y,z,a,b,c);
   case 4:return new EntityLavaFX(w,x,y,z);case 5:return new EntityExplodeFX(w,x,y,z,a,b,c);case 8:return new EntityDiggingFX(w,x,y,z,a,b,c,Block.stone,0,0);
   case 9:return new EntityRainFX(w,x,y,z);case 10:return new EntitySplashFX(w,x,y,z,a,b,c);case 11:return new EntityBubbleFX(w,x,y,z,a,b,c);
   case 12:return new EntityPortalFX(w,x,y,z,a,b,c);case 13:return new EntityReddustFX(w,x,y,z,a,b,c);
   case 14:return new EntityDropParticleFX(w,x,y,z,Material.water);case 15:return new EntityDropParticleFX(w,x,y,z,Material.lava);
   case 16:return new EntityBreakingFX(w,x,y,z,a,b,c,Item.shovelSteel);case 17:return new EntitySuspendFX(w,x,y,z,a,b,c);case 18:return new EntityAuraFX(w,x,y,z,a,b,c);
   case 19:return new EntityNoteFX(w,x,y,z,a,b,c);default:return new EntityEnchantmentTableParticleFX(w,x,y,z,a,b,c);}}
}
'''
CLOCK = r'''
package net.minecraft.src;
import java.io.*;import java.util.*;import java.lang.reflect.*;
public class WeatherClock extends World{
 WeatherClock(){super(null,"",(WorldProvider)null,(WorldSettings)null);}protected IChunkProvider getChunkProvider(){return null;}
 static int h;static void mix(int v){h=(h^v)*16777619;}
 public static void main(String[] a)throws Exception{
  Field u=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");u.setAccessible(true);WeatherOracle.U=(sun.misc.Unsafe)u.get(null);
  WeatherClock w=(WeatherClock)WeatherOracle.alloc(WeatherClock.class);WorldInfo f=(WorldInfo)WeatherOracle.alloc(WorldInfo.class);
  WeatherOracle.set(w,"worldInfo",f);WeatherOracle.set(w,"rand",new Random());WeatherOracle.set(w,"worldProvider",WeatherOracle.alloc(WorldProviderSurface.class));
  Scanner s=new Scanner(new File(a[0]));
  while(s.hasNextInt()){f.setRainTime(s.nextInt());f.setIsRaining(s.nextInt()!=0);f.setThunderTime(s.nextInt());f.setIsThundering(s.nextInt()!=0);
   w.rainingStrength=Float.intBitsToFloat(s.nextInt());w.thunderingStrength=Float.intBitsToFloat(s.nextInt());w.rand.setSeed(s.nextInt()&0xffffffffL);int n=s.nextInt();h=(int)2166136261L;
   for(int t=0;t<n;t++){w.updateWeather();mix(f.getRainTime());mix(f.getIsRaining()?1:0);mix(f.getThunderTime());mix(f.getIsThundering()?1:0);
    mix(Float.floatToRawIntBits(w.rainingStrength));mix(Float.floatToRawIntBits(w.thunderingStrength));mix((int)WeatherOracle.seed(w.rand));}
   System.out.println(h);}
 }}
'''


def port(image, words, start, size):
    """Runs the ARM program and returns what it wrote."""
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_R0
    found = {}

    def install(cpu, context):
        found['cpu'] = cpu
        cpu.mem_map(0x5000000, 0x1000000)
        cpu.mem_write(0x5000000, words); cpu.mem_write(0x5100000, start)
        api, entry = context + 0x100, context + 0x1400
        cpu.mem_write(context + 8, struct.pack('<I', api)); cpu.mem_write(entry, b'\x70\x47')
        for slot in range(0, 0x100, 4): cpu.mem_write(api + slot, struct.pack('<I', entry | 1))
        cpu.mem_write(context + 0x1500, struct.pack('<5H', 0x2912, 0xd001, 0x2000, 0x4770, 0xe17a))
        cpu.mem_write(api + 0x10, struct.pack('<I', context + 0x1501))
        cpu.hook_add(UC_HOOK_CODE, lambda uc, a, s, d: uc.reg_write(UC_ARM_REG_R0, 0), begin=entry, end=entry)
    execute(image, install, budget=40000000000)
    return bytes(found['cpu'].mem_read(0x5400000, size))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--compiler', type=Path, default=HERE.parents[2] / 'Compiler_For_NARM/narmcc.exe')
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--worlds', type=int, default=10); ap.add_argument('--parts', type=int, default=3600); ap.add_argument('--made', type=int, default=3000)
    ap.add_argument('--jobs', type=int, default=6)
    a = ap.parse_args(); cp0 = os.pathsep.join([str(a.minecraft / 'minecraft/bin'), str(a.minecraft / '1.0.jar')]); failed = 0
    with tempfile.TemporaryDirectory(prefix='mc10-weather-') as temp:
        temp = Path(temp); source = temp / 'net/minecraft/src'; source.mkdir(parents=True)
        (source / 'WeatherOracle.java').write_text(J); (source / 'WeatherClock.java').write_text(CLOCK)
        run(['javac', '-nowarn', '-XDignore.symbol.file', '-cp', cp0, '-d', temp, source / 'WeatherOracle.java', source / 'WeatherClock.java'])
        image = temp / 'weather.narm'; cp = str(temp) + os.pathsep + cp0
        run([a.compiler.resolve(), HERE / 'tests/weather_fixture.tc', '-I', HERE, '-O3', '--legacy-float-literals', *FLAGS, '-o', image])
        java = lambda number, count, mode: run(['java', '-Xmx256m', '-cp', cp, 'net.minecraft.src.WeatherOracle', number, count, 0, temp / f'{mode}{number}', mode])

        def clock():
            rng = random.Random(5); bits = lambda v: struct.unpack('<i', struct.pack('<f', v))[0]; rows = []
            for i in range(60):
                soon = lambda: rng.choice([0, 1, 2, rng.randrange(400), rng.randrange(180000)])
                rows.append((soon(), rng.randrange(2), soon(), rng.randrange(2), bits(rng.choice([0., 1., rng.random()])), bits(rng.choice([0., 1., rng.random()])), rng.randrange(1 << 31), 700))
            (temp / 'clock.txt').write_text(''.join(' '.join(map(str, r)) + '\n' for r in rows))
            want = [int(v) for v in run(['java', '-cp', cp, 'net.minecraft.src.WeatherClock', temp / 'clock.txt']).split()]
            got = struct.unpack(f'<{len(rows)}i', port(image, struct.pack('<8i', 0, 0, 0, len(rows), 0, 0, 0, 0) + b''.join(struct.pack('<8i', *r) for r in rows), b'', 4 * len(rows)))
            bad = [r for r, x, y in zip(rows, want, got) if x != y]
            return not bad and len(want) == len(rows), f'clock: {len(rows)} starts of 700 ticks, {len(bad)} differ {bad[:2]}'

        def motion(number):
            (temp / f'motion{number}').mkdir(); java(number, a.parts, 'motion'); data = (temp / f'motion{number}/parts.bin').read_bytes(); start = (temp / f'motion{number}/start.bin').read_bytes()
            cx, cz = struct.unpack('>2i', start[:8]); each = 32 + 48 * 16; words = b''; paths = []; count = collections.Counter(); off = collections.Counter(); note = []
            for i in range(a.parts):
                words += struct.pack('<2i6f', *struct.unpack_from('>2i6f', data, i * each)); paths.append(struct.unpack_from('>' + '3fi' * 48, data, i * each + 32))
            got = port(image, struct.pack('<8i', 1, cx, cz, a.parts, 0, 0, 0, 0) + words, start[32:], a.parts * 48 * 16)
            for i, want in enumerate(paths):
                kind = struct.unpack_from('>i', data, i * each)[0]; have = struct.unpack_from('<' + '3fi' * 48, got, i * 768); count[kind] += 1
                for t in range(48):
                    x, y = want[t * 4:t * 4 + 4], have[t * 4:t * 4 + 4]; chance = kind in (9, 10) and x[3] & 2
                    if not chance and (max(abs(p - q) for p, q in zip(x[:3], y[:3])) > .002 or (x[3] & 1) != y[3]):
                        off[kind] += 1; note.append((number, KINDS[kind], i, t, x, y)); break
                    if chance or not x[3] & 1: break
            return count, off, note

        def made():
            (temp / 'made0').mkdir(); java(0, a.made, 'made'); data = (temp / 'made0/parts.bin').read_bytes(); start = (temp / 'made0/start.bin').read_bytes(); cx, cz = struct.unpack('>2i', start[:8]); ks = list(KINDS)
            words = b''.join(struct.pack('<i3f', k, .3 if k == 19 else .25, 0 if k == 10 else .5, 0 if k == 19 else -.125) for k in ks)
            n = a.made; got = port(image, struct.pack('<8i', 2, cx, cz, len(ks), n, 0, 0, 0) + words, start[32:], len(ks) * n * 40); bad = []
            for j, k in enumerate(ks):
                x = list(struct.iter_unpack('>10f', data[j * n * 40:(j + 1) * n * 40])); y = list(struct.iter_unpack('<10f', got[j * n * 40:(j + 1) * n * 40]))
                for c, name in enumerate(('vx', 'vy', 'vz', 'size', 'life', 'red', 'green', 'blue', 'picture', 'height')):
                    if (k in (8, 16) and name == 'picture') or (k in (1, 2, 5, 13) and name == 'picture'): continue  # set by the caller; by the age
                    p, q = [v[c] for v in x], [v[c] for v in y]; p = [max(0, v) for v in p] if name in ('red', 'green', 'blue') else p  # as drawn
                    mp, mq = sum(p) / n, sum(q) / n; sp = math.sqrt(sum((v - mp) ** 2 for v in p) / n); sq = math.sqrt(sum((v - mq) ** 2 for v in q) / n)
                    slack = 1.0 if name in ('red', 'green', 'blue') else 1e-5; wide = max(p) - min(p)
                    if abs(mp - mq) > 5 * sp / math.sqrt(n / 2) + slack or abs(sp - sq) > .1 * sp + slack or abs(min(p) - min(q)) > .15 * wide + slack or (name != 'life' and abs(max(p) - max(q)) > .15 * wide + slack):
                        bad.append(f'{KINDS[k]} {name}: mean {mp:.4f} {mq:.4f}, spread {sp:.4f} {sq:.4f}, {min(p):.3f}..{max(p):.3f} and {min(q):.3f}..{max(q):.3f}')
            return not bad, f'made: {len(ks)} kinds, {n} of each, {len(bad)} differences' + ''.join('\n   ' + b for b in bad)

        with multiprocessing.pool.ThreadPool(a.jobs) as pool:
            jobs = [pool.apply_async(clock), pool.apply_async(made)]; worlds = [pool.apply_async(motion, (i,)) for i in range(a.worlds)]
            for j in jobs:
                ok, text = j.get(); failed += not ok; print('PASS' if ok else 'FAIL', text, flush=True)
            count, off, notes = collections.Counter(), collections.Counter(), []
            for w in worlds: c, o, n = w.get(); count += c; off += o; notes += n
        wrong = {KINDS[k]: f'{off[k]} of {count[k]}' for k in off if off[k] > count[k] * .01}; failed += bool(wrong)
        print('FAIL' if wrong else 'PASS', f'motion: {sum(count.values())} particles in {a.worlds} worlds, {sum(off.values())} part from the original', wrong)
        for n in [x for x in notes if x[1] in wrong][:8]: print('  ', n)
    print('Weather and particles against Minecraft 1.0:', 'FAIL' if failed else 'PASS'); raise SystemExit(bool(failed))


if __name__ == '__main__': main()
