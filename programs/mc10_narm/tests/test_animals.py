"""Pigs, sheep, cows and chickens against Minecraft 1.0's own EntityPig,
EntitySheep, EntityCow, EntityChicken, Pathfinder and SpawnerAnimals.

The runner, the world and the comparison are those of tests/test_fluids.py.
After every operation each animal (position, speed, box, rotations, limbs,
timers, target, the length of its way, wool, saddle, wings, egg), the player
(position, speed, box, what is ridden, inventory), all three Randoms, all
blocks, light and dropped items must be equal as bits.

Operations: ticks (every animal's onUpdate, then the scheduled updates),
setBlockWithNotify near an animal, a new animal, the player put beside or far
from one with or without wheat, blows with tools and fists, clicks with wheat,
shears, dye, a saddle and a bucket, whether a block may be placed, what the
crosshair is on, everything saved and read again, and the animals of a new
chunk (SpawnerAnimals.func_35957_a).

The numbers 1.0 draws from an animal's Random for sounds and particles are
given back. The rows of a tick around EntityPlayer.onUpdate, which cannot run
without a client, and EntityRenderer.getMouseOver are copied below. Orbs of
experience are not ported and left out.

    python tests/test_animals.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
import re
import test_fluids
from test_falling import patch

J = test_fluids.JAVA
J = patch(J, 'public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}}', r'''
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}public void addStat(StatBase s,int n){}
  public void onItemPickup(Entity e,int n){}public void onCriticalHit(Entity e){}public void func_40183_c(Entity e){}
  public void onUpdate(){crowd();}
  void crowd(){for(Object o:w.getEntitiesWithinAABBExcludingEntity(this,boundingBox.expand((double)0.2F,0.0D,(double)0.2F)))if(((Entity)o).canBePushed())((Entity)o).applyEntityCollision(this);}
  public void dropPlayerItemWithRandomChoice(ItemStack s,boolean b){}}
 /* A Random that can give numbers back. */
 static class R extends Random{long s;long[] h;int n;R(long v){super(v);}
  public void setSeed(long v){if(h==null)h=new long[1024];s=(v^0x5DEECE66DL)&((1L<<48)-1);}
  protected int next(int bits){h[n++&1023]=s;s=(s*0x5DEECE66DL+0xBL)&((1L<<48)-1);return (int)(s>>>(48-bits));}
  public double nextDouble(){return (double)nextFloat();}
  public double nextGaussian(){return 0;}
  /* EntityLiving.updatePotionEffects draws one every tick for its bubbles. */
  public boolean nextBoolean(){boolean v=super.nextBoolean();if(new Throwable().getStackTrace()[1].getMethodName().equals("updatePotionEffects"))back(1);return v;}
  void back(int k){if(k>0){n-=k;s=h[n&1023];}}}
 static R er,mr;static P P0;static int splashes,hurt=-1;static boolean loading;
 static void adopt(Entity e){try{set(e,"rand",er);if(!loading){e.prevRotationYaw=e.rotationYaw;e.prevRotationPitch=e.rotationPitch;}if(e instanceof EntityChicken)((EntityChicken)e).timeUntilNextEgg=er.nextInt(6000)+6000;}catch(Exception x){throw new Error(x);}}''')
J = patch(J, 'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}', r'''public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}
  public void setEntityState(Entity e,byte b){if(b==2)hurt=mr.n;}
  public void playSoundAtEntity(Entity e,String s,float v,float p){
   if(s.startsWith("mob.")||s.equals("random.fizz")||s.equals("random.splash"))er.back(2);
   if(s.equals("damage.hurtflesh")){mr.back(2);hurt=-1;}
   if(s.equals("random.splash"))splashes=(int)Math.ceil(1.0F+e.width*20.0F);
   if(hurt>=0&&s.startsWith("mob.")){if(mr.n==hurt+1)mr.back(1);hurt=-1;}}
  public void spawnParticle(String s,double x,double y,double z,double a,double b,double c){
   if(s.equals("bubble")){if(splashes>0){splashes--;er.back(3);}else er.back(6);}
   /* Smoke of lava meeting water: Math.random, no Random of an entity. */
   if(s.equals("largesmoke"))mr.back(2);
   if(s.equals("splash"))er.back(2);if(s.equals("heart")||s.equals("explode"))er.back(3);}
  public boolean entityJoinedWorld(Entity e){if(e instanceof EntityXPOrb)return false;
   if(e instanceof EntityLiving){mr.back(4);if(!(e instanceof EntityPig||e instanceof EntitySheep||e instanceof EntityCow&&e.getClass()==EntityCow.class||e instanceof EntityChicken))return false;adopt(e);}
   return super.entityJoinedWorld(e);}
  public List getEntitiesWithinAABBExcludingEntity(Entity n,AxisAlignedBB b){List l=new ArrayList();
   if(n!=P0&&P0.boundingBox.intersectsWith(b))l.add(P0);for(Object o:loadedEntityList)if(o!=n&&((Entity)o).boundingBox.intersectsWith(b))l.add(o);return l;}
  public List getEntitiesWithinAABB(Class k,AxisAlignedBB b){List l=new ArrayList();
   if(k.isInstance(P0)&&P0.boundingBox.intersectsWith(b))l.add(P0);for(Object o:loadedEntityList)if(k.isInstance(o)&&((Entity)o).boundingBox.intersectsWith(b))l.add(o);return l;}''')
J = patch(J, ' static World w;', ''' static World w;
 static void put(StringBuilder b,double... d){for(double v:d){long l=Double.doubleToRawLongBits(v+0.0);b.append(","+(int)(l>>32)+","+(int)l);}}
 static List<EntityAnimal> animals(){List<EntityAnimal> l=new ArrayList<EntityAnimal>();for(Object e:w.loadedEntityList)if(e instanceof EntityAnimal)l.add((EntityAnimal)e);return l;}
 static void stand(double x,double y,double z){P0.setPosition(x,y,z);P0.prevPosX=x;P0.prevPosY=y;P0.prevPosZ=z;P0.motionX=P0.motionY=P0.motionZ=0;}
 static int places(PathEntity e){try{int h=0;for(PathPoint q:(PathPoint[])field(PathEntity.class,"points").get(e))h=(h*31+(q.xCoord&15)+(q.yCoord&127)*16+(q.zCoord&15)*2048)%9973;return h;}catch(Exception x){throw new Error(x);}}
 static EntityAnimal make(int k){EntityAnimal a=k==90?new EntityPig(w):k==91?new EntitySheep(w):k==92?new EntityCow(w):new EntityChicken(w);return a;}
 /* EntityRenderer.getMouseOver: 0 nothing, -1 a block, else the animal */
 static int over(double reach,boolean extended){
  Vec3D var6=P0.getPosition(1.0F);MovingObjectPosition m=P0.rayTrace(reach,1.0F);double var2=reach,var4=reach;if(m!=null)var4=m.hitVec.distanceTo(var6);
  if(extended)var2=6.0D;else{if(var4>3.0D)var4=3.0D;var2=var4;}
  Vec3D var7=P0.getLook(1.0F),var8=var6.addVector(var7.xCoord*var2,var7.yCoord*var2,var7.zCoord*var2);Entity hit=null;double var11=0;
  for(Object o:w.getEntitiesWithinAABBExcludingEntity(P0,P0.boundingBox.addCoord(var7.xCoord*var2,var7.yCoord*var2,var7.zCoord*var2).expand(1,1,1))){Entity e=(Entity)o;
   if(!e.canBeCollidedWith())continue;float q=e.getCollisionBorderSize();AxisAlignedBB b=e.boundingBox.expand((double)q,(double)q,(double)q);MovingObjectPosition t=b.func_1169_a(var6,var8);
   if(b.isVecInside(var6)){if(0.0D<var11||var11==0.0D){hit=e;var11=0;}}
   else if(t!=null){double d=var6.distanceTo(t.hitVec);if(d<var11||var11==0.0D){hit=e;var11=d;}}}
  return hit!=null?1+animals().indexOf(hit):m!=null?-1:0;}''')
J = patch(J, '  if(kind==0)for(i=0;i<9;i++)', '''  int[] odd={85,113,44,53,60,88,81,30,79,96,64,20,65,107};
  for(i=0;i<70;i++){int a=BX-7+r(30),b=BZ-7+r(30),h=top(a,b),q=odd[r(odd.length)];if(h>70)continue;
   if(q==64){raw(a,h+1,b,64,r(4)+(r(2)*4));raw(a,h+2,b,64,8);continue;}
   raw(a,h+1,b,q,q==65?2+r(4):q==96?r(8):q==107?r(8):q==53?r(4):0);if(r(3)==0&&(q==85||q==44||q==60))raw(a+1,h+1,b,q,0);}
  for(i=0;i<3;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=top(a,b);if(h<70){raw(a,h,b,87,0);raw(a,h+1,b,51,0);}}
  for(i=0;i<20;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=top(a,b);if(h<70)box(a,h+1,b,a+r(3),h+1+r(3),b+r(3),1);}
  if(kind==0)for(i=0;i<9;i++)''')
# A wall all around: 1.0 finds air where no chunk is, the port nothing.
J = patch(J, '  for(Chunk c:cs)c.generateSkylightMap();', '''  box(BX-9,0,BZ-9,BX+24,99,BZ-9,1);box(BX-9,0,BZ+24,BX+24,99,BZ+24,1);box(BX-9,0,BZ-9,BX-9,99,BZ+24,1);box(BX+24,0,BZ-9,BX+24,99,BZ+24,1);
  Method lt=WorldProvider.class.getDeclaredMethod("generateLightBrightnessTable");lt.setAccessible(true);set(wp,"lightBrightnessTable",new float[16]);lt.invoke(wp);
  for(Chunk c:cs)c.generateSkylightMap();''')
start = J.index('  for(int i=0;i<count;i++){')
end = J.index('  ops.close();txt.close();')
J = J[:start] + r'''
  P0=p;er=new R(s1*31L&0xffffffffL);mr=new R(s1*37L&0xffffffffL);set(p,"rand",mr);PrintWriter ent=new PrintWriter(dir+"/entities.txt");w.playerEntities.add(p);w.difficultySetting=1;
  Field holder=Class.forName("java.lang.Math$RandomNumberGeneratorHolder").getDeclaredField("randomNumberGenerator");U.putObject(U.staticFieldBase(holder),U.staticFieldOffset(holder),mr);
  DataWatcher dw=new DataWatcher();dw.addObject(0,Byte.valueOf((byte)0));dw.addObject(1,Short.valueOf((short)300));set(p,"dataWatcher",dw);Method en=EntityPlayer.class.getDeclaredMethod("entityInit");en.setAccessible(true);en.invoke(p);
  set(p,"entityId",-7);set(p,"heartsHalvesLife",20);set(p,"username","Player");p.width=.6F;p.height=1.8F;p.preventEntitySpawning=true;stand(BX+8.5,90,BZ+8.5);
  Class A=EntityAnimal.class,L=EntityLiving.class,C=EntityCreature.class,E=Entity.class;
  Field love=field(A,"field_39004_a"),lc=field(A,"field_39005_b"),path=field(C,"pathToEntity"),to=field(C,"entityToAttack"),ha=field(C,"hasAttacked"),fl=field(C,"fleeingTick"),pi=field(PathEntity.class,"pathIndex"),
   last=field(L,"naturalArmorRating"),talk=field(L,"livingSoundTime"),jd=field(L,"field_39003_d"),ct=field(L,"currentTarget"),nt=field(L,"numTicksToChaseTarget"),age=field(L,"entityAge"),
   ms=field(L,"moveStrafing"),mf=field(L,"moveForward"),ry=field(L,"randomYawVelocity"),ij=field(L,"isJumping"),hp=field(L,"health"),xp=field(L,"field_34905_c"),
   fire=field(E,"fire"),iw=field(E,"inWater"),web=field(E,"isInWeb"),ns=field(E,"nextStepDistance");
  int[] eggs={90,91,92,93},hold={0,267,268,269,272,273,279,280,276,359,258},give={296,296,296,359,359,351,351,329,329,325,0,280};
  int born=0,died=0,most=0;
  for(int i=0;i<count;i++){
   List<EntityAnimal> al=animals();
   int q=r(100),op=i<4?2:q<40?0:q<48?1:q<56?2:q<64?3:q<72?4:q<85?5:q<89?6:q<94?7:q<97?8:9;
   int x=0,y=0,z=0,it=0,e5=0,e6=0,e7=0;int[] c=null;EntityAnimal some=al.isEmpty()?null:al.get(r(al.size()));
   if(some==null&&(op==1||op==3||op==4||op==5||op==6||op==7||op==8))op=2;
   if(op==2&&al.size()>=16)op=0;if(op==9&&(al.size()>8||i<8))op=0;
   int sx=some==null?0:MathHelper.floor_double(some.posX),sy=some==null?0:MathHelper.floor_double(some.posY),sz=some==null?0:MathHelper.floor_double(some.posZ);
   if(op==0){x=1+r(r(4)==0?160:24);if(no%7==6&&r(6)==0)x=500;it=r(3)==0?0:r(4)==0?280:296;}
   else if(op==1){it=new int[]{0,0,1,1,9,11,81,30,88,85,79,44,12*0+20}[r(13)];x=sx+r(3)-1;y=Math.max(1,sy+r(4)-1);z=sz+r(3)-1;if(r(8)==0){x=sx;z=sz;y=sy;}}
   else if(op==2){x=BX-7+r(30);z=BZ-7+r(30);y=top(x,z)+1+(r(5)==0?r(9):0);if(kind>=3&&r(2)==0){c=null;for(int t=0;t<900&&c==null;t++){int h=12+r(40);int tx=BX-6+r(28),tz=BZ-6+r(28);if(id(tx,h,tz)==0&&id(tx,h+1,tz)==0)c=new int[]{tx,h,tz};}if(c!=null){x=c[0];y=c[1];z=c[2];}}
    it=eggs[some!=null&&r(2)==0?(some instanceof EntityPig?0:some instanceof EntitySheep?1:some instanceof EntityCow?2:3):r(4)];if(some!=null&&r(2)==0&&sy<90){x=sx+r(5)-2;z=sz+r(5)-2;y=sy+r(2);}
    x=Math.max(BX-8,Math.min(BX+23,x));z=Math.max(BZ-8,Math.min(BZ+23,z));
    e5=r(1440)-720;e6=r(4);e7=(r(4)==0?1:0)|r(16)<<4;}
   else if(op==3){int far=r(5);if(far==0){x=(BX+8+70*(r(2)*2-1))*16;y=(60+r(40))*16;z=(BZ+8)*16;}else if(far==1){x=(BX-8+r(32))*16;z=(BZ-8+r(32))*16;y=(top(x>>4,z>>4)+1)*16+26;}
    else{x=(int)Math.floor(some.posX*16)+r(80)-40;z=(int)Math.floor(some.posZ*16)+r(80)-40;y=(int)Math.floor(some.posY*16)+26+r(12)-2;}}
   else if(op==7&&i<=only&&p.ridingEntity!=null&&r(3)!=0){x=y=z=0;e5=r(1440)-720;e6=r(361);e7=2+r(2);}
   else if(op==4||op==5||op==7){x=al.indexOf(some);it=op==4?hold[r(hold.length)]:op==5?give[r(give.length)]:0;e5=it==351?r(16):it>0&&it<360?r(20):0;e6=r(64);
    if(op==5&&some instanceof EntityPig&&((EntityPig)some).getSaddled()&&r(2)==0)it=0;
    if(op==7){e5=r(1440)-720;e6=r(720)-360;double k=1+r(24)*.125,an=r(360)*Math.PI/180;y=(int)Math.floor((some.posY+some.height*.5+k*(r(9)-4)*.1)*16);z=(int)Math.floor((some.posZ+k*Math.sin(an))*16);x=(int)Math.floor((some.posX+k*Math.cos(an))*16);
     if(r(6)!=0){double ddx=some.posX-x/16.0,ddy=some.posY+some.height*.5-y/16.0,ddz=some.posZ-z/16.0;e5=(int)(4*(Math.atan2(ddz,ddx)*180/Math.PI-90))+r(41)-20;e6=(int)(-4*Math.atan2(ddy,Math.sqrt(ddx*ddx+ddz*ddz))*180/Math.PI)+r(31)-15;}e7=r(2);}}
   else if(op==6){it=new int[]{1,44,85,50,81,65}[r(6)];x=sx+r(5)-2;y=sy+r(3)-1;z=sz+r(5)-2;}
   else if(op==9){x=r(2);z=r(2);it=new int[]{1,3,4,5,6,2,12}[r(7)];e5=r(1<<30);}
   for(int v:new int[]{op,x,y,z,it,e5,e6,e7})ops.writeInt(v);
   if(i>only)continue;
   int res=0,st=0;
   for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e instanceof EntityItem){k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
   set(p,"health",1000);p.heartsLife=0;p.capabilities.depleteBuckets=p.capabilities.disableDamage=false;p.fallDistance=0;p.onGround=true;set(p,"inWater",false);p.setSprinting(false);
   Arrays.fill(p.inventory.mainInventory,null);p.inventory.currentItem=0;
   if((op==0||op==4||op==5)&&it!=0)p.inventory.mainInventory[0]=new ItemStack(it,it==296||it==351||it==329||it==325&&(e6&1)!=0?1+i%3:1,op==0?0:e5);
   if(op==0)for(int t=0;t<x;t++){
     if(p.ridingEntity!=null&&(p.ridingEntity.isDead||p.ridingEntity.riddenByEntity!=p)){p.ridingEntity.riddenByEntity=null;p.ridingEntity=null;}
     if(p.ridingEntity==null)p.onUpdate();
     int had=animals().size();
     for(int k=0;k<w.loadedEntityList.size();k++){Entity e=(Entity)w.loadedEntityList.get(k);if(e.isDead||!(e instanceof EntityAnimal))continue;
      int ex=MathHelper.floor_double(e.posX),ez=MathHelper.floor_double(e.posZ);if(!w.checkChunksExist(ex-3,0,ez-3,ex+3,0,ez+3))continue;
      if(((EntityLiving)e).deathTime==19)xp.setInt(e,0);splashes=0;hurt=-1;e.onUpdate();
      if(e.riddenByEntity!=null){if(e.riddenByEntity.ridingEntity==e)p.updateRidden();else{e.riddenByEntity.ridingEntity=null;e.riddenByEntity=null;}}
      if(e.isDead){died++;w.loadedEntityList.remove(k--);w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
     born+=Math.max(0,animals().size()-had);
     for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e.isDead){if(e instanceof EntityAnimal)died++;k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
     now++;info.setWorldTime(now);w.tickUpdates(false);}
   else if(op==1)res=w.setBlockWithNotify(x,y,z,it)?1:0;
   else if(op==2){EntityAnimal m=make(it);m.setLocationAndAngles(x+.5,y,z+.5,e5*.25F,0);w.entityJoinedWorld(m);
     if(e6==1)m.func_40142_a_(-24000+(e7>>4)*1500);if(e6==2)m.func_40142_a_(6000);if(e6==3)love.setInt(m,600);
     if(m instanceof EntityPig)((EntityPig)m).setSaddled((e7&1)!=0);if(m instanceof EntitySheep){((EntitySheep)m).setSheared((e7&1)!=0);((EntitySheep)m).setFleeceColor(e7>>4);}}
   else if(op==3){if(p.ridingEntity!=null)p.mountEntity(null);stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));}
   else if(op==4){EntityAnimal m=al.get(x);if(p.ridingEntity==m)p.mountEntity(null);p.rotationYaw=(e6*7)%360-180;p.fallDistance=(e6&3)==0?.5F:0;p.onGround=(e6&3)!=0;if((e6&12)==0)p.setSprinting(true);hurt=-1;splashes=0;
     p.attackTargetEntityWithCurrentItem(m);st=p.isSprinting()?1:0;}
   else if(op==5){hurt=-1;p.useCurrentItemOnEntity(al.get(x));}
   else if(op==6)res=w.canBlockBePlacedAt(it,x,y,z,false,1)?1:0;
   else if(op==7){if((e7&2)==0){if(p.ridingEntity!=null)p.mountEntity(null);stand((double)(x*.0625F),(double)(y*.0625F),(double)(z*.0625F));}p.rotationYaw=p.prevRotationYaw=e5*.25F;p.rotationPitch=p.prevRotationPitch=e6*.25F;res=over((e7&1)!=0?5.0D:4.0D,(e7&1)!=0);}
   else if(op==8){if(p.ridingEntity!=null)p.mountEntity(null);List<Entity> l=new ArrayList<Entity>();for(EntityAnimal e:al){NBTTagCompound n1=new NBTTagCompound();if(!e.addEntityID(n1))throw new Error();Entity m=EntityList.createEntityFromNBT(n1,w);l.add(m);e.setEntityDead();}
     w.loadedEntityList.removeAll(al);loading=true;for(Entity e:l)w.entityJoinedWorld(e);loading=false;}
   else{BiomeGenBase bg=BiomeGenBase.biomeList[it];SpawnerAnimals.func_35957_a(w,bg,BX-8+x*16,BZ-8+z*16,16,16,new Random(e5));}
   for(int k=0;k<36;k++)if(p.inventory.mainInventory[k]!=null&&p.inventory.mainInventory[k].stackSize<=0)p.inventory.mainInventory[k]=null;
   java.util.zip.CRC32 crc=new java.util.zip.CRC32();for(Chunk k:cs){crc.update(k.blocks);crc.update(k.data.data);crc.update(k.skylightMap.data);crc.update(k.blocklightMap.data);crc.update(k.heightMap);}
   StringBuilder b=new StringBuilder();b.append(res).append(' ').append(st).append(' ').append(er.s).append(' ').append(crc.getValue()).append(" [");
   List<int[]> li=new ArrayList<int[]>();for(Object v:w.loadedEntityList)if(v instanceof EntityItem&&!((Entity)v).isDead){ItemStack t=((EntityItem)v).item;li.add(new int[]{t.itemID,t.getItemDamage(),t.stackSize});}
   Collections.sort(li,new Comparator<int[]>(){public int compare(int[] m,int[] n){return m[0]!=n[0]?m[0]-n[0]:m[1]!=n[1]?m[1]-n[1]:m[2]-n[2];}});
   for(int[] t:li)b.append(t[0]+":"+t[1]+":"+t[2]+" ");
   java.util.zip.CRC32 q2=new java.util.zip.CRC32();int pend=0;
   for(Object e:(TreeSet)ts.get(w)){NextTickListEntry t=(NextTickListEntry)e;pend++;q2.update((((int)(t.scheduledTime-now))+","+(t.xCoord&65535)+","+t.yCoord+","+(t.zCoord&65535)+","+t.blockID+";").getBytes());}
   StringBuilder fb=new StringBuilder();int fn=0,walking=0;al=animals();most=Math.max(most,al.size());
   for(EntityAnimal e:al){if(fn++>0)fb.append(",");int k=e instanceof EntityPig?90:e instanceof EntitySheep?91:e instanceof EntityCow?92:93;fb.append(hp.getInt(e)*100+k);AxisAlignedBB bb=e.boundingBox;
    PathEntity pe=(PathEntity)path.get(e);if(pe!=null)walking++;Object t=to.get(e);EntityChicken h=k==93?(EntityChicken)e:null;
    put(fb,e.posX,e.posY,e.posZ,e.motionX,e.motionY,e.motionZ,bb.minX,bb.minY,bb.maxY,bb.maxZ,e.rotationYaw,e.rotationPitch,e.prevRotationYaw,e.prevRotationPitch,e.renderYawOffset,e.prevRenderYawOffset,
     e.field_705_Q,e.field_704_R,e.field_703_S,e.fallDistance,e.ySize,e.distanceWalkedModified,ms.getFloat(e),mf.getFloat(e),ry.getFloat(e),fire.getInt(e),e.func_41001_Z(),
     e.heartsLife+100*last.getInt(e)+10000*e.hurtTime+1000000*e.deathTime,talk.getInt(e)+1000+10000*jd.getInt(e)+1000000*(nt.getInt(e)+1),fl.getInt(e)+100*lc.getInt(e)+10000*love.getInt(e),e.func_40146_g(),
     (ij.getBoolean(e)?1:0)+(ct.get(e)!=null?2:0)+(ha.getBoolean(e)?4:0)+(e.onGround?8:0)+(iw.getBoolean(e)?16:0)+(web.getBoolean(e)?32:0)+(k==90&&((EntityPig)e).getSaddled()?64:0)+(k==91&&((EntitySheep)e).getSheared()?128:0)
      +(e.isCollidedHorizontally?256:0)+(k==91?512*((EntitySheep)e).getFleeceColor():0),
     t==null?0:t==p?-1:al.indexOf(t)<0?-2:1+al.indexOf(t),age.getInt(e),pe==null?0:pe.pathLength*1000+pi.getInt(pe)+1+1000000.0*places(pe),ns.getInt(e),
     h==null?0:h.field_752_b,h==null?0:h.field_756_e,h==null?0:h.destPos,h==null?0:h.field_757_d,h==null?0:h.field_755_h,h==null?0:h.timeUntilNextEgg);}
   if(fn++>0)fb.append(",");fb.append(p.getEntityHealth());long inv=0;for(int k=0;k<36;k++){ItemStack t=p.inventory.mainInventory[k];if(t!=null)inv+=(long)(k+1)*(t.itemID*64+t.stackSize)+t.getItemDamage()*100000L;}
   AxisAlignedBB bb=p.boundingBox;
   put(fb,p.posX,p.posY,p.posZ,p.motionX,p.motionY,p.motionZ,bb.minX,bb.minY,bb.minZ,bb.maxX,bb.maxY,bb.maxZ,p.ridingEntity==null?0:1+al.indexOf(p.ridingEntity),inv,seed(w.rand),mr.s);
   for(int k=16;k<42;k++)put(fb,0);
   java.util.zip.CRC32 fc=new java.util.zip.CRC32();fc.update(fb.toString().getBytes());ent.println(fb);
   txt.println(b+"] "+pend+" "+q2.getValue()+" F"+fn+" "+fc.getValue()+" | "+op+" at "+x+","+y+","+z+" item "+it+" e5 "+e5+" e6 "+e6+" flags "+e7+" animals "+(fn-1)+" walking "+walking+" born "+born+" died "+died+" riding "+(p.ridingEntity!=null?1:0)+" result "+res);born=died=0;
   if(i==dump){DataOutputStream d=new DataOutputStream(new BufferedOutputStream(new FileOutputStream(dir+"/dump.bin")));state(d);d.close();}
  }
  ent.close();
''' + J[end:]

test_fluids.WORDS = 85
test_fluids.SORT_ITEMS = True
test_fluids.OPS = ['ticks', 'set', 'new', 'player', 'blow', 'click', 'can place', 'crosshair', 'save and load', 'new land']


def summary(line, kinds):
    f = re.search(r'\| (\d+) at (\S+) .*animals (\d+) walking (\d+) born (\d+) died (\d+) riding (\d) result (-?\d+)', line)
    kinds['(animals seen)'] += int(f[3])
    kinds['(on their way)'] += int(f[4])
    kinds['(born)'] += int(f[5])
    kinds['(died)'] += int(f[6])
    kinds['(states riding)'] += int(f[7])
    if f[1] == '7' and int(f[8]) > 0:
        kinds['(crosshair on an animal)'] += 1
    if f[1] == '0':
        kinds['(ticks)'] += int(f[2].split(',')[0])


if __name__ == '__main__':
    test_fluids.main(J, 'Animals', ['-DANIMAL_TEST=1'], summary)
