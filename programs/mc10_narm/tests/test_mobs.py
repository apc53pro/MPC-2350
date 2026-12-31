"""Zombies, skeletons, spiders and creepers against Minecraft 1.0's own
EntityZombie, EntitySkeleton, EntitySpider, EntityCreeper, EntityMob,
EntityArrow, TileEntityMobSpawner, Explosion and the light rules of
SpawnerAnimals.

The runner, the worlds, the operations and the comparison are those of
tests/test_animals.py, with monsters among the animals. A monster's row has its
fuse, the last fuse, whether it swells, whether it is charged or climbs, what
its armor left over and the time to its next attack; the player's the number of
arrows and the sums of their places, speeds and times. Arrows fly straight here,
for 1.0 scatters each with a Random of its own. A quarter of the new spiders
carries a skeleton.

Three operations more: a monster spawner near the player for up to 900 ticks, another hour and difficulty (skylightSubtracted 0 to 11,
Peaceful to Hard), and whether a monster or an animal may appear in a place
(getCanSpawnHere), with and without a thunderstorm. The port's own search for
places (mc_animal_spawn), which goes through the loaded chunks instead of 289,
is left out.

    python tests/test_mobs.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
import test_animals
import test_fluids
from test_falling import patch

J = test_animals.J
J = J.replace('EntityAnimal', 'EntityCreature')
J = patch(J, 'Class A=EntityCreature.class', 'Class A=EntityAnimal.class')
J = patch(J, 'EntityCow.class||e instanceof EntityChicken)', 'EntityCow.class||e instanceof EntityChicken||e instanceof EntityZombie||e instanceof EntityCreeper||e instanceof EntitySkeleton||e instanceof EntitySpider)')
# Smoke of an explosion draws from World.rand, not from the entity's.
J = patch(J, '||s.equals("explode"))er.back(3);}', '''||s.equals("explode")&&!blast)er.back(3);}
  boolean blast;public Explosion newExplosion(Entity e,double x,double y,double z,float f,boolean b){blast=true;blasts++;Explosion q=super.newExplosion(e,x,y,z,f,b);blast=false;return q;}''')
J = patch(J, 'static R er,mr;', 'static int blasts,hits;static R er,mr;')
J = patch(J, 'public void onUpdate(){crowd();}', '''public void onUpdate(){crowd();}
  public boolean attackEntityFrom(DamageSource s,int n){boolean v=super.attackEntityFrom(s,n);if(v&&s.getEntity() instanceof EntityZombie)hits++;return v;}''')
J = patch(J, 'EntityCreature a=k==90?', 'EntityCreature a=k==50?new EntityCreeper(w):k==54?new EntityZombie(w):k==51?new EntitySkeleton(w):k==52?new EntitySpider(w):k==90?')
# A ladder of 1.0 keeps the shape of the last one that anything touched, so what
# can be seen past it depends on ladders elsewhere. In the port each has its own.
J = patch(J, ' static void stand(', ''' static{Block.blocksList[65]=null;new BlockLadder(65,83){public void setBlockBoundsBasedOnState(IBlockAccess a,int x,int y,int z){if(a instanceof World)getCollisionBoundingBoxFromPool((World)a,x,y,z);}}.setHardness(.4F).setStepSound(Block.soundWoodFootstep).setBlockName("ladder").setRequiresSelfNotify();}
 static int kind(Entity e){return e instanceof EntityCreeper?50:e instanceof EntityZombie?54:e instanceof EntitySkeleton?51:e instanceof EntitySpider?52:e instanceof EntityPig?90:e instanceof EntitySheep?91:e instanceof EntityCow?92:93;}
 static int num(Object o,Class c,String n){try{return field(c,n).getInt(o);}catch(Exception x){throw new Error(x);}}
 static void more(StringBuilder b,EntityCreature e){
  if(e instanceof EntityChicken){EntityChicken h=(EntityChicken)e;put(b,h.field_752_b,h.field_756_e,h.destPos,h.field_757_d,h.field_755_h,h.timeUntilNextEgg);return;}
  if(e instanceof EntityAnimal){put(b,0,0,0,0,0,0);return;}
  EntityCreeper c=e instanceof EntityCreeper?(EntityCreeper)e:null;
  put(b,c==null?0:c.timeSinceIgnited,c==null?0:c.lastActiveTime,c!=null&&c.getDataWatcher().getWatchableObjectByte(16)>0?1:0,c!=null&&c.getPowered()||e instanceof EntitySpider&&((EntitySpider)e).isOnLadder()?1:0,num(e,EntityLiving.class,"field_40129_bA"),e.attackTime);}
 static void stand(''')
J = patch(J, 'eggs={90,91,92,93}', 'eggs={90,91,92,93,50,50,51,51,51,51,52,52,52,52,54,54}')
J = patch(J, '(some instanceof EntityPig?0:some instanceof EntitySheep?1:some instanceof EntityCow?2:3):r(4)]', '(some instanceof EntityPig?0:some instanceof EntitySheep?1:some instanceof EntityCow?2:some instanceof EntityChicken?3:4+r(12)):r(16)]')
J = patch(J, 'int q=r(100),op=i<4?2:', 'int q=r(115),op=i<4?2:q>=112?12:q>=106?11:q>=100?10:')
J = patch(J, '   else if(op==9){x=r(2);', '''   else if(op==10){e5=r(12);e6=r(9)==0?0:1+r(3);}
   else if(op==11){x=BX-7+r(30);z=BZ-7+r(30);y=top(x,z)+1;for(int t=0;t<400&&(kind>=3||r(3)==0);t++){int h=10+r(56),tx=BX-6+r(28),tz=BZ-6+r(28);if(id(tx,h,tz)==0&&id(tx,h+1,tz)==0&&w.isBlockNormalCube(tx,h-1,tz)){x=tx;y=h;z=tz;break;}}
    it=new int[]{50,54,51,52,91,92}[r(6)];e5=r(3)==0?r(4):r(12);e6=r(3)==0?1:0;}
   else if(op==12){x=BX-3+r(20);z=BZ-3+r(20);y=top(x,z)+1;for(int t=0;t<400&&kind>=3;t++){int h=10+r(56),tx=BX-6+r(28),tz=BZ-6+r(28);if(id(tx,h,tz)==0&&id(tx,h+1,tz)==0){x=tx;y=h;z=tz;break;}}
    it=new int[]{51,52,54,54}[r(4)];e5=20+r(880);e6=5+r(12);e7=r(6);}
   else if(op==9){x=r(2);''')
J = patch(J, 'm.func_40142_a_(-24000+(e7>>4)*1500);if(e6==2)m.func_40142_a_(6000);if(e6==3)love.setInt(m,600);',
          'm0.func_40142_a_(-24000+(e7>>4)*1500);if(e6==2&&m0!=null)m0.func_40142_a_(6000);if(e6==3&&m0!=null)love.setInt(m,600);\n     if(m instanceof EntityCreeper&&(e7&1)!=0)m.getDataWatcher().updateObject(17,Byte.valueOf((byte)1));\n     if(m instanceof EntitySpider&&(e7&1)!=0){EntitySkeleton j=new EntitySkeleton(w);j.setLocationAndAngles(m.posX,m.posY,m.posZ,m.rotationYaw,0);w.entityJoinedWorld(j);j.mountEntity(m);}')
J = patch(J, 'w.entityJoinedWorld(m);\n     if(e6==1)', 'w.entityJoinedWorld(m);EntityAnimal m0=m instanceof EntityAnimal?(EntityAnimal)m:null;\n     if(e6==1&&m0!=null)')
J = patch(J, '   else{BiomeGenBase bg=', '''   else if(op==10){w.skylightSubtracted=e5;w.difficultySetting=e6;}
   else if(op==11){int was=w.skylightSubtracted;w.skylightSubtracted=e5;set(w,"rainingStrength",(float)e6);set(w,"thunderingStrength",(float)e6);
     EntityCreature m=make(it);mr.back(4);set(m,"rand",er);m.setLocationAndAngles(x+.5,y,z+.5,0,0);res=m.getCanSpawnHere()?1:0;w.skylightSubtracted=was;set(w,"rainingStrength",0F);set(w,"thunderingStrength",0F);}
   else if(op==12){stand(x+.5+e6,y+e7,z+.5);long was=mr.s;TileEntityMobSpawner te=new TileEntityMobSpawner();te.worldObj=w;te.xCoord=x;te.yCoord=y;te.zCoord=z;te.setMobID(it==51?"Skeleton":it==52?"Spider":"Zombie");
     for(int t=0;t<e5;t++)te.updateEntity();res=te.delay;mr.s=was;}
   else{BiomeGenBase bg=''')
# The one a spawner tries out has the Random of all animals from the start.
J = patch(J, 'static int blasts,hits;', '''static class Own extends R{Own(){super(1);}
   public float nextFloat(){return new Throwable().getStackTrace()[1].getMethodName().equals("onUpdate")?mr.nextFloat():super.nextFloat();}}
 static void name(String n,Class c)throws Exception{((Map)field(EntityList.class,"stringToClassMapping").get(null)).put(n,c);((Map)field(EntityList.class,"classToStringMapping").get(null)).put(c,n);}
 public static class Z extends EntityZombie{public Z(World w){super(w);own(this);}}
 public static class S extends EntitySkeleton{public S(World w){super(w);own(this);}}
 public static class I extends EntitySpider{public I(World w){super(w);own(this);}}
 static void own(Entity e){try{set(e,"rand",er);}catch(Exception x){throw new Error(x);}}
 static int blasts,hits,shots,struck,made;static boolean flying;''')
J = patch(J, '  public List getEntitiesWithinAABB(Class k,AxisAlignedBB b){', '  public List getEntitiesWithinAABB(Class k,AxisAlignedBB b){if(k==Z.class)k=EntityZombie.class;if(k==S.class)k=EntitySkeleton.class;if(k==I.class)k=EntitySpider.class;')
J = patch(J, 'if(e instanceof EntityLiving){mr.back(4);', 'if(e instanceof EntityArrow){shots++;try{set(e,"rand",new Own());}catch(Exception x){throw new Error(x);}}if(e instanceof Z||e instanceof S||e instanceof I)made++;if(e instanceof EntityLiving){mr.back(4);')
# An arrow's splash and bubbles take nothing from these Randoms.
J = patch(J, '   if(s.startsWith("mob.")||', '   if(e instanceof EntityArrow&&s.equals("random.splash"))return;\n   if(s.startsWith("mob.")||')
J = patch(J, '   if(s.equals("bubble")){if(splashes>0)', '   if(flying)return;\n   if(s.equals("bubble")){if(splashes>0)')
J = patch(J, 'if(s.equals("damage.hurtflesh"))', 'if(s.equals("random.bow"))er.back(1);if(s.equals("random.bowhit")){mr.back(1);return;}if(e instanceof EntityArrow)return;\n   if(s.equals("damage.hurtflesh"))')
# Entities that ride, as World.updateEntities has them; and the arrows.
J = patch(J, 'if(e.isDead||!(e instanceof EntityCreature))continue;', '''if(e.isDead||!(e instanceof EntityCreature))continue;
      if(e.ridingEntity!=null){if(!e.ridingEntity.isDead&&e.ridingEntity.riddenByEntity==e)continue;e.ridingEntity.riddenByEntity=null;e.ridingEntity=null;}''')
J = patch(J, 'if(e.riddenByEntity!=null){', '''if(e.riddenByEntity!=null&&e.riddenByEntity!=p){Entity j=e.riddenByEntity;if(!j.isDead&&j.ridingEntity==e){if(((EntityLiving)j).deathTime==19)xp.setInt(j,0);splashes=0;hurt=-1;j.updateRidden();}else{j.ridingEntity=null;e.riddenByEntity=null;}}
      else if(e.riddenByEntity!=null){''')
J = patch(J, '     born+=Math.max(0,animals().size()-had);', '''     for(int k=0;k<w.loadedEntityList.size();k++){Entity e=(Entity)w.loadedEntityList.get(k);if(e.isDead||!(e instanceof EntityArrow))continue;
      int ex=MathHelper.floor_double(e.posX),ez=MathHelper.floor_double(e.posZ);if(!w.checkChunksExist(ex-5,0,ez-5,ex+5,0,ez+5))continue;
      int was=p.getEntityHealth(),wasA=0,nowA=0;for(EntityCreature q9:animals())wasA+=q9.getEntityHealth();splashes=0;hurt=-1;flying=true;e.onUpdate();flying=false;for(EntityCreature q9:animals())nowA+=q9.getEntityHealth();if(p.getEntityHealth()<was||nowA<wasA)struck++;}
     born+=Math.max(0,animals().size()-had);''')
J = patch(J, 'w.loadedEntityList.removeAll(al);loading=true;', 'for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e instanceof EntityArrow)k.remove();}w.loadedEntityList.removeAll(al);loading=true;')
J = patch(J, 'for(int k=16;k<42;k++)put(fb,0);', '''{double[] v=new double[6];for(Object o9:w.loadedEntityList)if(o9 instanceof EntityArrow){EntityArrow a9=(EntityArrow)o9;v[0]++;v[1]+=a9.posX;v[2]+=a9.posY;v[3]+=a9.posZ;v[4]+=a9.motionY;
     v[5]+=num(a9,EntityArrow.class,"ticksInAir")+(is(a9,"inGround")?1000:0);}put(fb,v);}
   for(int k=22;k<42;k++)put(fb,0);''')
J = patch(J, ' static int num(Object o,', ' static boolean is(Object o,String n){try{return field(EntityArrow.class,n).getBoolean(o);}catch(Exception x){throw new Error(x);}}\n static int num(Object o,')
J = patch(J, '  P0=p;er=new R(', '  name("Zombie",Z.class);name("Skeleton",S.class);name("Spider",I.class);P0=p;er=new R(')
J = patch(J, 'int k=e instanceof EntityPig?90:e instanceof EntitySheep?91:e instanceof EntityCow?92:93;', 'int k=kind(e);EntityAnimal m0=e instanceof EntityAnimal?(EntityAnimal)e:null;')
J = patch(J, 'fl.getInt(e)+100*lc.getInt(e)+10000*love.getInt(e),e.func_40146_g(),', 'fl.getInt(e)+(m0==null?0:100*lc.getInt(e)+10000*love.getInt(e)),m0==null?0:m0.func_40146_g(),')
J = patch(J, 'ns.getInt(e),\n     h==null?0:h.field_752_b,h==null?0:h.field_756_e,h==null?0:h.destPos,h==null?0:h.field_757_d,h==null?0:h.field_755_h,h==null?0:h.timeUntilNextEgg);}',
          'ns.getInt(e));more(fb,e);if(k<90&&t==p)hunting++;if((k==54||k==51)&&fire.getInt(e)>0)burning++;}')
J = patch(J, 'int fn=0,walking=0;', 'int fn=0,walking=0,hunting=0,burning=0;')
J = patch(J, '" result "+res);born=died=0;', '" result "+res+" blasts "+blasts+" hits "+hits+" hunting "+hunting+" burning "+burning+" shots "+shots+" struck "+struck+" made "+made);born=died=blasts=hits=shots=struck=made=0;')

test_fluids.OPS = test_fluids.OPS + ['hour', 'may appear', 'spawner']


def summary(line, kinds):
    test_animals.summary(line, kinds)
    f = line.split(' blasts ')[1].split()
    for name, value in (('(creepers exploded)', f[0]), ('(hits by zombies)', f[2]), ('(monsters after the player)', f[4]), ('(monsters on fire)', f[6]),
                        ('(arrows shot)', f[8]), ('(arrows that hurt)', f[10]), ('(from spawners)', f[12])):
        kinds[name] += int(value)
    if '| 11 at' in line:
        kinds['(places good to appear)'] += int(line.split(' result ')[1].split()[0])


if __name__ == '__main__':
    test_fluids.main(J, 'Monsters', ['-DANIMAL_TEST=1', '-DMOB_TEST=1'], summary)
