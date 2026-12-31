"""Flowing water and lava, scheduled updates, buckets and springs against
Minecraft 1.0's own classes.

The user's local 1.0 classes run in a real World (allocated without a client)
over 3x3 real Chunks: pools, ledges and pits, plants and doors, caves. The
port's whole program, compiled by NARMCC, runs the same operations as ARM code
(tests/fluids_fixture.tc). After every operation all blocks, metadata, sky
light, block light, height maps, World.rand, the dropped items, the bucket and
every pending update (time, order, place, block) must be equal.

Operations: World.tickUpdates for some ticks, setBlockWithNotify of fluids and
blocks near them, ItemBucket.onItemRightClick from a random eye and look,
updateTick of a fluid (the random tick) and WorldGenLiquids.

    python tests/test_fluids.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
from pathlib import Path
import argparse, collections, multiprocessing.pool, os, re, struct, sys, tempfile, zlib

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
sys.path.insert(0, str(HERE / 'tests'))
import mc10_recipe_table as table_tool
from player_arm import execute
from test_ticks import FLAGS, explain, run

OPS = ['ticks', 'set', 'bucket', 'random tick', 'spring', 'can place']

JAVA = r'''
package net.minecraft.src;
import java.io.*;import java.util.*;import java.lang.reflect.*;import java.util.concurrent.atomic.AtomicLong;
public class FluidsOracle{
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}}
 /* Light is worked out up to the edge, as the port does; updates need their 8 blocks. */
 static class W extends World{W(){super((ISaveHandler)null,null,(WorldSettings)null,null);}public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}
  /* 1.0 never lights beside an absent chunk. Made to, its queue fills up with
   * cells there, which keep no light and so queue each other forever, and drops
   * the rest. The six neighbors of such a cell look lit here: none is queued. */
  int ox,oy,oz,lit;
  public void updateLightByType(EnumSkyBlock s,int x,int y,int z){ox=x;oy=y;oz=z;lit=0;super.updateLightByType(s,x,y,z);}
  public int getSavedLightValue(EnumSkyBlock s,int x,int y,int z){if(lit>0){lit--;return 15;}return super.getSavedLightValue(s,x,y,z);}
  public void setLightValue(EnumSkyBlock s,int x,int y,int z,int v){super.setLightValue(s,x,y,z,v);
   if(v>0&&!chunkProvider.chunkExists(x>>4,z>>4)&&Math.abs(x-ox)+Math.abs(y-oy)+Math.abs(z-oz)<17)lit=6;}}
 static class Prov implements IChunkProvider{Map<Long,Chunk> m=new HashMap<Long,Chunk>();World w;Prov(World a){w=a;}
  static long k(int x,int z){return ((long)x<<32)|(z&0xffffffffL);}
  public boolean chunkExists(int x,int z){Chunk c=m.get(k(x,z));return c!=null&&!(c instanceof EmptyChunk);}
  public Chunk provideChunk(int x,int z){Chunk c=m.get(k(x,z));if(c==null){c=new EmptyChunk(w,new byte[32768],x,z);m.put(k(x,z),c);}return c;}
  public Chunk loadChunk(int x,int z){return provideChunk(x,z);}public void populate(IChunkProvider p,int x,int z){}
  public boolean saveChunks(boolean b,IProgressUpdate p){return true;}public boolean unload100OldestChunks(){return false;}public boolean canSave(){return false;}
  public String makeString(){return "";}public List func_40377_a(EnumCreatureType t,int x,int y,int z){return null;}public ChunkPosition func_40376_a(World a,String s,int x,int y,int z){return null;}}
 static sun.misc.Unsafe U;
 static Object alloc(Class c)throws Exception{return U.allocateInstance(c);}
 static Field field(Class c,String n)throws Exception{for(;c!=null;c=c.getSuperclass())try{Field f=c.getDeclaredField(n);f.setAccessible(true);return f;}catch(NoSuchFieldException e){}throw new Error(n);}
 static void set(Object o,String n,Object v)throws Exception{Field f=field(o.getClass(),n);long at=U.objectFieldOffset(f);
  if(v instanceof Integer)U.putInt(o,at,(Integer)v);else if(v instanceof Boolean)U.putBoolean(o,at,(Boolean)v);else if(v instanceof Float)U.putFloat(o,at,(Float)v);
  else if(v instanceof Long)U.putLong(o,at,(Long)v);else U.putObject(o,at,v);}
 static long seed(Random r)throws Exception{Field f=Random.class.getDeclaredField("seed");f.setAccessible(true);return ((AtomicLong)f.get(r)).get();}
 static World w;static Chunk[] cs=new Chunk[9];static int CX,CZ,BX,BZ;static Random g;
 static int id(int x,int y,int z){return w.getBlockId(x,y,z);}
 static void raw(int x,int y,int z,int id,int meta){if(y<0||y>127||x<BX-16||x>=BX+32||z<BZ-16||z>=BZ+32)return;
  Chunk c=w.getChunkFromChunkCoords(x>>4,z>>4);c.blocks[(x&15)<<11|(z&15)<<7|y]=(byte)id;c.data.setNibble(x&15,y,z&15,meta);}
 static int top(int x,int z){int y=127;while(y>0&&id(x,y,z)==0)y--;return y;}
 static int r(int n){return g.nextInt(n);}
 static void box(int x0,int y0,int z0,int x1,int y1,int z1,int id){for(int x=x0;x<=x1;x++)for(int y=y0;y<=y1;y++)for(int z=z0;z<=z1;z++)raw(x,y,z,id,0);}
 /* Nothing that burns (lava would light it) and nothing that falls. */
 static int[] plants={31,37,38,39,40,50,59,78,83,65,71,30,92,44,20,113,79,60,85};
 static void build(int kind){
  int x,y,z,i,k;
  for(x=BX-16;x<BX+32;x++)for(z=BZ-16;z<BZ+32;z++){int h=60+(int)(3*Math.sin(x*.3)+3*Math.cos(z*.25));
   for(y=0;y<h;y++)raw(x,y,z,y<h-3?1:3,0);raw(x,h,z,kind==1?1:2,0);}
  if(kind==0)for(i=0;i<9;i++){ /* pools on terrain */
   int a=BX-4+r(24),b=BZ-4+r(24),n=1+r(4),h=top(a,b),f=r(3)==0?11:9;box(a-n-1,h-3,b-n-1,a+n+1,h,b+n+1,1);box(a-n,h-1-r(2),b-n,a+n,h,b+n,f);box(a-n-1,h+1,b-n-1,a+n+1,h+6,b+n+1,0);}
  if(kind==1){ /* ledges, pits and walls */
   for(i=0;i<60;i++){int a=BX-8+r(32),b=BZ-8+r(32),h=top(a,b);k=r(4);
    if(k==0)box(a,h-r(6),b,a+r(3),h,b+r(3),0);else if(k==1)box(a,h+1,b,a+r(5),h+1+r(3),b+r(2),1);else if(k==2)box(a,h+3,b,a+r(6),h+3,b+r(6),1);else box(a,h+1,b,a,h+1+r(4),b+r(6),1);}}
  if(kind==2)for(i=0;i<140;i++){ /* plants, torches, doors, thin blocks */
   int a=BX-8+r(32),b=BZ-8+r(32),h=top(a,b),q=plants[r(plants.length)];if(id(a,h,b)!=2||h>66)continue;
   if(q==59)raw(a,h,b,60,7);if(q==81||q==39||q==40)raw(a,h,b,q==81?12:3,0);if(q==83){raw(a,h,b,3,0);raw(a+1,h,b,9,0);}
   if(q==65){raw(a+1,h+1,b,1,0);raw(a,h+1,b,65,4);}else if(q==71){raw(a,h,b,1,0);raw(a,h+1,b,71,r(4));raw(a,h+2,b,71,8);}
   else raw(a,h+1,b,q,q==50?5:q==59?r(8):q==31?1:q==78?r(3):0);}
  if(kind==3||kind==4){ /* caves: rooms, shafts and tunnels */
   for(i=0;i<34;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=12+r(40);k=r(4);
    if(k==0)box(a,h,b,a+2+r(7),h+1+r(4),b+2+r(7),0);else if(k==1)box(a,h,b,a+r(2),h+4+r(14),b+r(2),0);else if(k==2)box(a,h,b,a+4+r(9),h+r(3),b+r(2),0);else box(a,h,b,a+r(2),h+r(3),b+4+r(9),0);}
   for(i=0;i<8;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=12+r(40);if(id(a,h,b)==0){while(h>1&&id(a,h-1,b)==0)h--;raw(a,h,b,kind==4&&r(2)==0?11:9,0);}}}
 }
 static int[] fluids={8,9,10,11};static int[] placed={0,0,0,0,8,8,8,10,10,9,11,1,1,3,20,50,44,12*0+4,49,113};
 static boolean in(int[] a,int v){for(int i:a)if(i==v)return true;return false;}
 static int[] pick(int[] want){for(int t=0;t<9000;t++){int x=BX-6+r(28),z=BZ-6+r(28),y=10+r(62);if(in(want,id(x,y,z)))return new int[]{x,y,z};}return null;}
 static void state(OutputStream o)throws Exception{for(Chunk c:cs){o.write(c.blocks);o.write(c.data.data);o.write(c.skylightMap.data);o.write(c.blocklightMap.data);o.write(c.heightMap);}}
 public static void main(String[] a)throws Exception{
  Field u=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");u.setAccessible(true);U=(sun.misc.Unsafe)u.get(null);
  if(Block.stone.blockID!=1)throw new Error();Block.leaves.setGraphicsLevel(true);/* Fancy, as the port runs */
  int no=Integer.parseInt(a[0]),count=Integer.parseInt(a[1]),dump=Integer.parseInt(a[2]);String dir=a[3];
  g=new Random(no*7919L+5);int kind=no%5;long worldSeed=no*987654321L+77;
  w=(World)alloc(W.class);
  Object[] f={"field_35472_c",128,"field_35469_d",127,"field_35470_e",63,"field_35471_b",11,"field_35473_a",7,"loadedEntityList",new ArrayList(),"unloadedEntityList",new ArrayList(),
   "scheduledTickTreeSet",new TreeSet(),"scheduledTickSet",new HashSet(),"loadedTileEntityList",new ArrayList(),"addedTileEntityList",new ArrayList(),"entityRemoval",new ArrayList(),
   "playerEntities",new ArrayList(),"weatherEffects",new ArrayList(),"worldAccesses",new ArrayList(),"collidingBoundingBoxes",new ArrayList(),"field_1012_M",new ArrayList(),"lightUpdateBlockList",new int[32768],"rand",new Random()};
  for(int i=0;i<f.length;i+=2)set(w,(String)f[i],f[i+1]);
  WorldInfo info=(WorldInfo)alloc(WorldInfo.class);set(info,"randomSeed",worldSeed);set(w,"worldInfo",info);
  WorldProvider wp=(WorldProvider)alloc(WorldProviderSurface.class);set(wp,"worldObj",w);set(w,"worldProvider",wp);
  set(w,"chunkProvider",new Prov(w));set(wp,"worldChunkMgr",new WorldChunkManager(w));
  CX=3+no%4;CZ=-5-no%3;
  BX=CX*16;BZ=CZ*16;
  int n=0;for(int x=-1;x<=1;x++)for(int z=-1;z<=1;z++){Chunk c=new Chunk(w,new byte[32768],CX+x,CZ+z);cs[n++]=c;((Prov)w.chunkProvider).m.put(Prov.k(CX+x,CZ+z),c);}
  build(kind);
  for(Chunk c:cs)c.generateSkylightMap();
  for(int x=BX-16;x<BX+32;x++)for(int z=BZ-16;z<BZ+32;z++)for(int y=1;y<80;y++)if(id(x,y,z)!=0&&Block.lightValue[id(x,y,z)]>0)w.updateLightByType(EnumSkyBlock.Block,x,y,z);
  for(int x=BX-16;x<BX+32;x++)for(int z=BZ-16;z<BZ+32;z++)for(int y=8;y<74;y++)w.updateLightByType(EnumSkyBlock.Sky,x,y,z);
  P p=(P)alloc(P.class);set(p,"worldObj",w);set(p,"rand",new Random(7));set(p,"inventory",new InventoryPlayer(p));set(p,"foodStats",new FoodStats());set(p,"capabilities",new PlayerCapabilities());
  set(p,"boundingBox",AxisAlignedBB.getBoundingBox(1e6,1e6,1e6,1e6+1,1e6+1,1e6+1));set(p,"activePotionsMap",new HashMap());
  w.skylightSubtracted=0;p.yOffset=1.62F;
  int s1=g.nextInt();long now=1000+g.nextInt(100000);info.setWorldTime(now);w.rand.setSeed(s1&0xffffffffL);
  DataOutputStream o=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/start.bin")));
  for(int v:new int[]{CX,CZ,s1,0,(int)now,0,0,0})o.writeInt(v);state(o);o.close();
  DataOutputStream ops=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/ops.bin")));PrintWriter txt=new PrintWriter(dir+"/java.txt");
  int only=Integer.parseInt(a[4]);Field ts=field(World.class,"scheduledTickTreeSet");
  for(int i=0;i<count;i++){
   int q=r(100),op=q<45?0:q<70?1:q<88?2:q<94?3:4;if(kind>=3&&q>=60&&q<70)op=4;
   int x=0,y=0,z=0,it=0,e5=0,e6=0,e7=0;int[] c=null;
   if(op==0){x=1+r(r(4)==0?60:12);}
   else if(op==1){it=placed[r(placed.length)];c=r(3)!=0?pick(fluids):null;if(c==null)c=new int[]{BX-4+r(24),0,BZ-4+r(24)};if(c[1]==0)c[1]=top(c[0],c[2])+(it==0?0:1);else{c[0]+=r(3)-1;c[1]+=r(3)-1;c[2]+=r(3)-1;}x=c[0];y=c[1];z=c[2];}
   else if(op==2){it=325+r(3);c=it==325&&r(4)!=0?pick(fluids):null;int gx=BX-4+r(24),gz=BZ-4+r(24);if(c!=null){gx=c[0];gz=c[2];}
    int gy=c!=null?c[1]:top(gx,gz);x=gx*16+r(48)-16;z=gz*16+r(48)-16;y=(gy+1+r(3))*16+r(16);
    e5=r(1440)-720;e6=120+r(240);e7=r(6)==0?1:0;}
   else if(op==3){c=pick(fluids);if(c==null){op=0;x=5;}else{x=c[0];y=c[1];z=c[2];}}
   else{it=r(3)==0?10:8;c=null;for(int t=0;t<40000&&c==null;t++){int tx=BX-2+r(20),tz=BZ-2+r(20),h=6+r(56);
     if(id(tx,h,tz)>1||id(tx,h+1,tz)!=1||id(tx,h-1,tz)!=1)continue;int st=0,ai=0;int[] nb={id(tx-1,h,tz),id(tx+1,h,tz),id(tx,h,tz-1),id(tx,h,tz+1)};for(int m:nb){if(m==1)st++;if(m==0)ai++;}if(st==3&&ai==1)c=new int[]{tx,h,tz};}
    if(c==null){op=0;x=3;}else{x=c[0];y=c[1];z=c[2];}}
   for(int v:new int[]{op,x,y,z,it,e5,e6,e7})ops.writeInt(v);
   if(i>only)continue;
   boolean res=false;int st=0;w.loadedEntityList.clear();
   if(op==0)for(int t=0;t<x;t++){now++;info.setWorldTime(now);w.tickUpdates(false);}
   else if(op==1)res=w.setBlockWithNotify(x,y,z,it);
   else if(op==2){p.posX=p.prevPosX=x*.0625;p.posY=p.prevPosY=y*.0625;p.posZ=p.prevPosZ=z*.0625;p.rotationYaw=p.prevRotationYaw=e5*.25F;p.rotationPitch=p.prevRotationPitch=e6*.25F;
    p.capabilities.depleteBuckets=e7!=0;st=new ItemStack(it,1,0).useItemRightClick(w,p).itemID;}
   else if(op==3){int was=id(x,y,z);Block.blocksList[was].updateTick(w,x,y,z,w.rand);}
   else new WorldGenLiquids(it).generate(w,new Random(5),x,y,z);
   java.util.zip.CRC32 crc=new java.util.zip.CRC32();for(Chunk k:cs){crc.update(k.blocks);crc.update(k.data.data);crc.update(k.skylightMap.data);crc.update(k.blocklightMap.data);crc.update(k.heightMap);}
   StringBuilder b=new StringBuilder();b.append(res?1:0).append(' ').append(st).append(' ').append(seed(w.rand)).append(' ').append(crc.getValue()).append(" [");
   for(Object e:w.loadedEntityList){ItemStack t=((EntityItem)e).item;b.append(t.itemID+":"+t.getItemDamage()+":"+t.stackSize+" ");}
   java.util.zip.CRC32 q2=new java.util.zip.CRC32();int pend=0;
   for(Object e:(TreeSet)ts.get(w)){NextTickListEntry t=(NextTickListEntry)e;pend++;q2.update((((int)(t.scheduledTime-now))+","+(t.xCoord&65535)+","+t.yCoord+","+(t.zCoord&65535)+","+t.blockID+";").getBytes());}
   int[] nf=new int[4];for(Chunk k:cs)for(byte v:k.blocks)if(v>=8&&v<=11)nf[v-8]++;
   txt.println(b+"] "+pend+" "+q2.getValue()+" | "+op+" at "+x+","+y+","+z+" item "+it+" yaw "+e5*.25F+" pitch "+e6*.25F+" creative "+e7+" fluids "+Arrays.toString(nf).replace(" ",""));
   if(i==dump){DataOutputStream d=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/dump.bin")));state(d);d.close();}
  }
  ops.close();txt.close();
 }
}
'''


SORT_ITEMS = False
WORDS = 12  # of one falling block; tests/test_fire.py has longer records


def port(image, start, ops, count, expected):
    """Runs the ARM program; returns the first mismatch as (op, text, state)."""
    from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
    from unicorn.arm_const import UC_ARM_REG_R0
    found = {}

    def install(cpu, context):
        cpu.mem_map(0x5000000, 0x200000)
        cpu.mem_write(0x5000000, struct.pack('<9i', count, *struct.unpack('>8i', start[:32])))
        if (extra := start[32 + 9 * 82176:]):
            cpu.mem_write(0x5000024, struct.pack(f'<{len(extra) // 4}i', *struct.unpack(f'>{len(extra) // 4}i', extra)))
        cpu.mem_write(0x5010000, struct.pack(f'<{count * 8}i', *struct.unpack(f'>{count * 8}i', ops)))
        cpu.mem_write(0x5100000, start[32:])
        api = context + 0x100
        cpu.mem_write(context + 8, struct.pack('<I', api))
        entry = context + 0x1400
        cpu.mem_write(entry, b'\x70\x47')
        for slot in range(0, 0x100, 4):
            cpu.mem_write(api + slot, struct.pack('<I', entry | 1))
        # The service dispatcher, as in test_ticks.py.
        cpu.mem_write(context + 0x1500, struct.pack('<5H', 0x2912, 0xd001, 0x2000, 0x4770, 0xe17a))
        cpu.mem_write(api + 0x10, struct.pack('<I', context + 0x1501))
        cpu.hook_add(UC_HOOK_CODE, lambda uc, a, s, d: uc.reg_write(UC_ARM_REG_R0, 0), begin=entry, end=entry)

        def compare(uc, access, address, size, value, data):
            out = struct.unpack('<17i', uc.mem_read(0x5001000, 68))
            state = []
            for slot in range(9):
                for base, length in zip(out[1:6], (32768, 16384, 16384, 16384, 256)):
                    state.append(bytes(uc.mem_read(base + slot * length, length)))
            crc = 0
            for part in state:
                crc = zlib.crc32(part, crc)
            items = struct.unpack(f'<{out[16] * 3}i', uc.mem_read(0x5001000 + 68, out[16] * 12))
            if SORT_ITEMS:
                items = sum(sorted(items[i:i + 3] for i in range(0, len(items), 3)), ())
            raw = struct.unpack(f'<{out[14] * 4}i', uc.mem_read(0x5080000, out[14] * 16))
            text = ''.join('%d,%d,%d,%d,%d;' % (t, p & 0xffff, k & 255, p >> 16 & 0xffff, k >> 8)
                           for t, _, p, k in sorted(raw[i:i + 4] for i in range(0, len(raw), 4)))
            rand = (out[10] & 0xffffffff) | (out[11] & 0xffff) << 32
            line = f'{out[8]} {out[9]} {rand} {crc} [' + ''.join(
                '%d:%d:%d ' % items[i:i + 3] for i in range(0, len(items), 3)) + \
                f'] {out[14]} {zlib.crc32(text.encode())}'
            if out[15]:
                words = struct.unpack(f'<{out[15] * WORDS}i', uc.mem_read(0x5090000, out[15] * WORDS * 4))
                line += f' F{out[15]} ' + str(zlib.crc32(','.join(map(str, words)).encode()))
            if out[12] or out[13]:
                line += f' LOST {out[12]} STATE {out[13]}'
            if line != expected[value - 1] and 'at' not in found:
                found['at'] = (value - 1, line, b''.join(state), ','.join(map(str, words)) if out[15] else '')
                uc.emu_stop()
        cpu.hook_add(UC_HOOK_MEM_WRITE, compare, begin=0x5001000, end=0x5001003)

    try:
        execute(image, install, budget=90000000000)
    except AssertionError:
        if 'at' not in found:
            raise
    return found.get('at')


def entities(java, arm):
    """The records that differ, as numbers."""
    def rows(text):
        words = [int(w) for w in text.split(',')] if text else []
        return [[words[i]] + [round(struct.unpack('>d', struct.pack('>2i', *words[k:k + 2]))[0], 17) for k in range(i + 1, i + WORDS - 1, 2)]
                for i in range(0, len(words), WORDS)]
    a, b = rows(java), rows(arm)
    return ''.join(f'\n   {side} {i}: {row}' for side, mine, other in (('java', a, b), ('port', b, a))
                   for i, row in enumerate(mine) if i >= len(other) or other[i] != row)[:3000]


def main(java=JAVA, title='Fluids', flags=(), summary=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--compiler', type=Path, default=HERE.parents[2] / 'Compiler_For_NARM/narmcc.exe')
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--worlds', type=int, default=20)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--ops', type=int, default=60)
    ap.add_argument('--jobs', type=int, default=9)
    a = ap.parse_args()
    cp0 = os.pathsep.join([str(a.minecraft / 'minecraft/bin'), str(a.minecraft / '1.0.jar')])
    with tempfile.TemporaryDirectory(prefix='mc10-fluids-') as temp:
        temp = Path(temp)
        source = temp / 'net/minecraft/src/FluidsOracle.java'
        source.parent.mkdir(parents=True)
        source.write_text(java)
        run(['javac', '-nowarn', '-XDignore.symbol.file', '-cp', cp0, '-d', temp, source])
        image = temp / 'fluids.narm'
        run([a.compiler.resolve(), HERE / 'tests/fluids_fixture.tc', '-I', HERE, '-O3', '--legacy-float-literals',
             *FLAGS, *flags, '-o', image])

        def oracle(number, dump, only):
            work = temp / f'w{number}'
            work.mkdir(exist_ok=True)
            run(['java', '-Xmx512m', '-Xss64m', '-cp', str(temp) + os.pathsep + cp0, 'net.minecraft.src.FluidsOracle',
                 number, a.ops, dump, work, only])
            return work

        def check(number):
            work = oracle(number, -1, a.ops)
            lines = (work / 'java.txt').read_text().splitlines()
            start = (work / 'start.bin').read_bytes()
            bad = port(image, start, (work / 'ops.bin').read_bytes(), a.ops, [l.split(' | ')[0] for l in lines])
            kinds = collections.Counter()
            for l in lines[:bad[0] if bad else None]:
                f = l.split(' | ')[1].split()
                kinds[OPS[int(f[0])]] += 1
                fall = re.search(r' F(\d+) ', l)
                if fall:
                    kinds['(states with falling blocks)'] += 1
                    kinds['(falling blocks seen)'] += int(fall[1])
                if summary:
                    summary(l, kinds)
                items = re.search(r'\[(.*?)\]', l)[1]
                kinds['(dropped sand and gravel)'] += items.count('12:0:') + items.count('13:0:')
                kinds['(most pending updates)'] = max(kinds['(most pending updates)'], int(l.split('] ')[1].split()[0]))
            if not bad:
                return number, None, kinds
            oracle(number, bad[0], bad[0])
            cx, cz = struct.unpack('>2i', start[:8])
            detail = ''
            if (work / 'entities.txt').exists():
                detail = entities((work / 'entities.txt').read_text().splitlines()[bad[0]], bad[3])
            diff = sorted(explain((work / 'dump.bin').read_bytes(), bad[2], cx, cz), key=lambda d: not d.startswith(('block', 'meta')))
            return number, f'world {number} op {bad[0]}: {lines[bad[0]]}\n   port {bad[1]}\n   ' + '\n   '.join(diff[:12]) + f'\n   {len(diff)} differences' + detail, kinds

        total, failed, most = collections.Counter(), 0, 0
        with multiprocessing.pool.ThreadPool(a.jobs) as pool:
            for number, error, kinds in pool.imap_unordered(check, range(a.first, a.first + a.worlds)):
                most = max(most, kinds.pop('(most pending updates)', 0))
                total += kinds
                if error:
                    failed += 1
                    print('FAIL', error, flush=True)
        print(f'{sum(v for k, v in total.items() if k[0] != "(")} operations equal: ' + ', '.join(f'{k} {v}' for k, v in sorted(total.items())) +
              f'; up to {most} updates pending')
        print(title, 'against Minecraft 1.0:', 'FAIL' if failed else 'PASS', f'{a.worlds - failed}/{a.worlds} worlds')
        raise SystemExit(1 if failed else 0)


if __name__ == '__main__':
    main()
