
package net.minecraft.src;
public class BiomeOracle {
 public static void main(String[] args) {
  long[] seeds={0L,1L,-1L,1234567890123456789L,Long.MIN_VALUE,Long.MAX_VALUE};
  int[][] places={{0,0,1,1},{-1,-1,16,16},{1234,-5678,16,11},{-200000,300000,7,13},
   {4,4,16,16},{-16384,-16385,16,16},{31,15,3,16}};
  for(long seed:seeds) {
   GenLayer[] layers=GenLayer.func_35497_a(seed);
   for(int output=0;output<4;output++)for(int[] p:places) {
    IntCache.func_35268_a(); int[] values=layers[output].func_35500_a(p[0],p[1],p[2],p[3]);
    System.out.print(seed+","+output+","+p[0]+","+p[1]+","+p[2]+","+p[3]);
    for(int j=0;j<p[2]*p[3];j++)System.out.print(","+values[j]);
    System.out.println();
   }
  }
 }
}
