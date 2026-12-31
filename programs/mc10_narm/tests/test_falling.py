"""Falling sand and gravel against Minecraft 1.0's own BlockSand and
EntityFallingSand.

The runner, the world and the comparison are those of tests/test_fluids.py,
with worlds of sand and gravel over caves, ledges, water, lava, webs, thin
blocks and plants. After every operation the falling blocks (order, age, and
height, speed and box as bits) must be equal too, besides all blocks, light,
pending updates and dropped items.

Operations: ticks (World.updateEntities for the falling blocks, then
World.tickUpdates), setBlockWithNotify, springs of the world generator with
BlockSand.fallInstantly, and World.canBlockBePlacedAt near falling blocks.
Java asks for 32 loaded blocks around a fall that is to be seen; the port has
no such window, so the oracle's world says yes to that question.

    python tests/test_falling.py --compiler narmcc.exe [--worlds N] [--ops N]
"""
import test_fluids


def patch(java, old, new, count=1):
    assert java.count(old) == count, (java.count(old), old)
    return java.replace(old, new)


J = test_fluids.JAVA
J = patch(J, 'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}',
          'public boolean doChunksNearChunkExist(int x,int y,int z,int n){return true;}\n'
          '  public boolean checkChunksExist(int a,int b,int c,int d,int e,int f){return d-a==64||super.checkChunksExist(a,b,c,d,e,f);}')
# Sand and gravel everywhere, in the way of it all that stops, catches or breaks it.
J = patch(J, '  if(kind==0)for(i=0;i<9;i++)', '''  int[] stops={0,0,0,8,9,9,11,30,44,50,31,37,85,78,81,106,88,65,96,102,111,20,1,64,92,60,19,19};
  for(i=0;i<70;i++){int a=BX-6+r(28),b=BZ-6+r(28),h=20+r(44),s=r(5)==0?13:12,n=1+r(6),q=stops[r(stops.length)],gap=1+r(r(4)==0?40:7);
   if(h-gap<2)continue;for(y=h-gap;y<h;y++)raw(a,y,b,0,0);
   raw(a,h-gap,b,q,q==8?r(8):q==50?5:q==106?1:q==65?4:0);if(r(4)==0)raw(a,h-1-r(gap),b,30,0);
   for(y=h;y<h+n;y++)raw(a,y,b,s,0);if(r(3)==0)raw(a,h-1,b,r(2)==0?1:20,0);}
  for(i=0;i<8;i++){int a=BX-4+r(20),b=BZ-4+r(20),h=14+r(40);box(a,h,b,a+2+r(5),h+1+r(4),b+2+r(5),r(4)==0?9:0);box(a,h+6,b,a+4,h+7,b+4,r(2)==0?12:13);}
  if(kind==0)for(i=0;i<9;i++)''')
J = patch(J, 'static int[] placed={0,0,0,0,8,8,8,10,10,9,11,1,1,3,20,50,44,12*0+4,49,113};',
          'static int[] placed={0,0,0,0,0,0,0,12,12,12,13,13,8,10,1,50,44,30,85,19};static int[] sand={12,13};static BlockSand bs=(BlockSand)Block.sand;')
J = patch(J, 'int q=r(100),op=q<45?0:q<70?1:q<88?2:q<94?3:4;if(kind>=3&&q>=60&&q<70)op=4;',
          'int q=r(100),op=q<48?0:q<84?1:q<92?4:5;')
J = patch(J, 'x=1+r(r(4)==0?60:12);', 'x=1+r(r(5)==0?120:r(2)==0?4:14);')
J = patch(J, 'c=r(3)!=0?pick(fluids):null;if(c==null)', 'c=r(5)!=0?pick(new int[]{12,13,12,13,19}):null;if(c==null)')
J = patch(J, 'c[0]+=r(3)-1;c[1]+=r(3)-1;c[2]+=r(3)-1;}x=c[0]',
          'if(r(4)==0){c[0]+=r(3)-1;c[1]+=r(3)-1;c[2]+=r(3)-1;}else while(in(sand,id(c[0],c[1],c[2])))c[1]--;}x=c[0]')
J = patch(J, '   else{it=r(3)==0?10:8;c=null;', '''   else if(op==5){it=r(2)==0?1:r(2)==0?44:12;List<EntityFallingSand> fs=new ArrayList<EntityFallingSand>();for(Object e:w.loadedEntityList)if(e instanceof EntityFallingSand)fs.add((EntityFallingSand)e);
    if(fs.isEmpty()){op=0;x=2;}else{EntityFallingSand e=fs.get(r(fs.size()));x=MathHelper.floor_double(e.posX)+(r(4)==0?1:0);y=MathHelper.floor_double(e.posY)+r(3)-1;z=MathHelper.floor_double(e.posZ);}}
   else{it=r(3)==0?10:8;c=null;''')
J = patch(J, 'w.loadedEntityList.clear();', 'for(Iterator k=w.loadedEntityList.iterator();k.hasNext();)if(!(k.next() instanceof EntityFallingSand))k.remove();')
J = patch(J, 'for(int t=0;t<x;t++){now++;', '''for(int t=0;t<x;t++){
     for(Object e:new ArrayList(w.loadedEntityList))if(e instanceof EntityFallingSand){EntityFallingSand s=(EntityFallingSand)e;w.getChunkFromChunkCoords(s.chunkCoordX,s.chunkCoordZ).removeEntity(s);
      s.onUpdate();w.getChunkFromChunkCoords(s.chunkCoordX,s.chunkCoordZ).addEntity(s);}
     for(Iterator k=w.loadedEntityList.iterator();k.hasNext();){Entity e=(Entity)k.next();if(e.isDead){k.remove();if(e.addedToChunk)w.getChunkFromChunkCoords(e.chunkCoordX,e.chunkCoordZ).removeEntity(e);}}
     now++;''')
J = patch(J, 'else new WorldGenLiquids(it).generate(w,new Random(5),x,y,z);', '''else if(op==5)res=w.canBlockBePlacedAt(it,x,y,z,false,1);
   else{BlockSand.fallInstantly=true;new WorldGenLiquids(it).generate(w,new Random(5),x,y,z);BlockSand.fallInstantly=false;}''')
J = patch(J, 'for(Object e:w.loadedEntityList){ItemStack t=((EntityItem)e).item;',
          'StringBuilder fb=new StringBuilder();int fn=0;for(Object e:w.loadedEntityList){if(e instanceof EntityFallingSand){EntityFallingSand s=(EntityFallingSand)e;if(fn++>0)fb.append(",");\n'
          '     fb.append(MathHelper.floor_double(s.posX)+","+MathHelper.floor_double(s.posZ)+","+s.blockID+","+s.fallTime);for(double v:new double[]{s.posY,s.motionY,s.boundingBox.minY,s.boundingBox.maxY}){long l=Double.doubleToRawLongBits(v);fb.append(","+(int)(l>>32)+","+(int)l);}continue;}\n'
          '    ItemStack t=((EntityItem)e).item;')
J = patch(J, 'txt.println(b+"] "+pend+" "+q2.getValue()+" | "',
          'java.util.zip.CRC32 fc=new java.util.zip.CRC32();fc.update(fb.toString().getBytes());\n   txt.println(b+"] "+pend+" "+q2.getValue()+(fn>0?" F"+fn+" "+fc.getValue():"")+" | "')

if __name__ == '__main__':
    test_fluids.main(J, 'Falling blocks')
