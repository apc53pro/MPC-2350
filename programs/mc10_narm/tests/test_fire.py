"""Fire, flint and steel, portal frames, lit TNT and explosions against
Minecraft 1.0's own BlockFire, ItemFlintAndSteel, BlockPortal, BlockTNT,
EntityTNTPrimed and Explosion.

The runner, the world and the comparison are those of tests/test_fluids.py,
with woods, houses, lava, netherrack, obsidian frames and stacks of TNT, half of
the worlds in rain. After every operation the lit TNT (order, fuse, and
position, speed and box as bits) must be equal too, besides all blocks,
metadata, light, World.rand, pending updates and dropped items.

Operations: ticks (World.updateEntities for lit TNT, then World.tickUpdates),
setBlockWithNotify, random ticks of fire and lava, flint and steel, a hit that
puts fire out, TNT that is struck, and an explosion among six items and the
player, whose damage and speed are compared as bits as well.

The way a lit block of TNT hops comes from Math.random in Java; both sides take
it from its place here. 1.0 divides by zero for an entity in the very
place of an explosion, such as TNT in the same corner, and loses it; the port
leaves it alone, and so does the World here. The port's limits (96 items, 256 lit blocks, explosions
per tick) are lifted.

    python tests/test_fire.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
import re
import test_fluids
from test_falling import patch

J = test_fluids.JAVA
J = patch(J, 'import java.io.*;', 'import java.io.*;')
J = patch(J, 'public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}',
          'static int hit,same;\n public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}\n'
          '  public boolean attackEntityFrom(DamageSource s,int n){hit=n;return true;}')
J = patch(J, 'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}',
          'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}\n'
          '  public boolean entityJoinedWorld(Entity e){if(e instanceof EntityTNTPrimed){int x=MathHelper.floor_double(e.posX),y=MathHelper.floor_double(e.posY),z=MathHelper.floor_double(e.posZ);\n'
          '    float a=(float)((x*31+y*17+z*7)&1023)*.006135923F;e.motionX=(double)(-MathHelper.sin(a*(float)Math.PI/180.0F)*0.02F);e.motionZ=(double)(-MathHelper.cos(a*(float)Math.PI/180.0F)*0.02F);}\n'
          '   return super.entityJoinedWorld(e);}\n'
          '  double[] at;public Explosion newExplosion(Entity e,double x,double y,double z,float f,boolean b){at=new double[]{x,y,z};return super.newExplosion(e,x,y,z,f,b);}\n'
          '  public List getEntitiesWithinAABBExcludingEntity(Entity e,AxisAlignedBB b){List l=super.getEntitiesWithinAABBExcludingEntity(e,b);if(at!=null){for(Iterator k=l.iterator();k.hasNext();){Entity o=(Entity)k.next();\n'
          '    if(o.posX==at[0]&&o.posY==at[1]&&o.posZ==at[2]){k.remove();same++;}}at=null;}return l;}')
J = patch(J, '  if(kind==0)for(i=0;i<9;i++)', '''  if(kind==0||kind==1||kind==3)for(i=0;i<26;i++){ /* trees with vines */
   int a=BX-6+r(28),b=BZ-6+r(28),h=top(a,b),n=4+r(3);if(id(a,h,b)!=2)continue;
   for(x=-2;x<=2;x++)for(z=-2;z<=2;z++)for(y=n-1;y<=n+1;y++)if(id(a+x,h+y,b+z)==0&&(y<=n||Math.abs(x)+Math.abs(z)<3))raw(a+x,h+y,b+z,18,r(3));
   for(y=1;y<=n;y++)raw(a,h+y,b,17,r(3));if(r(2)==0)for(y=h+1;y<h+n;y++)raw(a+3,y,b,106,2);}
  if(kind!=2)for(i=0;i<160;i++){int a=BX-8+r(32),b=BZ-8+r(32),h=top(a,b);if(id(a,h,b)==2)raw(a,h+1,b,31,1);}
  int[] stuff={5,5,35,47,85,53,17,18,46,5,87,44,20,50,78,30};
  for(i=0;i<(kind==1?30:12);i++){int a=BX-5+r(26),b=BZ-5+r(26),h=top(a,b),q=stuff[r(stuff.length)];if(h>74)continue;
   box(a,h+1,b,a+r(4),h+1+r(3),b+r(4),q==50||q==78?5:q);if(r(4)==0)raw(a,h,b,87,0);}
  if(kind==1||kind==4)for(i=0;i<9;i++){int a=BX-3+r(22),b=BZ-3+r(22),h=kind==4?14+r(40):top(a,b)+1,n=r(3);
   if(h>74)continue;if(kind==4&&r(2)==0)box(a-2,h-1,b-2,a+5,h+4,b+5,0);if(kind==4)box(a-2,h-2,b-2,a+5,h-2,b+5,1);box(a,h,b,a+n,h+r(3),b+n,46);}
  for(i=0;i<(kind==2?14:3);i++){ /* portal frames, some with a fault */
   int a=BX-3+r(20),b=BZ-3+r(20),h=top(a,b)+r(2),q=r(2);if(h>72)continue;
   for(x=-1;x<=2;x++)for(y=0;y<5;y++){boolean e=x==-1||x==2||y==0||y==4;if(e&&(x==-1||x==2)&&(y==0||y==4)&&r(2)==0)continue;raw(a+(q==0?x:0),h+y,b+(q==0?0:x),e?49:0,0);}
   if(r(3)==0)raw(a+(q==0?r(4)-1:0),h+r(5),b+(q==0?0:r(4)-1),r(2)==0?0:3,0);}
  for(i=0;i<5;i++){int a=BX-3+r(22),b=BZ-3+r(22),h=top(a,b);if(h>70)continue;raw(a,h,b,11,0);if(r(2)==0)raw(a+1,h,b,11,0);if(r(2)==0)raw(a+2,h+2,b,5,0);}
  if(kind==0)for(i=0;i<4;i++)''')
J = patch(J, 'static int[] placed={0,0,0,0,8,8,8,10,10,9,11,1,1,3,20,50,44,12*0+4,49,113};',
          'static int[] placed={0,0,0,51,51,51,51,51,51,51,46,46,5,18,35,87,11,9,49,1};static int[] burn={5,17,18,31,35,46,47,53,85,106};static int[] hot={51,51,11};static int[] all={1,2,3,5,17,18,31,35,46,47,87,49,90,51};static int[] frame={49,90};')
J = patch(J, 'int no=Integer.parseInt(a[0])', 'w=null;int no=Integer.parseInt(a[0])')
J = patch(J, 'int q=r(100),op=q<45?0:q<70?1:q<88?2:q<94?3:4;if(kind>=3&&q>=60&&q<70)op=4;',
          'int q=r(100),op=q<34?0:q<56?1:q<72?3:q<86?6:q<90?7:q<96?8:9;')
J = patch(J, 'x=1+r(r(4)==0?60:12);', 'x=1+r(r(5)==0?(kind==1||kind==4?90:200):r(2)==0?6:40);')
J = patch(J, 'c=r(3)!=0?pick(fluids):null;if(c==null)', 'c=pick(r(4)==0&&kind==2?frame:r(6)==0?all:burn);if(c==null)')
J = patch(J, 'else if(op==3){c=pick(fluids);', 'else if(op==3){c=pick(hot);')
J = patch(J, '   else{it=r(3)==0?10:8;c=null;', '''   else if(op==6||op==7){it=r(6);c=pick(op==7?new int[]{51}:kind==2&&r(2)==0?new int[]{49}:r(3)==0?all:burn);if(c==null){op=0;x=2;}else{x=c[0];y=c[1];z=c[2];
     if(op==6&&id(x,y,z)==49)it=1;if(op==7){it=r(6);x-=it==5?1:it==4?-1:0;y-=it==1?1:it==0?-1:0;z-=it==3?1:it==2?-1:0;}}}
   else if(op==8){c=pick(new int[]{46});if(c==null){op=0;x=20;}else{x=c[0];y=c[1];z=c[2];}}
   else if(op==9){int gx=BX+r(16),gz=BZ+r(16);x=gx*16+r(16);z=gz*16+r(16);y=(top(gx,gz)+r(3))*16+r(16);if(y>72*16||kind==4&&r(2)==0)y=(20+r(30))*16+r(16);it=g.nextInt();}
   else{it=r(3)==0?10:8;c=null;''')
J = patch(J, 'w.loadedEntityList.clear();',
          'for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(!(e instanceof EntityTNTPrimed)){k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}\n'
          '   P hp=null;List<EntityItem> planted=new ArrayList<EntityItem>();')
J = patch(J, 'for(int t=0;t<x;t++){now++;', '''for(int t=0;t<x;t++){
     for(int k=0;k<w.loadedEntityList.size();k++){Entity e=(Entity)w.loadedEntityList.get(k);if(e.isDead||!(e instanceof EntityTNTPrimed))continue;
      int ex=MathHelper.floor_double(e.posX),ez=MathHelper.floor_double(e.posZ);if(!w.checkChunksExist(ex-8,0,ez-8,ex+8,0,ez+8))continue;
      e.onUpdate();int nx=MathHelper.floor_double(e.posX/16.0D),ny=MathHelper.floor_double(e.posY/16.0D),nz=MathHelper.floor_double(e.posZ/16.0D);
      if(nx!=e.chunkCoordX||ny!=e.chunkCoordY||nz!=e.chunkCoordZ){w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntityAtIndex(e,e.chunkCoordY);w.getChunkFromChunkCoords(nx,nz).addEntity(e);}}
     for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e.isDead){k.remove();w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
     now++;''')
J = patch(J, '   else new WorldGenLiquids(it).generate(w,new Random(5),x,y,z);', '''   else if(op==6){ItemStack s=new ItemStack(Item.flintAndSteel,1,0);res=Item.flintAndSteel.onItemUse(s,p,w,x,y,z,it);st=s.getItemDamage();}
   else if(op==7){int fx=x+(it==5?1:it==4?-1:0),fy=y+(it==1?1:it==0?-1:0),fz=z+(it==3?1:it==2?-1:0);
    if(id(fx,fy,fz)==51){w.rand.nextFloat();w.rand.nextFloat();} /* RenderGlobal.playAuxSFX 1004 */
    w.onBlockHit(p,x,y,z,it);}
   else if(op==8){w.setBlockWithNotify(x,y,z,0);Block.tnt.onBlockDestroyedByPlayer(w,x,y,z,1);}
   else if(op==9){seq=it;for(int k=0;k<6;k++){double ix=(x+next(160)-80)*.0625,iy=(y+next(100)-40)*.0625,iz=(z+next(160)-80)*.0625;
     EntityItem e=new EntityItem(w,ix,iy,iz,new ItemStack(Item.diamond));e.motionX=e.motionY=e.motionZ=0;w.entityJoinedWorld(e);planted.add(e);}
    hp=p;p.width=.6F;p.height=1.8F;p.setPosition((x+next(120)-60)*.0625,(y+next(70)-20)*.0625,(z+next(120)-60)*.0625);p.motionX=p.motionY=p.motionZ=0;hit=0;
    Chunk pc=w.getChunkFromBlockCoords(MathHelper.floor_double(p.posX),MathHelper.floor_double(p.posZ));pc.addEntity(p);
    w.createExplosion(null,x*.0625,y*.0625,z*.0625,4.0F);pc.removeEntity(p);p.boundingBox.setBounds(1e6,1e6,1e6,1e6+1,1e6+1,1e6+1);}
   else new WorldGenLiquids(it).generate(w,new Random(5),x,y,z);''')
J = patch(J, 'for(Object e:w.loadedEntityList){ItemStack t=((EntityItem)e).item;b.append(t.itemID+":"+t.getItemDamage()+":"+t.stackSize+" ");}',
          '''StringBuilder fb=new StringBuilder();int fn=0;List<int[]> li=new ArrayList<int[]>();
   for(Object v:w.loadedEntityList)if(v instanceof EntityTNTPrimed){Entity e=(Entity)v;if(fn++>0)fb.append(",");fb.append(((EntityTNTPrimed)e).fuse);
     put(fb,e.posX,e.motionX,e.boundingBox.minX,e.boundingBox.maxX,e.posY,e.motionY,e.boundingBox.minY,e.boundingBox.maxY,e.posZ,e.motionZ,e.boundingBox.minZ,e.boundingBox.maxZ);}
    else if(!((Entity)v).isDead){ItemStack t=((EntityItem)v).item;li.add(new int[]{t.itemID,t.getItemDamage(),t.stackSize});}
   if(op==9){int rec=0;for(EntityItem e:planted)if(!e.isDead){if(fn++>0)fb.append(",");Field hf=field(EntityItem.class,"health");fb.append(hf.getInt(e));
      put(fb,e.motionX,e.posX,e.motionY,e.posY,e.motionZ,e.posZ,0,0,0,0,0,0);}
    if(fn++>0)fb.append(",");fb.append(hit);put(fb,p.motionX,p.motionY,p.motionZ,0,0,0,0,0,0,0,0,0);}
   Collections.sort(li,new Comparator<int[]>(){public int compare(int[] m,int[] n){return m[0]!=n[0]?m[0]-n[0]:m[1]!=n[1]?m[1]-n[1]:m[2]-n[2];}});
   for(int[] t:li)b.append(t[0]+":"+t[1]+":"+t[2]+" ");''')
J = patch(J, ' static int r(int n)', ' static int seq;static int next(int n){seq=seq*1103515245+12345;return (seq>>16&32767)%n;}\n'
          ' static void put(StringBuilder b,double... d){for(double v:d){long l=Double.doubleToRawLongBits(v);b.append(","+(int)(l>>32)+","+(int)l);}}\n static int r(int n)')
J = patch(J, 'txt.println(b+"] "+pend+" "+q2.getValue()+" | "',
          'java.util.zip.CRC32 fc=new java.util.zip.CRC32();fc.update(fb.toString().getBytes());ent.println(fb);int[] nx=new int[4];for(Chunk k:cs)for(byte v:k.blocks){if(v==51)nx[0]++;if(v==90)nx[1]++;if(v==46)nx[2]++;if(v==0)nx[3]++;}\n'
          '   txt.println(b+"] "+pend+" "+q2.getValue()+(fn>0?" F"+fn+" "+fc.getValue():"")+" | "')
J = patch(J, 'PrintWriter txt=', 'PrintWriter ent=new PrintWriter(dir+"/entities.txt"),txt=')
J = patch(J, 'ops.close();txt.close();', 'ops.close();txt.close();ent.close();')
J = patch(J, '" fluids "+Arrays.toString(nf).replace(" ","")', '" fluids "+Arrays.toString(nf).replace(" ","")+" fire "+nx[0]+" portal "+nx[1]+" tnt "+nx[2]+" air "+nx[3]+" rain "+rain')
J = patch(J, 'for(int v:new int[]{CX,CZ,s1,0,(int)now,0,0,0})',
          'int rain=no%7==3||no%7==5?1:0;set(w,"rainingStrength",(float)rain);set(w,"prevRainingStrength",(float)rain);\n  for(int v:new int[]{CX,CZ,s1,0,(int)now,(int)worldSeed,(int)(worldSeed>>32),rain})')

test_fluids.WORDS = 25
test_fluids.SORT_ITEMS = True
test_fluids.OPS = ['ticks', 'set', '', 'random tick', '', '', 'flint and steel', 'put out', 'light TNT', 'explosion']


def summary(line, kinds):
    f = re.search(r'fire (\d+) portal (\d+) tnt (\d+) air (\d+) rain (\d)', line)
    kinds['(fires seen)'] += int(f[1])
    kinds['(portal blocks seen)'] += int(f[2])
    kinds['(rainy)'] += int(f[5])


if __name__ == '__main__':
    test_fluids.main(J, 'Fire and TNT', ['-DFIRE_TEST=1'], summary)
