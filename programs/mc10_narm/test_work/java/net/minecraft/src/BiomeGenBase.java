
package net.minecraft.src;
class BiomeGenBase {
 static final BiomeGenBase[] biomeList=new BiomeGenBase[256];
 static final BiomeGenBase ocean=b(0,.5F,.5F),plains=b(1,.8F,.4F),desert=b(2,2F,0F),
  hills=b(3,.2F,.3F),forest=b(4,.7F,.8F),taiga=b(5,.3F,.8F),swampland=b(6,.8F,.9F),
  river=b(7,.5F,.5F),hell=b(8,2F,0F),sky=b(9,.5F,.5F),frozenOcean=b(10,0F,.5F),
  frozenRiver=b(11,0F,.5F),icePlains=b(12,0F,.5F),iceMountains=b(13,0F,.5F),
  mushroomIsland=b(14,.9F,1F),mushroomIslandShore=b(15,.9F,1F);
 int biomeID;float temperature,rainfall;
 static BiomeGenBase b(int id,float t,float r){BiomeGenBase b=new BiomeGenBase();b.biomeID=id;b.temperature=t;b.rainfall=r;biomeList[id]=b;return b;}
 int func_35474_f(){return (int)(temperature*65536F);}
 int func_35476_e(){return (int)(rainfall*65536F);}
}
