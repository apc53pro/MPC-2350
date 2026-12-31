"""Animated textures and fluid faces against Minecraft 1.0's own classes.

TextureWaterFX, TextureWaterFlowFX, TextureLavaFX, TextureLavaFlowFX and
TextureFlamesFX run with Math.random() replaced by the port's generator, and
RenderBlocks.renderBlockFluids draws a fluid block among random neighbors.
The same runs on the ARM code of the port. The pictures must be equal (a
flame channel may differ by one level: the source mixes doubles), as must the
fluid's faces, their corners and their texture coordinates (the port ends a
tile at 15.99 instead of 16). The portal's 32
pictures in the flash package must equal TexturePortalFX.

    python tests/test_texture_fx.py [--minecraft DIR] [--cases N]
"""
from pathlib import Path
import argparse, os, random, struct, subprocess, sys, tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(HERE / 'tools'), str(HERE / 'tests')]
import mc10_recipe_table as table_tool
import mc10_flash_pack
from player_arm import execute
from test_ticks import FLAGS, run

JAVA = r'''
package net.minecraft.src;
import java.io.*;import java.util.*;import java.lang.reflect.*;
public class TextureOracle{
 static int state;
 static class R extends Random{public double nextDouble(){state^=state<<13;state^=state>>>17;state^=state<<5;return (state>>>8)/16777216.0;}}
 static class Plains extends WorldChunkManager{Plains(){super();}public BiomeGenBase getBiomeGenAt(int x,int z){return BiomeGenBase.plains;}}
 static class Cube implements IBlockAccess{byte[] b=new byte[54];WorldChunkManager m=new Plains();
  int at(int x,int y,int z){x-=7;y-=63;z-=7;return x<0||y<0||z<0||x>2||y>2||z>2?-1:(x*9+z*3+y)*2;}
  public int getBlockId(int x,int y,int z){int i=at(x,y,z);return i<0?0:b[i]&255;}
  public int getBlockMetadata(int x,int y,int z){int i=at(x,y,z);return i<0?0:b[i+1];}
  public TileEntity getBlockTileEntity(int x,int y,int z){return null;}
  public int getLightBrightnessForSkyBlocks(int x,int y,int z,int l){return 0;}
  public float getBrightness(int x,int y,int z,int l){return 1;}public float getLightBrightness(int x,int y,int z){return 1;}
  public Material getBlockMaterial(int x,int y,int z){int i=getBlockId(x,y,z);return i==0?Material.air:Block.blocksList[i].blockMaterial;}
  public boolean isBlockOpaqueCube(int x,int y,int z){Block q=Block.blocksList[getBlockId(x,y,z)];return q!=null&&q.isOpaqueCube();}
  public boolean isBlockNormalCube(int x,int y,int z){Block q=Block.blocksList[getBlockId(x,y,z)];return q!=null&&q.blockMaterial.getIsOpaque()&&q.renderAsNormalBlock();}
  public boolean isAirBlock(int x,int y,int z){return getBlockId(x,y,z)==0;}
  public WorldChunkManager getWorldChunkManager(){return m;}public int func_35452_b(){return 128;}}
 static void picture(DataOutputStream o,TextureFX f)throws IOException{for(int i=0;i<1024;i++)o.write(f.imageData[i]);}
 public static void main(String[] a)throws Exception{
  Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);sun.misc.Unsafe u=(sun.misc.Unsafe)f.get(null);
  Field h=Class.forName("java.lang.Math$RandomNumberGeneratorHolder").getDeclaredField("randomNumberGenerator");
  u.putObject(u.staticFieldBase(h),u.staticFieldOffset(h),new R());
  int ticks=Integer.parseInt(a[0]),seed=Integer.parseInt(a[1]),cases=Integer.parseInt(a[2]);
  DataOutputStream o=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(a[4])));
  for(int k=0;k<6;k++){TextureFX t=k==0?new TextureWaterFX():k==1?new TextureWaterFlowFX():k==2?new TextureLavaFX():k==3?new TextureLavaFlowFX():new TextureFlamesFX(k-4);
   state=seed;for(int n=1;n<=ticks;n++){t.onTick();if(n%25==0||n<4)picture(o,t);}}
  TextureFX p=new TexturePortalFX();for(int n=0;n<32;n++){p.onTick();picture(o,p);}
  DataInputStream in=new DataInputStream(new FileInputStream(a[3]));Block.leaves.setGraphicsLevel(true);Cube c=new Cube();RenderBlocks r=new RenderBlocks(c);Tessellator t=Tessellator.instance;
  Field raw=Tessellator.class.getDeclaredField("rawBuffer"),at=Tessellator.class.getDeclaredField("rawBufferIndex"),added=Tessellator.class.getDeclaredField("addedVertices"),draw=Tessellator.class.getDeclaredField("isDrawing");
  raw.setAccessible(true);at.setAccessible(true);added.setAccessible(true);draw.setAccessible(true);int[] b=(int[])raw.get(t);
  for(int n=0;n<cases;n++){in.readFully(c.b);draw.setBoolean(t,false);t.startDrawingQuads();r.renderBlockFluids(Block.blocksList[c.b[26]],8,64,8);
   int count=added.getInt(t),size=at.getInt(t)/8;o.writeInt(count/4);
   for(int q=0;q<count/4;q++)for(int v=0;v<4;v++){int w=size==count?q*4+v:q*6+(v==3?5:v);for(int i=0;i<5;i++)o.writeInt(b[w*8+i]);}
   at.setInt(t,0);added.setInt(t,0);}
  o.close();
 }
}
'''


def port(image, ticks, seed, cubes, words):
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_R0
    found = {}

    def install(cpu, context):
        cpu.mem_map(0x5000000, 0x800000)
        cpu.mem_write(0x5000000, struct.pack('<3i', ticks, seed, len(cubes) // 54))
        cpu.mem_write(0x5010000, cubes)
        api, entry = context + 0x100, context + 0x1400
        cpu.mem_write(context + 8, struct.pack('<I', api))
        cpu.mem_write(entry, b'\x70\x47')
        for slot in range(0, 0x100, 4):
            cpu.mem_write(api + slot, struct.pack('<I', entry | 1))
        cpu.mem_write(context + 0x1500, struct.pack('<5H', 0x2912, 0xd001, 0x2000, 0x4770, 0xe17a))
        cpu.mem_write(api + 0x10, struct.pack('<I', context + 0x1501))
        cpu.hook_add(UC_HOOK_CODE, lambda uc, a, s, d: uc.reg_write(UC_ARM_REG_R0, 0), begin=entry, end=entry)
        found['cpu'] = cpu

    execute(image, install, budget=40000000000)
    end = struct.unpack('<i', found['cpu'].mem_read(0x5000020, 4))[0]
    return bytes(found['cpu'].mem_read(0x5100000, end - 0x5100000))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--compiler', type=Path, default=HERE.parents[2] / 'Compiler_For_NARM/narmcc.exe')
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--ticks', type=int, default=300)
    ap.add_argument('--cases', type=int, default=600)
    ap.add_argument('--seed', type=int, default=20261225)
    a = ap.parse_args()
    rnd, cubes = random.Random(a.seed), bytearray()
    for n in range(a.cases):
        lava = rnd.random() < .3
        fluid, others = ((10, 11), (8, 9)) if lava else ((8, 9), (10, 11))
        solid = rnd.choice((.1, .4, .8))
        for i in range(27):
            q = rnd.random()
            if i == 13 or q < rnd.choice((.3, .6)): cubes += bytes((rnd.choice(fluid), rnd.choice((0, rnd.randrange(8), rnd.randrange(16)))))
            elif q < .65: cubes += bytes((rnd.choice(others), rnd.randrange(8)))
            elif rnd.random() < solid: cubes += bytes((rnd.choice((1, 2, 3, 12, 79, 20, 18, 44, 85, 5)), 0))
            else: cubes += bytes((rnd.choice((0, 0, 0, 50, 31)), 1))
    cp0 = os.pathsep.join([str(a.minecraft / 'minecraft/bin'), str(a.minecraft / '1.0.jar')])
    with tempfile.TemporaryDirectory(prefix='mc10-tfx-') as temp:
        temp = Path(temp)
        source = temp / 'net/minecraft/src/TextureOracle.java'
        source.parent.mkdir(parents=True)
        source.write_text(JAVA)
        (temp / 'cubes').write_bytes(cubes)
        run(['javac', '-nowarn', '-XDignore.symbol.file', '-cp', cp0, '-d', temp, source])
        run(['java', '-Xmx512m', '-cp', str(temp) + os.pathsep + cp0, 'net.minecraft.src.TextureOracle',
             a.ticks, a.seed, a.cases, temp / 'cubes', temp / 'java'])
        java = (temp / 'java').read_bytes()
        image = temp / 'fx.narm'
        run([a.compiler.resolve(), HERE / 'tests/texture_fx_fixture.tc', '-I', HERE, '-O3', '--legacy-float-literals',
             *FLAGS, '-o', image])
        ours = port(image, a.ticks, a.seed, bytes(cubes), 0)
    each = 3 + a.ticks // 25
    failed = 0
    for kind, name in enumerate(('water', 'flowing water', 'lava', 'flowing lava', 'flame', 'second flame')):
        worst, different, levels = 0, 0, set()
        for n in range(each):
            at = kind * each + n
            theirs = java[at * 1024:at * 1024 + 1024]
            mine = struct.unpack_from('<256H', ours, at * 512)
            for i, c in enumerate(mine):
                r, g, b, alpha = theirs[i * 4:i * 4 + 4]
                want = (r >> 3, g >> 2, b >> 3) if alpha else (0, 0, 0)
                gap = max(abs(x - y) for x, y in zip(want, (c >> 11, c >> 5 & 63, c & 31)))
                worst = max(worst, gap); different += gap > 0; levels.add(c)
        ok = worst <= (kind > 3) and len(levels) > 8
        failed += not ok
        print(f'{"PASS" if ok else "FAIL"} {name}: {each} pictures of {a.ticks} ticks, {len(levels)} colors, {different} texels differ, by at most {worst}')
    at, bad, portals = 6 * each * 1024, 0, mc10_flash_pack.portals()
    for frame in range(32):
        # onTick counts before it reads: the first picture is number 1.
        want = [tuple(java[at + i * 4:at + i * 4 + 4]) for i in range(256)]
        got = [c for line in portals[(frame + 1) % 32] for c in line]
        gaps = [(i, x, y) for i, (x, y) in enumerate(zip(want, got)) if x != y]
        bad += len(gaps) > 0
        if gaps: print('  portal', frame, len(gaps), gaps[:2])
        at += 1024
    failed += bad > 0
    print(f'{"FAIL" if bad else "PASS"} portal: {32 - bad} of 32 pictures equal')
    mine, faces, turned, wrong = 6 * each * 512, 0, 0, []
    corner = {71: 206, 72: 238}
    for n in range(a.cases):
        count = struct.unpack_from('>i', java, at)[0]; at += 4
        theirs = []
        for q in range(count):
            v = struct.unpack_from('>20f', java, at); at += 80
            theirs.append([(v[i], v[i + 1], v[i + 2], v[i + 3] * 256, v[i + 4] * 256) for i in range(0, 20, 5)])
        got = struct.unpack_from('<i', ours, mine)[0]; mine += 4
        quads = []
        for q in range(got):
            v = struct.unpack_from('<20fI', ours, mine); mine += 84
            slot = v[20] >> 18 & 127
            tile = {64: 205, 65: 206, 66: 237, 67: 238, 71: 206, 72: 238}.get(slot, 0)
            turned += slot > 70
            quads.append([(v[i], v[i + 1], v[i + 2], v[i + 3] + tile % 16 * 16, v[i + 4] + tile // 16 * 16) for i in range(0, 20, 5)])
        faces += count
        key = lambda q: sorted(q)
        same = got == count and all(any(all(abs(s - t) < (.003 if i < 3 else .0105) for x, y in zip(key(p), key(q)) for i, (s, t) in enumerate(zip(x, y))) for q in quads) for p in theirs)
        if not same: wrong.append((n, count, got, theirs, quads))
    failed += len(wrong) > 0
    print(f'{"FAIL" if wrong else "PASS"} fluids: {a.cases - len(wrong)} of {a.cases} blocks equal, {faces} faces, {turned} turned by the flow')
    for n, count, got, theirs, quads in wrong[:3]:
        print(f' case {n}: java {count} port {got}', list(cubes[n * 54:n * 54 + 54]))
        for q in theirs: print('   java', [tuple(round(x, 3) for x in v) for v in q])
        for q in quads: print('   port', [tuple(round(x, 3) for x in v) for v in q])
    return failed > 0


if __name__ == '__main__':
    sys.exit(main())
