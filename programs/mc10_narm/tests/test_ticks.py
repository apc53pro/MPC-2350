"""Block ticks, farming, doors and cake against Minecraft 1.0's own classes.

The user's local 1.0 classes run in a real World (allocated without a client)
over 3x3 real Chunks full of plants, trees, vines, farmland, ice and doors.
The port's whole program, compiled by NARMCC, runs the same operations as ARM
code (tests/ticks_fixture.tc). After every operation all blocks, metadata, sky
light, block light, height maps, both Random states, the used stack, the food
level and the dropped items must be equal.

Operations: updateTick of a block, Item.onItemUse (blocks, hoes, seeds, reeds,
cake, doors, bone meal), blockActivated, onBlockClicked, setBlockWithNotify
(neighbor reactions) and freezing/snowing of a column. Water is replaced by a
version that never flows, because fluids are not ported.

Each start is also ticked with only its middle chunk loaded: farmland, reeds,
vines and leaves on the border must not break for want of their neighbors.

    python tests/test_ticks.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
from pathlib import Path
import argparse, collections, multiprocessing.pool, os, struct, subprocess, sys, tempfile, zlib

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
sys.path.insert(0, str(HERE / 'tests'))
import mc10_recipe_table as table_tool
from player_arm import execute

FLAGS = ['-DMC10_INTERACTIVE=1', '-DMC10_PLAYER_FOUNDATION=1', '-DMC10_WORLD_SYSTEMS=1',
         '-DMC10_TILE_PROFILE=1', '-DMC10_NANO_GPU=1']
STATE = 9 * (32768 + 3 * 16384 + 256)
OPS = ['tick', 'use', 'activate', 'click', 'set', 'cold']

JAVA = r'''
package net.minecraft.src;
import java.io.*;import java.util.*;import java.lang.reflect.*;import java.util.concurrent.atomic.AtomicLong;
public class TicksOracle{
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}}
 static class Still extends BlockStationary{Still(int i){super(i,Material.water);}
  public void onNeighborBlockChange(World w,int x,int y,int z,int n){}public void onBlockAdded(World w,int x,int y,int z){}public void updateTick(World w,int x,int y,int z,Random r){}}
 static class Prov implements IChunkProvider{Map<Long,Chunk> m=new HashMap<Long,Chunk>();World w;Prov(World a){w=a;}
  static long k(int x,int z){return ((long)x<<32)|(z&0xffffffffL);}
  public boolean chunkExists(int x,int z){return true;}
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
 static void build(int kind){
  int x,y,z,i,j,k;
  for(x=BX-16;x<BX+32;x++)for(z=BZ-16;z<BZ+32;z++){int h=60+(int)(2*Math.sin(x*.3)+2*Math.cos(z*.25))+r(2);
   for(y=0;y<h;y++)raw(x,y,z,y<h-3?1:3,0);raw(x,h,z,r(4)==0?3:2,0);}
  int near=11; /* most things stand near the middle chunk */
  for(i=0;i<10;i++){int a=BX-6+r(28),b=BZ-6+r(28);int h=top(a,b);
   if(kind==0){ /* farms */
    for(x=a-2;x<=a+2;x++)for(z=b-2;z<=b+2;z++){for(y=h+1;y<h+6;y++)raw(x,y,z,0,0);raw(x,h,z,60,r(3)==0?0:r(8));raw(x,h-1,z,3,0);
     k=r(8);int c=i%3==0?104:i%3==1?105:59;if(k<5)raw(x,h+1,z,c,r(3)==0?7:r(8));if(k==7)raw(x,h+1,z,r(2)==0?86:103,0);}
    if(r(2)==0)raw(a,h,b,9,0);if(r(3)==0)raw(a+1,h+2,b,50,5);if(r(3)==0)for(x=a-2;x<=a+2;x++)for(z=b-2;z<=b+2;z++)raw(x,h+4,z,1,0);}
   else if(kind==1){ /* trees, some without their logs */
    boolean gone=r(2)==0;int m=r(3);for(y=h+1;y<h+6;y++)if(!gone||r(4)==0)raw(a,y,b,17,m);
    for(x=a-3;x<=a+3;x++)for(z=b-3;z<=b+3;z++)for(y=h+3;y<h+7;y++)if(id(x,y,z)==0&&r(6)!=0)raw(x,y,z,18,m|(r(4)!=0?8:0)|(r(9)==0?4:0));
    raw(a+4,h+1,b,6,r(3)|(r(3)!=0?8:0));raw(a+4,h,b,2,0);}
   else if(kind==2){ /* walls with vines, mushrooms below roofs, flowers */
    for(x=a-3;x<=a+3;x++)for(y=h+1;y<h+6;y++){raw(x,y,b,r(5)==0?20:1,0);if(r(3)!=0)raw(x,y,b+1,106,4);if(r(3)!=0)raw(x,y,b-1,106,1);if(r(8)==0)raw(x,y,b+2,106,r(16));}
    for(x=a-3;x<=a+3;x++)for(z=b-3;z<=b+3;z++){if(z<b)raw(x,h+6,z,1,0);k=r(12);int t=top(x,z);if(z<b)t=h;if(id(x,t+1,z)==0&&id(x,t,z)!=106)raw(x,t+1,z,k==0?39:k==1?40:k==2?37:k==3?38:k==4?31:k==5?6:0,k==4?1+r(2):k==5?r(3):0);}
    if(r(2)==0)raw(a,h,b+3,110,0);}
   else if(kind==3){ /* water, ice, snow, reeds, cactus, sand */
    for(x=a-3;x<=a+3;x++)for(z=b-3;z<=b+3;z++){for(y=h+1;y<h+5;y++)raw(x,y,z,0,0);k=r(10);
     raw(x,h,z,k<4?9:k<6?79:k<8?12:2,0);raw(x,h-1,z,1,0);if(k>=8&&r(2)==0)raw(x,h+1,z,78,0);
     if(k==6)for(j=1;j<=1+r(3);j++)raw(x,h+j,z,83,r(3)==0?15:r(16));if(k==7&&r(2)==0)for(j=1;j<=1+r(3);j++)raw(x,h+j,z,81,r(3)==0?15:r(16));}
    raw(a,h+1,b,50,5);raw(a,h,b,1,0);if(r(2)==0)raw(a+1,h+1,b+1,80,0);}
   else{ /* doors, gates, trapdoors, cake, plates of stone */
    for(x=a-3;x<=a+3;x++)for(z=b-3;z<=b+3;z++){raw(x,h,z,r(9)==0?60:1,0);for(y=h+1;y<h+5;y++)raw(x,y,z,0,0);k=r(9);
     if(k==0){int m=r(4),q=r(2)==0?64:71;raw(x,h,z,1,0);raw(x,h+1,z,q,m);raw(x,h+2,z,q,m+8);}
     if(k==1)raw(x,h+1,z,107,r(8));if(k==2)raw(x,h+1,z,92,r(6));if(k==3)raw(x,h+1,z,1,0);if(k==4){raw(x,h+1,z,1,0);raw(x+1,h+1,z,96,3|(r(2)*4));}
     if(k==5&&r(3)==0){raw(x,h+1,z,1,0);raw(x,h+2,z,1,0);}}}
  }
 }
 static int[] tickers={2,6,18,31,32,37,38,39,40,50,59,60,78,79,80,81,83,104,105,106,110};
 static int[] items={295,295,361,362,351,351,351,351,290,293,338,354,324,330,324,96,107,106,81,6,3,50,20,37,39,78,372,280};
 static int[] placed={0,0,0,0,1,3,2,20,50,17,18,60,12,85};
 static boolean in(int[] a,int v){for(int i:a)if(i==v)return true;return false;}
 static int[] pick(int[] want){for(int t=0;t<4000;t++){int x=BX-8+r(32),z=BZ-8+r(32),y=54+r(20);if(in(want,id(x,y,z)))return new int[]{x,y,z};}return null;}
 static void state(OutputStream o)throws Exception{for(Chunk c:cs){o.write(c.blocks);o.write(c.data.data);o.write(c.skylightMap.data);o.write(c.blocklightMap.data);o.write(c.heightMap);}}
 public static void main(String[] a)throws Exception{
  Field u=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");u.setAccessible(true);U=(sun.misc.Unsafe)u.get(null);
  if(Block.stone.blockID!=1)throw new Error();Block.leaves.setGraphicsLevel(true);/* Fancy, as the port runs */
  Block.blocksList[9]=null;boolean t9=Block.tickOnLoad[9];Still s=new Still(9);Block.lightOpacity[9]=3;s.setRequiresSelfNotify();
  Field ws=Block.class.getDeclaredField("waterStill");U.putObject(U.staticFieldBase(ws),U.staticFieldOffset(ws),s);
  int no=Integer.parseInt(a[0]),count=Integer.parseInt(a[1]),dump=Integer.parseInt(a[2]);String dir=a[3];
  g=new Random(no*7919L+5);int kind=no%5;long worldSeed=no*987654321L+77;
  w=(World)alloc(World.class);
  Object[] f={"field_35472_c",128,"field_35469_d",127,"field_35470_e",63,"field_35471_b",11,"field_35473_a",7,"loadedEntityList",new ArrayList(),"unloadedEntityList",new ArrayList(),
   "scheduledTickTreeSet",new TreeSet(),"scheduledTickSet",new HashSet(),"loadedTileEntityList",new ArrayList(),"addedTileEntityList",new ArrayList(),"entityRemoval",new ArrayList(),
   "playerEntities",new ArrayList(),"weatherEffects",new ArrayList(),"worldAccesses",new ArrayList(),"collidingBoundingBoxes",new ArrayList(),"field_1012_M",new ArrayList(),"lightUpdateBlockList",new int[32768],"rand",new Random()};
  for(int i=0;i<f.length;i+=2)set(w,(String)f[i],f[i+1]);
  WorldInfo info=(WorldInfo)alloc(WorldInfo.class);set(info,"randomSeed",worldSeed);set(w,"worldInfo",info);
  WorldProvider wp=(WorldProvider)alloc(WorldProviderSurface.class);set(wp,"worldObj",w);set(w,"worldProvider",wp);
  set(w,"chunkProvider",new Prov(w));set(wp,"worldChunkMgr",new WorldChunkManager(w));
  CX=3+no%4;CZ=-5-no%3;
  if(kind==3)for(int q=0;q<4000;q++){int x=g.nextInt(400)-200,z=g.nextInt(400)-200;if(w.getWorldChunkManager().func_35554_b(x*16+8,64,z*16+8)<.12F){CX=x;CZ=z;break;}}
  BX=CX*16;BZ=CZ*16;
  int n=0;for(int x=-1;x<=1;x++)for(int z=-1;z<=1;z++){Chunk c=new Chunk(w,new byte[32768],CX+x,CZ+z);cs[n++]=c;((Prov)w.chunkProvider).m.put(Prov.k(CX+x,CZ+z),c);}
  build(kind);
  for(Chunk c:cs)c.generateSkylightMap();
  for(int x=BX-16;x<BX+32;x++)for(int z=BZ-16;z<BZ+32;z++)for(int y=50;y<80;y++)if(id(x,y,z)!=0&&Block.lightValue[id(x,y,z)]>0)w.updateLightByType(EnumSkyBlock.Block,x,y,z);
  for(int x=BX-16;x<BX+32;x++)for(int z=BZ-16;z<BZ+32;z++)for(int y=52;y<74;y++)w.updateLightByType(EnumSkyBlock.Sky,x,y,z);
  P p=(P)alloc(P.class);set(p,"worldObj",w);set(p,"rand",new Random(7));set(p,"inventory",new InventoryPlayer(p));set(p,"foodStats",new FoodStats());set(p,"capabilities",new PlayerCapabilities());
  set(p,"boundingBox",AxisAlignedBB.getBoundingBox(1e6,1e6,1e6,1e6+1,1e6+1,1e6+1));set(p,"activePotionsMap",new HashMap());
  int rain=g.nextInt(2),dark=g.nextInt(3)==0?11:0;w.skylightSubtracted=dark;set(w,"rainingStrength",(float)rain);set(w,"prevRainingStrength",(float)rain);
  int s1=g.nextInt(),s2=g.nextInt();w.rand.setSeed(s1&0xffffffffL);Item.itemRand=new Random(s2&0xffffffffL);
  DataOutputStream o=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/start.bin")));
  for(int v:new int[]{CX,CZ,(int)worldSeed,(int)(worldSeed>>32),s1,s2,rain,dark})o.writeInt(v);state(o);o.close();
  DataOutputStream ops=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/ops.bin")));PrintWriter txt=new PrintWriter(dir+"/java.txt");
  int only=Integer.parseInt(a[4]);
  for(int i=0;i<count;i++){
   int op,q=r(100);op=q<55?0:q<75?1:q<82?2:q<85?3:q<95?4:5;if(kind==3&&q>=40&&q<55)op=5;if(kind==4&&q<40)op=r(2)==0?1:2;
   int[] c=null;int it=0,dmg=0,side=0,yaw=r(2880)-1440;
   if(op==0){int one=tickers[r(tickers.length)];c=r(2)==0?pick(new int[]{one}):null;if(c==null)c=pick(tickers);}
   else if(op==1){it=items[r(items.length)];if(it==351)dmg=r(8)==0?4:15;int[] on=it==351?new int[]{2,6,39,40,59,104,105}:it==295||it==361||it==362?new int[]{60}:new int[]{1,2,3,12,60,17,20,106,78};
    if(it==351&&r(2)==0)on=new int[]{6,39,40};c=pick(on);side=r(3)!=0?1:r(6);if((it==96||it==106)&&r(4)!=0)side=2+r(4);if(it==6)dmg=r(3);}
   else if(op==2)c=pick(new int[]{64,71,96,107,92});else if(op==3)c=pick(new int[]{64,96,92,73,1});
   else if(op==4){it=placed[r(placed.length)];c=r(2)==0?pick(new int[]{64,71,96,107,92,106,17,18,60,59,3,1,2,83,81,12}):pick(tickers);if(c!=null&&r(3)==0)c[1]--;}
   else c=new int[]{BX-8+r(32),0,BZ-8+r(32)};
   if(c==null){op=5;it=0;c=new int[]{BX+r(16),0,BZ+r(16)};}
   int x=c[0],y=c[1],z=c[2];for(int v:new int[]{op,x,y,z,it,dmg,side,yaw})ops.writeInt(v);
   int was=id(x,y,z),wm=w.getBlockMetadata(x,y,z);
   if(i<=only){
   p.rotationYaw=yaw*.25F;p.getFoodStats().setFoodLevel(10);p.getFoodStats().setFoodSaturationLevel(0);
   ItemStack st=it>0&&op==1?new ItemStack(it,5,dmg):null;boolean res=false;w.loadedEntityList.clear();
   if(op==0)Block.blocksList[was].updateTick(w,x,y,z,w.rand);
   else if(op==1)res=st.getItem().onItemUse(st,p,w,x,y,z,side);
   else if(op==2){if(was!=0)res=Block.blocksList[was].blockActivated(w,x,y,z,p);}
   else if(op==3){if(was!=0)Block.blocksList[was].onBlockClicked(w,x,y,z,p);}
   else if(op==4)res=w.setBlockWithNotify(x,y,z,it);
   else{int top=w.func_35461_e(x,z);if(w.func_40481_q(x,top-1,z))w.setBlockWithNotify(x,top-1,z,79);if(w.isRaining()&&w.func_40478_r(x,top,z))w.setBlockWithNotify(x,top,z,78);}
   java.util.zip.CRC32 crc=new java.util.zip.CRC32();for(Chunk k:cs){crc.update(k.blocks);crc.update(k.data.data);crc.update(k.skylightMap.data);crc.update(k.blocklightMap.data);crc.update(k.heightMap);}
   StringBuilder b=new StringBuilder();b.append(op==1||op==2||op==4?(res?1:0):0).append(' ').append(st==null?0:st.stackSize).append(' ').append(st==null?0:st.getItemDamage()).append(' ').append(p.getFoodStats().getFoodLevel());
   b.append(' ').append(seed(w.rand)).append(' ').append(seed(Item.itemRand)).append(' ').append(crc.getValue()).append(" [");
   for(Object e:w.loadedEntityList){ItemStack t=((EntityItem)e).item;b.append(t.itemID+":"+t.getItemDamage()+":"+t.stackSize+" ");}
   txt.println(b+"] | "+op+" at "+x+","+y+","+z+" block "+was+":"+wm+" item "+it+":"+dmg+" side "+side+" yaw "+yaw*.25F);
   if(i==dump){DataOutputStream d=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/dump.bin")));state(d);d.close();}}
  }
  ops.close();txt.close();
 }
}
'''


def run(command):
    result = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f'{command[0]} failed:\n{result.stdout[-2000:]}{result.stderr[-3000:]}')
    return result.stdout


def port(image, start, ops, count, expected, edge=0):
    """Runs the ARM program; returns the first mismatch as (op, text, state)."""
    from unicorn import UC_HOOK_MEM_WRITE
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_PC, UC_ARM_REG_LR
    from unicorn import UC_HOOK_CODE
    head = struct.unpack('>8i', start[:32])
    found = {}

    def install(cpu, context):
        cpu.mem_map(0x5000000, 0x200000)
        cpu.mem_write(0x5000000, struct.pack('<10i', count, *head, edge))
        cpu.mem_write(0x5010000, struct.pack(f'<{count * 8}i', *struct.unpack(f'>{count * 8}i', ops)))
        cpu.mem_write(0x5100000, start[32:])
        api = context + 0x100
        cpu.mem_write(context + 8, struct.pack('<I', api))
        entry = context + 0x1400
        cpu.mem_write(entry, b'\x70\x47')
        for slot in range(0, 0x100, 4):
            cpu.mem_write(api + slot, struct.pack('<I', entry | 1))
        # The service dispatcher: 0x12 (double math) goes to the handler of
        # native_numeric_probe, anything else returns 0.
        cpu.mem_write(context + 0x1500, struct.pack('<5H', 0x2912, 0xd001, 0x2000, 0x4770, 0xe17a))
        cpu.mem_write(api + 0x10, struct.pack('<I', context + 0x1501))
        cpu.hook_add(UC_HOOK_CODE, lambda uc, a, s, d: uc.reg_write(UC_ARM_REG_R0, 0), begin=entry, end=entry)

        found['cpu'] = cpu

        def compare(uc, access, address, size, value, data):
            out = struct.unpack('<17i', uc.mem_read(0x5001000, 68))
            arrays, state = out[1:6], []
            for slot in range(9):
                for base, length in zip(arrays, (32768, 16384, 16384, 16384, 256)):
                    state.append(bytes(uc.mem_read(base + slot * length, length)))
            crc = 0
            for part in state:
                crc = zlib.crc32(part, crc)
            rand = [(out[i] & 0xffffffff) | (out[i + 1] & 0xffff) << 32 for i in (12, 14)]
            items = struct.unpack(f'<{out[16] * 3}i', uc.mem_read(0x5001000 + 68, out[16] * 12))
            text = f'{out[8]} {out[9]} {out[10]} {out[11]} {rand[0]} {rand[1]} {crc} [' + ''.join(
                '%d:%d:%d ' % items[i:i + 3] for i in range(0, len(items), 3)) + ']'
            if text != expected[value - 1] and 'at' not in found:
                found['at'] = (value - 1, text, b''.join(state))
                uc.emu_stop()
        cpu.hook_add(UC_HOOK_MEM_WRITE, compare, begin=0x5001000, end=0x5001003)

    try:
        execute(image, install, budget=40000000000)
    except AssertionError:
        if 'at' not in found:
            raise
    if edge:
        return struct.unpack('<10i', found['cpu'].mem_read(0x5001000 + 32, 40))
    return found.get('at')


def explain(java, arm, cx, cz):
    names, lines = ('block', 'meta', 'sky', 'light', 'height'), []
    for slot in range(9):
        at = slot * (STATE // 9)
        for name, length in zip(names, (32768, 16384, 16384, 16384, 256)):
            for i in range(length):
                j, k = java[at + i], arm[at + i]
                if j == k:
                    continue
                x, z = (cx - 1 + slot // 3) * 16, (cz - 1 + slot % 3) * 16
                if name == 'height':
                    lines.append(f'height at {x + (i & 15)},{z + (i >> 4)}: java {j} port {k}'); continue
                for half in ((0,) if name == 'block' else (0, 1)):
                    n = i if name == 'block' else i * 2 + half
                    a, b = (j, k) if name == 'block' else ((j >> half * 4) & 15, (k >> half * 4) & 15)
                    if a != b:
                        lines.append(f'{name} at {x + (n >> 11)},{n & 127},{z + (n >> 7 & 15)}: java {a} port {b}')
            at += length
    return lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--compiler', type=Path, default=HERE.parents[2] / 'Compiler_For_NARM/narmcc.exe')
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--worlds', type=int, default=15)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--ops', type=int, default=300)
    ap.add_argument('--jobs', type=int, default=6)
    a = ap.parse_args()
    cp0 = os.pathsep.join([str(a.minecraft / 'minecraft/bin'), str(a.minecraft / '1.0.jar')])
    with tempfile.TemporaryDirectory(prefix='mc10-ticks-') as temp:
        temp = Path(temp)
        source = temp / 'net/minecraft/src/TicksOracle.java'
        source.parent.mkdir(parents=True)
        source.write_text(JAVA)
        run(['javac', '-nowarn', '-XDignore.symbol.file', '-cp', cp0, '-d', temp, source])
        image = temp / 'ticks.narm'
        run([a.compiler.resolve(), HERE / 'tests/ticks_fixture.tc', '-I', HERE, '-O3', '--legacy-float-literals',
             *FLAGS, '-o', image])

        def oracle(number, dump, only):
            work = temp / f'w{number}'
            work.mkdir(exist_ok=True)
            run(['java', '-Xmx256m', '-cp', str(temp) + os.pathsep + cp0, 'net.minecraft.src.TicksOracle',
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
                kinds[OPS[int(f[0])] + (' ' + (f[4].split(':')[0] if f[0] in '023' else f[6].split(':')[0]) if f[0] in '01234' else '')] += 1
            if not bad:
                if number % 20 < 4:  # the same start with its neighbors missing
                    counts = port(image, start, b'', 0, [], 12)
                    old, new = counts[:5], counts[5:]
                    edge.update(dict(zip(('farmland', 'reeds', 'vines', 'leaves'), old)))
                    lost = [max(0, o - n) for o, n in zip(old, new)]
                    lost[0] = max(0, lost[0] - max(0, new[4] - old[4]))
                    if any(lost[:4]):
                        return number, f'world {number}: blocks lost at the edge of the window: {old} -> {new}', kinds
                return number, None, kinds
            oracle(number, bad[0], bad[0])
            cx, cz = struct.unpack('>2i', start[:8])
            diff = explain((work / 'dump.bin').read_bytes(), bad[2], cx, cz)
            return number, f'world {number} op {bad[0]}: {lines[bad[0]]}\n   port {bad[1]}\n   ' + '\n   '.join(diff[:12]) + f'\n   {len(diff)} differences', kinds

        total, failed, edge = collections.Counter(), 0, collections.Counter()
        with multiprocessing.pool.ThreadPool(a.jobs) as pool:
            for number, error, kinds in pool.imap_unordered(check, range(a.first, a.first + a.worlds)):
                total += kinds
                if error:
                    failed += 1
                    print('FAIL', error, flush=True)
        print(f'{sum(total.values())} operations equal: ' + ', '.join(f'{k} {v}' for k, v in sorted(total.items())))
        print('Blocks kept at the edge of the window:', dict(edge))
        print('Block ticks against Minecraft 1.0:', 'FAIL' if failed else 'PASS', f'{a.worlds - failed}/{a.worlds} worlds')
        raise SystemExit(1 if failed else 0)


if __name__ == '__main__':
    main()
