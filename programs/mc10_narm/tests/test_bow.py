"""Bows and arrows, beds and sleep, sword blocking and bottles against
Minecraft 1.0's own ItemBow, EntityArrow, BlockBed, ItemBed, EntityPlayer,
ItemGlassBottle, BlockCauldron and ItemPotion.

The runner, the world and the comparison are those of tests/test_fluids.py.
After every operation each arrow (position, speed, both rotations, the block it
is stuck in, its timers) and the player (health, position, speed, box, the
way of the last blow, sleep, spawn point, inventory) must be equal as bits,
besides all blocks, metadata, light, pending updates and dropped items.

Operations: ticks (EntityArrow.onUpdate for every arrow, then the scheduled
updates), setBlockWithNotify, often of the block an arrow is stuck in, a bow
let go after some ticks, a click on a bed by day or night, a bed placed, the
player put in an arrow's way (half the time behind a sword), sleep, arrows
picked up, arrows saved and read again, and a bottle on water or a cauldron.

EntityArrow.nextGaussian uses Java's logarithm; both sides use the port's
approximation here. The numbers 1.0 draws from it for sounds and smoke are given
back. EntityPlayer.onUpdate cannot run without a client, so its
twenty lines about sleep and World.tick's about the night are copied below.

    python tests/test_bow.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
import re
import test_fluids
from test_falling import patch

J = test_fluids.JAVA
J = patch(J, 'public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}}', r'''
 static int said;
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}
  public void addChatMessage(String s){said=s.equals("tile.bed.occupied")?1:s.equals("tile.bed.noSleep")?2:3;}
  public void onItemPickup(Entity e,int n){}
  public void dropPlayerItemWithRandomChoice(ItemStack s,boolean b){if(s!=null)w.entityJoinedWorld(new EntityItem(w,posX,posY,posZ,s));}}
 /* One Random for every arrow, with the port's nextGaussian. */
 static class R extends Random{long a,b;R(long s){super(s);}
  boolean have;float next;
  public float nextFloat(){try{b=a;a=seed(this);}catch(Exception e){throw new Error(e);}return super.nextFloat();}
  long c,d;public double nextDouble(){try{d=c;c=seed(this);}catch(Exception e){throw new Error(e);}return (double)super.nextFloat();}
  void smoke(){setSeed(d^0x5DEECE66DL);}
  void back(int n){setSeed((n==1?a:b)^0x5DEECE66DL);}
  static float ln(float v){int q=Float.floatToRawIntBits(v),e=((q>>23)&255)-127;float m=Float.intBitsToFloat(q&0x7fffff|0x3f800000),t=(m-1.0F)/(m+1.0F),u=t*t;
   return (float)e*.6931472F+2.0F*t*(1.0F+u*(1.0F/3.0F+u*(.2F+u*(1.0F/7.0F+u/9.0F))));}
  public double nextGaussian(){if(have){have=false;return next;}float x,y,s;do{x=2.0F*super.nextFloat()-1.0F;y=2.0F*super.nextFloat()-1.0F;s=x*x+y*y;}while(s>=1.0F||s==0.0F);
   float m=MathHelper.sqrt_float(-2.0F*ln(s)/s);next=y*m;have=true;return x*m;}}
 static R er;static float force;''')
J = patch(J, 'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}', r'''public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}
  public void playSoundAtEntity(Entity e,String s,float v,float p){if(s.equals("random.bowhit"))er.back(1);if(s.equals("random.pop"))er.back(2);}
  /* Lava turned to stone smokes at Math.random(), which is er here. */
  public void spawnParticle(String s,double x,double y,double z,double a,double b,double c){if(s.equals("largesmoke"))er.smoke();}
  public boolean entityJoinedWorld(Entity e){if(e instanceof EntityArrow&&((EntityArrow)e).shootingEntity!=null)try{set(e,"rand",er);
     float a=e.rotationYaw,b=e.rotationPitch;EntityArrow q=(EntityArrow)e;a=P0.rotationYaw;b=P0.rotationPitch;
     q.setArrowHeading((double)(-MathHelper.sin(a/180.0F*(float)Math.PI)*MathHelper.cos(b/180.0F*(float)Math.PI)),(double)(-MathHelper.sin(b/180.0F*(float)Math.PI)),
      (double)(MathHelper.cos(a/180.0F*(float)Math.PI)*MathHelper.cos(b/180.0F*(float)Math.PI)),force*2.0F*1.5F,1.0F);
    }catch(Exception x){throw new Error(x);}return super.entityJoinedWorld(e);}''')
J = patch(J, ' static World w;', ''' static P P0;static World w;
 static void put(StringBuilder b,double... d){for(double v:d){long l=Double.doubleToRawLongBits(v+0.0);b.append(","+(int)(l>>32)+","+(int)l);}}
 static void move(Entity e){int nx=MathHelper.floor_double(e.posX/16.0D),ny=MathHelper.floor_double(e.posY/16.0D),nz=MathHelper.floor_double(e.posZ/16.0D);
  if(nx!=e.chunkCoordX||ny!=e.chunkCoordY||nz!=e.chunkCoordZ||!e.addedToChunk){if(e.addedToChunk)w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntityAtIndex(e,e.chunkCoordY);w.getChunkFromChunkCoords(nx,nz).addEntity(e);}}
 static void bury(){for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e.isDead){k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}}
 static List<EntityArrow> arrows(){List<EntityArrow> l=new ArrayList<EntityArrow>();for(Object e:w.loadedEntityList)if(e instanceof EntityArrow)l.add((EntityArrow)e);return l;}
 static void stand(double x,double y,double z){P0.setPosition(x,y,z);P0.prevPosX=x;P0.prevPosY=y;P0.prevPosZ=z;P0.motionX=P0.motionY=P0.motionZ=0;}
 static int held(int op,int it,int n){return op==2?261:op==3?0:op==4?355:op==9?374:0;}''')
J = patch(J, '  if(kind==0)for(i=0;i<9;i++)', '''  int[] odd={85,113,107,44,53,67,60,88,81,78,20,96,101,102,65,30,54,26,117,118,92};
  for(i=0;i<90;i++){int a=BX-8+r(32),b=BZ-8+r(32),h=top(a,b),q=odd[r(odd.length)];if(h>70||q==26)continue;
   raw(a,h+1,b,q,q==118?r(4):q==65?2+r(4):q==96?r(8):q==107?r(8):q==78?r(8):q==53||q==67?r(4):0);if(r(3)==0&&(q==85||q==102||q==44))raw(a+1,h+1,b,q,0);}
  for(i=0;i<14;i++){int a=BX-4+r(24),b=BZ-4+r(24),h=top(a,b)+1,d=r(4);int[] m={0,1,-1,0,0,-1,1,0};if(h>72)continue;
   box(a-1,h-1,b-1,a+1,h-1,b+1,1);box(a-1,h,b-1,a+1,h+1,b+1,0);if(r(4)==0)box(a-1,h,b-1,a+1,h,b+1,1);
   raw(a,h,b,26,d);raw(a+m[d*2],h,b+m[d*2+1],26,d+8+(r(4)==0?4:0));}
  for(i=0;i<30;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=top(a,b);if(h<70)box(a,h+1,b,a+r(2),h+1+r(6),b+r(2),1);}
  if(kind==0)for(i=0;i<9;i++)''')
start = J.index('  for(int i=0;i<count;i++){')
end = J.index('  ops.close();txt.close();')
J = J[:start] + r'''
  P0=p;er=new R(s1*31L&0xffffffffL);PrintWriter ent=new PrintWriter(dir+"/entities.txt");w.playerEntities.add(p);w.difficultySetting=no&3;
  Field holder=Class.forName("java.lang.Math$RandomNumberGeneratorHolder").getDeclaredField("randomNumberGenerator");U.putObject(U.staticFieldBase(holder),U.staticFieldOffset(holder),er);
  DataWatcher dw=new DataWatcher();dw.addObject(0,Byte.valueOf((byte)0));dw.addObject(1,Short.valueOf((short)300));set(p,"dataWatcher",dw);Method en=EntityPlayer.class.getDeclaredMethod("entityInit");en.setAccessible(true);en.invoke(p);
  set(p,"entityId",-7);/* Entity.equals */set(p,"heartsHalvesLife",20);set(p,"username","Player");p.width=.6F;p.height=1.8F;stand(BX+8.5,90,BZ+8.5);w.getChunkFromChunkCoords(CX,CZ).addEntity(p);
  for(int i=0;i<4;i++){EntityTNTPrimed t=new EntityTNTPrimed(w,BX+r(16)+.5,top(BX+8,BZ+8)+3+r(4)+.5,BZ+r(16)+.5);w.entityJoinedWorld(t);}
  List<EntityTNTPrimed> tl=new ArrayList<EntityTNTPrimed>();for(Object e:w.loadedEntityList)if(e instanceof EntityTNTPrimed)tl.add((EntityTNTPrimed)e);
  DataOutputStream tn=new DataOutputStream(new FileOutputStream(dir+"/start.bin",true));for(EntityTNTPrimed t:tl){tn.writeInt((int)Math.floor(t.posX));tn.writeInt((int)Math.floor(t.posY));tn.writeInt((int)Math.floor(t.posZ));}tn.close();
  Method wake=World.class.getDeclaredMethod("wakeUpAllPlayers");wake.setAccessible(true);
  Field timer=field(EntityPlayer.class,"sleepTimer"),spawn=field(EntityPlayer.class,"playerSpawnCoordinate"),first=field(Entity.class,"firstUpdate");
  Field fg=field(EntityArrow.class,"ticksInGround"),fa=field(EntityArrow.class,"ticksInAir"),tx=field(EntityArrow.class,"xTile"),ty=field(EntityArrow.class,"yTile"),tz=field(EntityArrow.class,"zTile"),
   it0=field(EntityArrow.class,"inTile"),id0=field(EntityArrow.class,"inData"),ig=field(EntityArrow.class,"inGround");
  int hits=0,stuck=0;
  for(int i=0;i<count;i++){
   List<EntityArrow> al=arrows();
   int q=r(100),op=q<38?0:q<48?1:q<66?2:q<74?3:q<79?4:q<87?5:q<92?6:q<95?7:q<97?8:9;
   int x=0,y=0,z=0,it=0,e5=0,e6=0,e7=(no%6==5?1:0)|(r(2)==0?2:0);int[] c=null;EntityArrow some=al.isEmpty()?null:al.get(r(al.size()));
   if(some==null&&(op==5||op==7||op==8))op=2;
   if(op==0)x=1+r(r(4)==0?50:9);
   else if(op==1){it=new int[]{0,0,0,1,5,85,44,9,30}[r(9)];
    if(some!=null&&some.ticksExisted>0&&r(4)!=0&&tx.getInt(some)>=BX-15&&tx.getInt(some)<BX+31&&tz.getInt(some)>=BZ-15&&tz.getInt(some)<BZ+31&&ty.getInt(some)>0)c=new int[]{tx.getInt(some),ty.getInt(some),tz.getInt(some)};
    else c=pick(r(2)==0?new int[]{26}:new int[]{1,2,85,44});if(c==null)c=new int[]{BX,60,BZ};x=c[0];y=c[1];z=c[2];}
   else if(op==2){x=(BX+r(16))*16+r(16);z=(BZ+r(16))*16+r(16);y=(top(x>>4,z>>4)+2+r(5))*16+r(16);if(kind>=3&&r(2)==0)y=(14+r(40))*16;
    e5=r(1440)-720;e6=(r(4)==0?-90:-25)+r(r(3)==0?116:60);it=r(4)==0?r(6):3+r(30);e6*=4;}
   else if(op==3){c=pick(new int[]{26});if(c==null){op=0;x=3;}else{x=c[0];y=c[1];z=c[2];it=r(4)!=0?11:0;e5=(r(7)==0?r(90)-45:r(60)-30);e6=r(60)-30;}}
   else if(op==4){x=BX-4+r(24);z=BZ-4+r(24);y=top(x,z);it=r(8)==0?r(6):1;e5=r(1440)-720;}
   else if(op==5){double k=r(9)*.25;x=(int)Math.floor((some.posX+some.motionX*k)*16)+r(9)-4;y=(int)Math.floor((some.posY+some.motionY*k)*16)+r(20);z=(int)Math.floor((some.posZ+some.motionZ*k)*16)+r(9)-4;
    if(x<(BX-9)*16||x>(BX+25)*16||z<(BZ-9)*16||z>(BZ+25)*16||y>100*16||y<32){op=0;x=2;y=z=0;}}
   else if(op==6){x=1+r(r(2)==0?120:12);it=r(6)==0?0:11;}
   else if(op==7){x=(int)Math.floor(some.posX*16);y=(int)Math.floor(some.posY*16)+26-r(12);z=(int)Math.floor(some.posZ*16)+r(20)-10;
    if(x<(BX-9)*16||x>(BX+25)*16||z<(BZ-9)*16||z>(BZ+25)*16||y>100*16||y<32){op=0;x=2;y=z=0;}}
   else if(op==9){it=1+2*r(2);c=pick(r(3)==0?new int[]{118}:new int[]{9,8});if(c==null){op=0;x=1;}else{x=c[0];y=c[1];z=c[2];if(id(x,y,z)!=118){e5=r(1440)-720;e6=(20+r(70))*4;x=x*16+r(32)-8;y=y*16+r(40);z=z*16+r(32)-8;}else e6=9999;}}
   for(int v:new int[]{op,x,y,z,it,e5,e6,e7})ops.writeInt(v);
   if(i>only)continue;
   boolean res=false;int st=0;said=0;
   for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e instanceof EntityItem){k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
   set(p,"health",1000);p.heartsLife=0;p.capabilities.depleteBuckets=p.capabilities.disableDamage=(e7&1)!=0;
   Arrays.fill(p.inventory.mainInventory,null);p.inventory.currentItem=0;p.clearItemInUse();
   ItemStack s=op==2?new ItemStack(Item.bow,1,0):op==4?new ItemStack(Item.bed,1,0):op==9?new ItemStack(Item.glassBottle,it,0):new ItemStack(Item.swordSteel,1,0);
   p.inventory.mainInventory[0]=s;if(op==2&&it!=0)p.inventory.mainInventory[9]=new ItemStack(Item.arrow,1+i%3,0);
   if((op==0||op==5)&&(e7&2)!=0)p.setItemInUse(s,72000);
   if((op==2||op==4||op==5||op==7||op==9)&&p.isPlayerSleeping())p.wakeUpPlayer(true,true,false);
   if(op==0)for(int t=0;t<x;t++){
     for(int k=0;k<w.loadedEntityList.size();k++){Entity e=(Entity)w.loadedEntityList.get(k);if(e.isDead||!(e instanceof EntityArrow))continue;
      int ex=MathHelper.floor_double(e.posX),ez=MathHelper.floor_double(e.posZ);if(!w.checkChunksExist(ex-5,0,ez-5,ex+5,0,ez+5))continue;
      first.setBoolean(e,true);boolean g0=ig.getBoolean(e);double h0=p.getEntityHealth();e.ticksExisted++;((EntityArrow)e).onUpdate();if(!g0&&ig.getBoolean(e))stuck++;if(p.getEntityHealth()<h0)hits++;if(!e.isDead)move(e);}
     bury();now++;info.setWorldTime(now);w.tickUpdates(false);}
   else if(op==1)res=w.setBlockWithNotify(x,y,z,it);
   else if(op==2){stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));move(p);p.rotationYaw=p.prevRotationYaw=e5*.25F;p.rotationPitch=p.prevRotationPitch=e6*.25F;
    force=it/20.0F;force=(force*force+force*2.0F)/3.0F;if(force>1)force=1;Item.bow.onPlayerStoppedUsing(s,w,p,72000-it);st=s.getItemDamage();}
   else if(op==3){w.skylightSubtracted=it;if(!p.isPlayerSleeping()){stand((double)((x*16+e5*2)*.0625F),(double)((y*16+16+e6)*.0625F),(double)((z*16+e5)*.0625F));move(p);}
    res=Block.bed.blockActivated(w,x,y,z,p);move(p);}
   else if(op==4){p.rotationYaw=e5*.25F;res=Item.bed.onItemUse(s,p,w,x,y,z,it);if(s.stackSize<=0)p.inventory.mainInventory[0]=null;}
   else if(op==5){stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));move(p);}
   else if(op==6){w.skylightSubtracted=it;for(int t=0;t<x;t++){
     if(p.isPlayerSleeping()){timer.setInt(p,timer.getInt(p)+1);if(timer.getInt(p)>100)timer.setInt(p,100);
      if(w.getBlockId(p.bedChunkCoordinates.posX,p.bedChunkCoordinates.posY,p.bedChunkCoordinates.posZ)!=26)p.wakeUpPlayer(true,true,false);else if(w.isDaytime())p.wakeUpPlayer(false,true,true);}
     else if(timer.getInt(p)>0){timer.setInt(p,timer.getInt(p)+1);if(timer.getInt(p)>=110)timer.setInt(p,0);}
     if(w.isAllPlayersFullyAsleep()){long l=info.getWorldTime()+24000L;info.setWorldTime(l-l%24000L);wake.invoke(w);}
     now=info.getWorldTime()+1;info.setWorldTime(now);}move(p);}
   else if(op==7){stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));move(p);List l=w.getEntitiesWithinAABBExcludingEntity(p,p.boundingBox.expand(1.0D,0.0D,1.0D));
    for(EntityArrow e:arrows())if(l.contains(e))e.onCollideWithPlayer(p);bury();}
   else if(op==8){List<Entity> l=new ArrayList<Entity>();for(EntityArrow e:arrows()){NBTTagCompound n1=new NBTTagCompound();e.writeToNBT(n1);EntityArrow m=new EntityArrow(w);m.readFromNBT(n1);set(m,"rand",er);l.add(m);e.setEntityDead();}
    bury();for(Entity e:l)w.entityJoinedWorld(e);}
   else{if(e6==9999)res=Block.cauldron.blockActivated(w,x,y,z,p);
    else{stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));move(p);p.rotationYaw=p.prevRotationYaw=e5*.25F;p.rotationPitch=p.prevRotationPitch=e6*.25F;
     p.inventory.mainInventory[0]=s.useItemRightClick(w,p);}}
   for(int k=0;k<36;k++)if(p.inventory.mainInventory[k]!=null&&p.inventory.mainInventory[k].stackSize<=0)p.inventory.mainInventory[k]=null;
   if(op==3||op==6)st=said;
   java.util.zip.CRC32 crc=new java.util.zip.CRC32();for(Chunk k:cs){crc.update(k.blocks);crc.update(k.data.data);crc.update(k.skylightMap.data);crc.update(k.blocklightMap.data);crc.update(k.heightMap);}
   StringBuilder b=new StringBuilder();b.append(res?1:0).append(' ').append(st).append(' ').append(seed(er)).append(' ').append(crc.getValue()).append(" [");
   List<int[]> li=new ArrayList<int[]>();for(Object v:w.loadedEntityList)if(v instanceof EntityItem&&!((Entity)v).isDead){ItemStack t=((EntityItem)v).item;li.add(new int[]{t.itemID,t.getItemDamage(),t.stackSize});}
   Collections.sort(li,new Comparator<int[]>(){public int compare(int[] m,int[] n){return m[0]!=n[0]?m[0]-n[0]:m[1]!=n[1]?m[1]-n[1]:m[2]-n[2];}});
   for(int[] t:li)b.append(t[0]+":"+t[1]+":"+t[2]+" ");
   java.util.zip.CRC32 q2=new java.util.zip.CRC32();int pend=0;
   for(Object e:(TreeSet)ts.get(w)){NextTickListEntry t=(NextTickListEntry)e;pend++;q2.update((((int)(t.scheduledTime-now))+","+(t.xCoord&65535)+","+t.yCoord+","+(t.zCoord&65535)+","+t.blockID+";").getBytes());}
   StringBuilder fb=new StringBuilder();int fn=0;
   for(EntityArrow e:arrows()){if(fn++>0)fb.append(",");fb.append(fg.getInt(e));int g0=ig.getBoolean(e)?1:0;
    put(fb,e.posX,e.posY,e.posZ,e.motionX,e.motionY,e.motionZ,e.rotationYaw,e.rotationPitch,e.prevRotationYaw,e.prevRotationPitch,tx.getInt(e),ty.getInt(e),tz.getInt(e),it0.getInt(e)*16+id0.getInt(e),
     e.arrowShake+100*g0+1000*(e.arrowCritical?1:0)+2000*(e.shootingEntity!=null?1:0)+4000*(e.doesArrowBelongToPlayer?1:0),fa.getInt(e));}
   if(fn++>0)fb.append(",");fb.append(p.getEntityHealth());long inv=0;for(int k=0;k<36;k++){ItemStack t=p.inventory.mainInventory[k];if(t!=null)inv+=(long)(k+1)*(t.itemID*64+t.stackSize)+t.getItemDamage()*100000L;}
   ChunkCoordinates sp=(ChunkCoordinates)spawn.get(p);AxisAlignedBB bb=p.boundingBox;
   put(fb,p.posX,p.posY,p.posZ,p.motionX,p.motionY,p.motionZ,bb.minX,bb.minY,bb.minZ,bb.maxX,bb.maxY,bb.maxZ,p.attackedAtYaw,timer.getInt(p)+(p.isPlayerSleeping()?1000:0),sp==null?0:sp.posX*1048576.0+sp.posZ*1024.0+sp.posY,inv);
   java.util.zip.CRC32 fc=new java.util.zip.CRC32();fc.update(fb.toString().getBytes());ent.println(fb);
   txt.println(b+"] "+pend+" "+q2.getValue()+" F"+fn+" "+fc.getValue()+" | "+op+" at "+x+","+y+","+z+" item "+it+" e5 "+e5+" e6 "+e6+" flags "+e7+" arrows "+(fn-1)+" stuck "+stuck+" hits "+hits+" asleep "+(p.isPlayerSleeping()?1:0)+" spawn "+(sp==null?0:1));hits=stuck=0;
   if(i==dump){DataOutputStream d=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/dump.bin")));state(d);d.close();}
  }
  ent.close();
''' + J[end:]
# The lit blocks of TNT, which only are in the way here, follow the world in start.bin.
J = patch(J, 'for(int v:new int[]{CX,CZ,s1,0,(int)now,0,0,0})', 'for(int v:new int[]{CX,CZ,s1,0,(int)now,no&3,0,0})')

test_fluids.WORDS = 33
test_fluids.SORT_ITEMS = True
test_fluids.OPS = ['ticks', 'set', 'bow', 'bed', 'place bed', 'in the way', 'sleep', 'pick up', 'save and load', 'bottle']


def summary(line, kinds):
    f = re.search(r'arrows (\d+) stuck (\d+) hits (\d+) asleep (\d) spawn (\d)', line)
    kinds['(arrows that got stuck)'] += int(f[2])
    kinds['(arrows that hurt)'] += int(f[3])
    kinds['(states asleep)'] += int(f[4])
    kinds['(states with a bed spawn)'] += int(f[5])


if __name__ == '__main__':
    test_fluids.main(J, 'Bows, beds and bottles', ['-DBOW_TEST=1'], summary)
