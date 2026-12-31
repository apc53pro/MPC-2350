"""The creative item screen against Minecraft 1.0's own classes.

The local, user-owned 1.0 client classes run the real GuiContainerCreative
(func_35309_a, its clicks), ContainerCreative (item list, scrolling) and
PlayerControllerCreative.func_6473_b (the starting hotbar). The same steps
run through src/mc10_container.tc compiled with gcc. After every step both
print the 72 shown items, the hotbar, the held stack and the drops, which
must be identical. The scroll bar's and wheel's arithmetic is repeated in the
oracle from the source text: the methods around it need a window.

    python tests/test_creative.py [--minecraft DIR] [--scenarios N]
"""
from pathlib import Path
import argparse, os, random, sys, tempfile
sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_crafting as crafting
import mc10_creative_table as creative
HERE, run = crafting.HERE, crafting.run

JAVA = r'''
package net.minecraft.src;
import net.minecraft.client.Minecraft;import java.io.*;import java.util.*;import java.lang.reflect.*;
public class CreativeOracle{
 static List<String> drops=new ArrayList<String>();
 public static abstract class M0 extends Minecraft{public M0(){super(null,null,null,0,0,false);}}
 public static class M extends M0{public void displayUnexpectedThrowable(UnexpectedThrowable t){}}
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}
  public void addStat(StatBase s,int n){}
  public void dropPlayerItem(ItemStack s){drops.add(st(s));}}
 static String st(ItemStack s){return s==null||s.stackSize<=0?"-":s.itemID+":"+s.getItemDamage()+":"+s.stackSize;}
 static Object alloc(Class c)throws Exception{Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);
  return ((sun.misc.Unsafe)f.get(null)).allocateInstance(c);}
 static void set(Class c,Object o,String n,Object v)throws Exception{Field f=c.getDeclaredField(n);f.setAccessible(true);f.set(o,v);}
 public static void main(String[] a)throws Exception{
  if(Block.stone.blockID!=1)throw new Error();
  BufferedReader in=new BufferedReader(new FileReader(a[0]));String line;
  P p=null;GuiContainerCreative g=null;ContainerCreative c=null;float scroll=0;M m=(M)alloc(M.class);
  m.playerController=new PlayerControllerCreative(m);
  while((line=in.readLine())!=null){
   String[] t=line.split(" ");
   if(t[0].equals("begin")){p=(P)alloc(P.class);set(EntityPlayer.class,p,"inventory",new InventoryPlayer(p));
    set(EntityPlayer.class,p,"capabilities",new PlayerCapabilities());m.thePlayer=p;drops.clear();continue;}
   if(t[0].equals("inv")){p.inventory.mainInventory[Integer.parseInt(t[1])]=new ItemStack(Integer.parseInt(t[2]),Integer.parseInt(t[3]),Integer.parseInt(t[4]));continue;}
   if(t[0].equals("start"))m.playerController.func_6473_b(p);
   else if(t[0].equals("open")){g=new GuiContainerCreative(p);set(GuiScreen.class,g,"mc",m);c=(ContainerCreative)g.inventorySlots;scroll=0;}
   else if(t[0].equals("drag")){int y=Integer.parseInt(t[1]),v8=17,v10=v8+160+2;
    scroll=(float)(y-(v8+8))/((float)(v10-v8)-16.0F);if(scroll<0.0F)scroll=0.0F;if(scroll>1.0F)scroll=1.0F;c.func_35374_a(scroll);}
   else if(t[0].equals("wheel")){int v1=Integer.parseInt(t[1]),v2=c.itemList.size()/8-8+1;
    scroll=(float)((double)scroll-(double)v1/(double)v2);if(scroll<0.0F)scroll=0.0F;if(scroll>1.0F)scroll=1.0F;c.func_35374_a(scroll);}
   else if(t[0].equals("c")){int s=Integer.parseInt(t[1]);
    g.func_35309_a(s<0?null:c.getSlot(s),s,Integer.parseInt(t[2]),t[3].equals("1"));}
   else if(t[0].equals("close"))c.onCraftGuiClosed(p);
   StringBuilder b=new StringBuilder("S "+t[0]);
   if(g!=null)for(int i=0;i<72;i++)b.append(" "+st(GuiContainerCreative.getInventory().getStackInSlot(i)));
   for(int i=0;i<36;i++)b.append(" "+st(p.inventory.mainInventory[i]));
   b.append(" held "+st(p.inventory.getItemStack())+" drops "+drops);System.out.println(b);
   if(t[0].equals("close"))g=null;
  }}}
'''
MAIN = r'''
int main(int argc,char **argv){
 FILE *f=fopen(argv[1],"r");char op[32];int v[4],i,open=0;char b[64];
 mc_blocks_init();
 while(fscanf(f,"%31s",op)==1){
  if(!strcmp(op,"begin")){for(i=0;i<40;i++)mc_inventory_empty(&mc_inventory_slots[i]);mc_inventory_empty(&mc_inventory_carried);drops[0]=0;open=0;continue;}
  if(!strcmp(op,"inv")){struct MCItemStack *s;fscanf(f,"%d%d%d%d",v,v+1,v+2,v+3);s=&mc_inventory_slots[v[0]];s->id=v[1];s->count=v[2];s->damage=v[3];continue;}
  if(!strcmp(op,"start"))mc_creative_hotbar();
  else if(!strcmp(op,"open")){mc_container_open(MC_CONTAINER_CREATIVE);open=1;}
  else if(!strcmp(op,"drag")){fscanf(f,"%d",v);mc_creative_drag(0,0,0);if(!mc_creative_drag(1,160,100)||!mc_creative_drag(1,300,v[0]))return 3;mc_creative_drag(0,0,0);}
  else if(!strcmp(op,"wheel")){fscanf(f,"%d",v);mc_creative_wheel(v[0]);}
  else if(!strcmp(op,"c")){fscanf(f,"%d%d%d",v,v+1,v+2);mc_container_click(v[0]<0?MC_CONTAINER_OUTSIDE:v[0],v[1],v[2]);}
  else if(!strcmp(op,"close"))mc_container_close();
  printf("S %s",op);
  if(open)for(i=0;i<72;i++){st(b,&mc_creative_shown[i]);printf(" %s",b);}
  for(i=0;i<36;i++){st(b,&mc_inventory_slots[i]);printf(" %s",b);}
  st(b,&mc_inventory_carried);printf(" held %s",b);list();
  if(!strcmp(op,"close"))open=0;
 }
 return 0;}
'''


def scenarios(rows, rng, count):
    out = []
    for n in range(count):
        out.append('begin')
        for _ in range(rng.randrange(0, 14)):
            item, damage = rng.choice(rows)
            out.append(f'inv {rng.randrange(36)} {item} {rng.randint(1, 3)} {damage}')
        if n % 3: out.append('start')
        out.append('open')
        if n == 0: out += [f'drag {y}' for y in range(10, 190)] + ['drag 0'] + ['wheel -1'] * 28 + ['wheel 1'] * 28
        spot = rng.randrange(72)
        for _ in range(rng.randrange(5, 60)):
            r = rng.random()
            if r < .08: out.append(f'drag {rng.randrange(5, 195)}')
            elif r < .2: out.append(f'wheel {rng.choice((-1, 1))}')
            else:
                if rng.random() < .5: spot = rng.randrange(72)
                s = -999 if r < .27 else 72 + rng.randrange(9) if r < .55 else spot
                out.append(f'c {s} {int(rng.random() < .35)} {int(rng.random() < .25)}')
        out.append('close')
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--minecraft', type=Path, default=creative.DEFAULT); ap.add_argument('--scenarios', type=int, default=400)
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args(); mc = a.minecraft
    lwjgl = sorted((mc.parents[1] / 'libraries/org/lwjgl/lwjgl/lwjgl').glob('2.*/lwjgl-2.*.jar'))
    assert lwjgl, 'the game library lwjgl 2 is needed to load the screen classes'
    with tempfile.TemporaryDirectory(prefix='mc10-creative-') as work:
        work = Path(work); rows = creative.dump(mc, work)
        assert creative.TABLE.read_text() == creative.render(rows), 'creative table is stale'
        print(f'PASS item list: {len(rows)} stacks in 1.0 order')
        cp = os.pathsep.join(map(str, (mc / 'minecraft/bin', work, mc / '1.0.jar', lwjgl[-1])))
        (work / 'CreativeOracle.java').write_text(JAVA); run(['javac', '-nowarn', '-cp', cp, '-d', work, work / 'CreativeOracle.java'])
        src = lambda n: (HERE / 'src' / n).read_text()
        code = crafting.C.split('int main(')[0] + MAIN
        for key, names in {'BLOCKS': ('mc10_blocks', 'mc10_blocks_extra'), 'ITEMS': ('mc10_items',), 'TABLE': ('mc10_recipes_table',), 'RECIPES': ('mc10_recipes',),
                           'FURNACE': ('mc10_furnace_table', 'mc10_creative_table'), 'CONTAINER': ('mc10_container',)}.items():
            code = code.replace(f'@{key}@', ''.join(src(n + '.tc') for n in names))
        (work / 'c.c').write_text(code); run(['gcc', '-O1', '-w', '-o', work / 'c.exe', work / 'c.c'])
        text = scenarios(rows, random.Random(a.seed), a.scenarios); (work / 's.txt').write_text(text)
        java = [l for l in run(['java', '-cp', cp, 'net.minecraft.src.CreativeOracle', work / 's.txt']).splitlines() if l.startswith('S ')]
        port = run([work / 'c.exe', work / 's.txt']).splitlines()
        assert len(java) == len(port) > a.scenarios, (len(java), len(port))
        for n, (x, y) in enumerate(zip(java, port)): assert x == y, f'step {n} differs\n java {x}\n port {y}'
        print(f'PASS creative screen: {len(java)} states identical ({text.count(chr(10) + "c ")} clicks, {text.count("drag") + text.count("wheel")} scrolls)')


if __name__ == '__main__': main()
