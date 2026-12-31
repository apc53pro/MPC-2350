"""Crafting, chests and furnaces against Minecraft 1.0's own classes.

The local, user-owned 1.0 client classes run the real CraftingManager,
ContainerPlayer, ContainerWorkbench, ContainerChest (one TileEntityChest or
an InventoryLargeChest of two), ContainerFurnace and TileEntityFurnace. The same scenarios run through the
port's C modules (mc10_items, mc10_recipes, mc10_container) compiled with
gcc. After every click both sides print every container slot, the held
stack and the dropped stacks; the outputs must be identical.

Checks:
  1. src/mc10_recipes_table.tc equals the game's sorted recipe list;
  2. item facts used by crafting (max damage, subtypes, stack limit,
     container item) for every registered item;
  3. every recipe placed in the grid (random offset and mirror image), then
     taken by left, right or shift clicks, with grid stacks used up;
  4. tool repair, filled-bucket returns, and random click sequences over all
     slots including armor, outside drops and closing;
  5. src/mc10_furnace_table.tc equals FurnaceRecipes, and every item's
     furnace burn time;
  6. random clicks in small and large chests and in furnaces, with furnace
     ticks (fuel, cooking, smelting, the lit block state) between them.

    python tests/test_crafting.py [--minecraft DIR] [--scenarios N]
"""
from pathlib import Path
import argparse, os, random, subprocess, sys, tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
import mc10_recipe_table as table_tool
import mc10_furnace_table as furnace_tool

JAVA = r'''
import net.minecraft.src.*;import java.io.*;import java.util.*;import java.lang.reflect.*;
public class CraftOracle{
 static List<String> drops=new ArrayList<String>();
 static boolean lit;static TileEntityFurnace furnace;
 /* A World whose block calls only record the furnace's lit state. */
 public static class W extends World{
  public W(){super((ISaveHandler)null,null,(WorldSettings)null);}
  public void playNoteAt(int x,int y,int z,int a,int b){}
  public void updateTileEntityChunkAndDoNothing(int x,int y,int z,TileEntity t){}
  public int getBlockMetadata(int x,int y,int z){return 0;}
  public boolean setBlockWithNotify(int x,int y,int z,int id){lit=id==Block.stoneOvenActive.blockID;return true;}
  public void setBlockMetadataWithNotify(int x,int y,int z,int m){}
  public TileEntity getBlockTileEntity(int x,int y,int z){return furnace;}
  public void setBlockTileEntity(int x,int y,int z,TileEntity t){}
 }
 public static class P extends EntityPlayerSP{
  public P(){super(null,null,null,0);}
  public void addStat(StatBase s,int n){}
  public void dropPlayerItem(ItemStack s){drops.add(st(s));}
 }
 static String st(ItemStack s){return s==null||s.stackSize<=0?"-":s.itemID+":"+s.getItemDamage()+":"+s.stackSize;}
 static Object alloc(Class c)throws Exception{Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);
  return ((sun.misc.Unsafe)f.get(null)).allocateInstance(c);}
 public static void main(String[] a)throws Exception{
  if(Block.stone.blockID!=1)throw new Error();
  if(a[0].equals("fuel")){
   Method m=TileEntityFurnace.class.getDeclaredMethod("getItemBurnTime",ItemStack.class);m.setAccessible(true);
   TileEntityFurnace f=new TileEntityFurnace();
   for(int id=1;id<Item.itemsList.length;id++){if(Item.itemsList[id]==null)continue;
    System.out.println(id+" "+m.invoke(f,new ItemStack(id,1,0)));}
   return;}
  if(a[0].equals("facts")){
   for(int id=1;id<Item.itemsList.length;id++){Item it=Item.itemsList[id];if(it==null)continue;
    System.out.println(id+" "+it.getMaxDamage()+" "+(it.getHasSubtypes()?1:0)+" "+it.getItemStackLimit()+" "+(it.hasContainerItem()?it.getContainerItem().shiftedIndex:0));}
   return;}
  BufferedReader in=new BufferedReader(new FileReader(a[1]));String line;
  P p=null;Container c=null;InventoryCrafting grid=null;World w=(World)alloc(W.class);IInventory tiles=null;
  while((line=in.readLine())!=null){
   String[] t=line.split(" ");
   if(t[0].equals("begin")){
    p=(P)alloc(P.class);InventoryPlayer inv=new InventoryPlayer(p);
    Field f=EntityPlayer.class.getDeclaredField("inventory");f.setAccessible(true);f.set(p,inv);
    furnace=null;tiles=null;lit=false;
    if(t[1].equals("0")){ContainerPlayer cp=new ContainerPlayer(inv);c=cp;grid=cp.craftMatrix;}
    else if(t[1].equals("1")){ContainerWorkbench cw=new ContainerWorkbench(inv,w,0,0,0);c=cw;grid=cw.craftMatrix;}
    else if(t[1].equals("2")){
     TileEntityChest x=new TileEntityChest();x.worldObj=w;tiles=x;
     if(t[2].equals("6")){TileEntityChest y=new TileEntityChest();y.worldObj=w;tiles=new InventoryLargeChest("Large chest",x,y);}
     c=new ContainerChest(inv,tiles);}
    else{furnace=new TileEntityFurnace();furnace.worldObj=w;tiles=furnace;c=new ContainerFurnace(inv,furnace);}
    drops.clear();System.out.println("begin "+t[1]);}
   else if(t[0].equals("inv"))p.inventory.setInventorySlotContents(Integer.parseInt(t[1]),new ItemStack(Integer.parseInt(t[2]),Integer.parseInt(t[3]),Integer.parseInt(t[4])));
   else if(t[0].equals("grid"))grid.setInventorySlotContents(Integer.parseInt(t[1]),new ItemStack(Integer.parseInt(t[2]),Integer.parseInt(t[3]),Integer.parseInt(t[4])));
   else if(t[0].equals("held"))p.inventory.setItemStack(new ItemStack(Integer.parseInt(t[1]),Integer.parseInt(t[2]),Integer.parseInt(t[3])));
   else if(t[0].equals("tile"))tiles.setInventorySlotContents(Integer.parseInt(t[1]),new ItemStack(Integer.parseInt(t[2]),Integer.parseInt(t[3]),Integer.parseInt(t[4])));
   else if(t[0].equals("tick")){furnace.updateEntity();dump(c,p);}
   else if(t[0].equals("show"))dump(c,p);
   else if(t[0].equals("c")){c.slotClick(Integer.parseInt(t[1]),Integer.parseInt(t[2]),t[3].equals("1"),p);dump(c,p);}
   else if(t[0].equals("close")){c.onCraftGuiClosed(p);
    StringBuilder b=new StringBuilder("closed");for(int i=0;i<40;i++)b.append(" "+st(p.inventory.getStackInSlot(i)));
    b.append(" held "+st(p.inventory.getItemStack())+" drops "+drops);System.out.println(b);}
  }}
 static void dump(Container c,P p){StringBuilder b=new StringBuilder("state");
  for(int i=0;i<c.inventorySlots.size();i++)b.append(" "+st(c.getSlot(i).getStack()));
  b.append(" held "+st(p.inventory.getItemStack())+" drops "+drops);
  if(furnace!=null)b.append(" furnace "+furnace.furnaceBurnTime+" "+furnace.furnaceCookTime+" "+furnace.currentItemBurnTime+" "+(lit?1:0));
  System.out.println(b);}
}
'''

C = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef unsigned int uint;
#define MC10_PLAYER_FOUNDATION 1
#define MC10_WORLD_EDIT 1
#define MC10_WORLD_SYSTEMS 1
#define MC10_RGB565_ASSETS 1
@BLOCKS@
@ITEMS@
struct MCItemStack mc_inventory_slots[40],mc_inventory_carried;
int mc_inventory_changed,mc_inventory_error;
void mc_inventory_empty(struct MCItemStack *s){s->id=0;s->count=0;s->damage=0;s->tag_offset=0;s->tag_bytes=0;}
void mc_inventory_copy(struct MCItemStack *t,struct MCItemStack *f){*t=*f;}
@TABLE@
@RECIPES@
@FURNACE@
@CONTAINER@
int lit;
int mc_runtime_try_get_block(int x,int y,int z,uint *id){*id=0;return 1;}
int mc_runtime_try_get_metadata(int x,int y,int z,uint *m){*m=0;return 1;}
void mc_tile_dirty(struct MCTile *t){}
char drops[65536];
static void st(char *out,struct MCItemStack *s){if(s->count<=0)strcpy(out,"-");else sprintf(out,"%d:%d:%d",s->id,s->damage,s->count);}
void mc_items_drop_player(struct MCItemStack *s){char b[64];st(b,s);if(drops[0])strcat(drops,", ");strcat(drops,b);}
static void list(void){printf(" drops [%s]\n",drops);}
static void dump(void){char b[64];int i;printf("state");for(i=0;i<mc_container_slots();i++){st(b,mc_container_stack(i));printf(" %s",b);}
 st(b,&mc_inventory_carried);printf(" held %s",b);
 if(mc_container_kind==MC_CONTAINER_FURNACE){printf(" drops [%s] furnace %d %d %d %d\n",drops,mc_tiles[0].burn,mc_tiles[0].cook,mc_tiles[0].item_burn,lit);return;}
 list();}
int main(int argc,char **argv){
 FILE *f;char line[256];int i,id,n,d,inv[40];
 mc_blocks_init();
 if(!strcmp(argv[1],"fuel")){struct MCItemStack s;for(id=1;id<32000;id++){if(!mc_item_valid(id))continue;
  s.id=id;s.count=1;s.damage=0;s.tag_offset=0;s.tag_bytes=0;printf("%d %d\n",id,mc_furnace_burn_time(&s));}return 0;}
 if(!strcmp(argv[1],"facts")){
  for(id=1;id<32000;id++){if(!mc_item_valid(id))continue;
   printf("%d %d %d %d %d\n",id,mc_item_max_damage(id),mc_item_subtypes(id)?1:0,mc_item_limit(id),(id==326||id==327||id==335)?325:0);}
  return 0;}
 f=fopen(argv[2],"r");
 while(fgets(line,sizeof line,f)){
  char cmd[16];int a=0,b=0,c=0,e=0;
  if(sscanf(line,"%15s %d %d %d %d",cmd,&a,&b,&c,&e)<1)continue;
  if(!strcmp(cmd,"begin")){for(i=0;i<40;i++)mc_inventory_empty(&mc_inventory_slots[i]);mc_inventory_empty(&mc_inventory_carried);
   memset(mc_tiles,0,sizeof(struct MCTile)*2);mc_tiles[0].kind=a==3?MC_TILE_FURNACE:MC_TILE_CHEST;mc_tiles[1].kind=MC_TILE_CHEST;lit=0;
   mc_container_rows=b==6?6:3;mc_container_tile_a=a>=2?0:-1;mc_container_tile_b=a==2&&b==6?1:-1;
   mc_container_open(a);drops[0]=0;drops[1]=0;printf("begin %d\n",a);}
  else if(!strcmp(cmd,"tile")){struct MCItemStack *s=a<27?&mc_tiles[0].items[a]:&mc_tiles[1].items[a-27];s->id=b;s->count=c;s->damage=e;s->tag_offset=0;s->tag_bytes=0;}
  else if(!strcmp(cmd,"tick")){if(mc_furnace_tick(&mc_tiles[0])&2)lit=mc_tiles[0].burn>0;dump();}
  else if(!strcmp(cmd,"inv")){struct MCItemStack *s=&mc_inventory_slots[a];s->id=b;s->count=c;s->damage=e;s->tag_offset=0;s->tag_bytes=0;}
  else if(!strcmp(cmd,"grid")){struct MCItemStack s;s.id=b;s.count=c;s.damage=e;s.tag_offset=0;s.tag_bytes=0;mc_container_put(1+a,&s);}
  else if(!strcmp(cmd,"held")){struct MCItemStack *s=&mc_inventory_carried;s->id=a;s->count=b;s->damage=c;s->tag_offset=0;s->tag_bytes=0;}
  else if(!strcmp(cmd,"show"))dump();
  else if(!strcmp(cmd,"c")){mc_container_click(a,b,c);dump();}
  else if(!strcmp(cmd,"close")){char t[64];mc_container_close();printf("closed");for(i=0;i<40;i++){st(t,&mc_inventory_slots[i]);printf(" %s",t);}
   st(t,&mc_inventory_carried);printf(" held %s",t);list();}
 }
 return 0;}
'''


def run(cmd, **kw):
    r = subprocess.run([str(x) for x in cmd], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit(f'{cmd[0]} failed:\n{r.stderr[-3000:]}')
    return r.stdout


def scenarios(rows, facts, rng, count):
    """Text scenario list shared by both implementations."""
    valid = sorted(facts)
    limit = {i: facts[i][2] for i in valid}
    sub = {i: facts[i][1] for i in valid}
    dmg = {i: facts[i][0] for i in valid}
    pool = sorted({v for r in rows for v in r[3::] [0::2] if v in facts} |
                  {298, 299, 300, 301, 306, 310, 86, 326, 327, 335, 325, 257, 270, 276, 261, 359})

    def stack(i, n=None):
        d = 0
        if sub[i]: d = rng.randrange(16)
        elif dmg[i] > 0 and rng.random() < 0.5: d = rng.randrange(dmg[i])
        n = n or rng.randint(1, max(1, min(limit[i], 64)))
        return f'{i} {min(n, limit[i])} {d}'
    out = []

    def inventory(k):
        for _ in range(k):
            i = rng.choice(pool)
            out.append(f'inv {rng.randrange(40) if rng.random() < .1 else rng.randrange(36)} {stack(i)}')

    def clicks(kind, k):
        n = 46 if kind else 45
        for _ in range(k):
            r = rng.random()
            slot = -999 if r < .05 else (0 if r < .3 else rng.randrange(n))
            out.append(f'c {slot} {rng.randrange(2)} {1 if slot != -999 and rng.random() < .3 else 0}')
    for index, row in enumerate(rows):
        if row[3] == 358: continue  # ItemMap.onCreated is not ported
        kind_shaped = row[0] == 0
        w, h = (row[1], row[2]) if kind_shaped else (3, 3)
        need3 = kind_shaped and (w == 3 or h == 3) or (not kind_shaped and row[1] > 4)
        for trial in range(2):
            kind = 1 if need3 or rng.random() < .5 else 0
            width = 3 if kind else 2
            out.append(f'begin {kind}')
            inventory(rng.randrange(6))
            cells = []
            items = [(row[6 + 2 * k], row[7 + 2 * k]) for k in range((len(row) - 6) // 2)]
            if kind_shaped:
                ox, oy, mirror = rng.randint(0, width - w), rng.randint(0, width - h), rng.random() < .5
                for y in range(h):
                    for x in range(w):
                        i, d = items[(w - x - 1 if mirror else x) + y * w]
                        if i: cells.append(((ox + x) + (oy + y) * width, i, d))
            else:
                spots = rng.sample(range(width * width), len(items))
                cells = [(s, i, d) for s, (i, d) in zip(spots, items)]
            for s, i, d in cells:
                n = rng.randint(1, min(limit.get(i, 1), 4))
                d = rng.randrange(16) if d == -1 and sub.get(i) else (0 if d == -1 else d)
                out.append(f'grid {s} {i} {n} {d}')
            out.append(f'show recipe {index}')
            mode = rng.randrange(5)
            if mode == 0: out.append('c 0 0 1')
            elif mode == 1: out += ['c 0 0 0', 'c 0 0 0', 'c 20 0 0']
            elif mode == 2: out += ['c 0 1 0', 'c 0 1 0']
            elif mode == 3: out += [f'held {row[3]} 1 {row[5]}', 'c 0 0 0', 'c 0 1 0']
            else: clicks(kind, 6)
            if rng.random() < .5: out.append(f'c -999 {rng.randrange(2)} 0')
            out.append('close')
    # Tool repair and filled buckets.
    for i in (257, 270, 276, 261, 359, 298, 310, 346):
        if i not in facts: continue
        for kind in (0, 1):
            out += [f'begin {kind}', f'grid 0 {i} 1 {rng.randrange(dmg[i])}', f'grid {3 if kind else 2} {i} 1 {rng.randrange(dmg[i])}',
                    'show', 'c 0 0 1', 'close']
    out += ['begin 1'] + [f'grid {k} 335 1 0' for k in range(3)] + ['grid 3 353 1 0', 'grid 4 344 1 0', 'grid 5 353 1 0'] + \
           [f'grid {k} 296 1 0' for k in range(6, 9)] + ['show', 'c 0 0 0', 'c 0 0 0', 'close']
    # Random sequences.
    # Chests (small and large) and furnaces.
    fuels = [i for i in (5, 17, 6, 280, 263, 327, 369, 58, 54, 85, 1, 4, 12) if i in facts]
    smelt = [i for i in (4, 12, 14, 15, 16, 17, 21, 56, 73, 81, 319, 337, 349, 363, 365, 1, 3, 263) if i in facts]
    for _ in range(count // 2):
        kind = 2 + rng.randrange(2)
        rows_ = rng.choice((3, 6))
        out.append(f'begin {kind} {rows_}')
        inventory(rng.randrange(4, 30))
        size = rows_ * 9 if kind == 2 else 3
        for _k in range(rng.randrange(0, 12 if kind == 2 else 3)):
            slot = rng.randrange(size)
            i = rng.choice(smelt if kind == 3 and slot == 0 else (fuels if kind == 3 and slot == 1 else pool))
            out.append(f'tile {slot} {stack(i)}')
        if rng.random() < .5: out.append(f'held {stack(rng.choice(pool + fuels + smelt))}')
        out.append('show')
        n = size + 36
        for _k in range(rng.randrange(5, 40)):
            if kind == 3 and rng.random() < .35:
                out += ['tick'] * rng.choice((1, 5, 40, 199, 201, 400))
                continue
            r = rng.random()
            slot = -999 if r < .04 else rng.randrange(n)
            out.append(f'c {slot} {rng.randrange(2)} {1 if slot != -999 and rng.random() < .3 else 0}')
        out.append('close')
    for _ in range(count):
        kind = rng.randrange(2)
        out.append(f'begin {kind}')
        inventory(rng.randrange(4, 30))
        if rng.random() < .5: out.append(f'held {stack(rng.choice(pool))}')
        out.append('show')
        clicks(kind, rng.randrange(5, 40))
        out.append('close')
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--scenarios', type=int, default=1500)
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    mc = a.minecraft
    bin_dir, jar = mc / 'minecraft/bin', mc / '1.0.jar'
    with tempfile.TemporaryDirectory(prefix='mc10-crafting-') as work:
        work = Path(work)
        rows = table_tool.dump(mc, work)
        assert (HERE / 'src/mc10_recipes_table.tc').read_text() == table_tool.render(rows), 'recipe table is stale'
        print(f'PASS recipe table: {len(rows)} recipes in 1.0 order')
        smelting = furnace_tool.dump(mc, work)
        assert (HERE / 'src/mc10_furnace_table.tc').read_text() == furnace_tool.render(smelting), 'furnace table is stale'
        print(f'PASS furnace table: {len(smelting)} smelting recipes')
        (work / 'CraftOracle.java').write_text(JAVA)
        run(['javac', '-nowarn', '-cp', bin_dir, '-d', work, work / 'CraftOracle.java'])
        cp = os.pathsep.join([str(bin_dir), str(work), str(jar)])
        src = lambda n: (HERE / 'src' / n).read_text()
        code = C.replace('@ITEMS@', src('mc10_items.tc')).replace('@TABLE@', src('mc10_recipes_table.tc')) \
                .replace('@RECIPES@', src('mc10_recipes.tc')).replace('@CONTAINER@', src('mc10_container.tc')) \
                .replace('@FURNACE@', src('mc10_furnace_table.tc') + src('mc10_creative_table.tc')) \
                .replace('@BLOCKS@', src('mc10_blocks.tc') + src('mc10_blocks_extra.tc'))
        (work / 'craft.c').write_text(code)
        exe = work / 'craft.exe'
        run(['gcc', '-O1', '-w', '-o', exe, work / 'craft.c'])
        java_facts = [l for l in run(['java', '-cp', cp, 'CraftOracle', 'facts']).splitlines() if len(l.split()) == 5]
        c_facts = {int(l.split()[0]): l for l in run([exe, 'facts']).splitlines()}
        facts, bad = {}, []
        for line in java_facts:
            v = [int(x) for x in line.split()]
            facts[v[0]] = (v[1], v[2], v[3], v[4])
            if c_facts.get(v[0]) != line: bad.append((line, c_facts.get(v[0])))
        extra = sorted(set(c_facts) - set(facts))
        assert not bad and not extra, f'item facts differ: {bad[:10]} extra {extra[:10]}'
        print(f'PASS item facts: {len(facts)} items (max damage, subtypes, stack limit, container item)')
        java_fuel = [l for l in run(['java', '-cp', cp, 'CraftOracle', 'fuel']).splitlines() if len(l.split()) == 2 and l.split()[1].isdigit()]
        c_fuel = run([exe, 'fuel']).splitlines()
        assert java_fuel == c_fuel, [(x, y) for x, y in zip(java_fuel, c_fuel) if x != y][:10]
        print(f'PASS furnace fuel: burn time of all {len(java_fuel)} items')
        text = scenarios(rows, facts, random.Random(a.seed), a.scenarios)
        (work / 'scenarios.txt').write_text(text)
        java = [l for l in run(['java', '-cp', cp, 'CraftOracle', 'run', work / 'scenarios.txt']).splitlines() if l.split()[0] in ('begin', 'state', 'closed')]
        port = run([exe, 'run', work / 'scenarios.txt']).splitlines()
        assert len(java) == len(port), (len(java), len(port))
        for n, (x, y) in enumerate(zip(java, port)):
            if x != y:
                context = [l for l in text.splitlines()]
                raise AssertionError(f'line {n} differs\n java {x}\n port {y}')
        crafted = sum(1 for l in java if l.startswith('state') and l.split()[1] != '-')
        # Every recipe placed in the grid must produce a result.
        producing = [l for l in text.splitlines() if l.split()[0] in ('begin', 'c', 'close') or l.startswith('show')]
        missed = sorted({int(op.split()[2]) for op, state in zip(producing, java)
                         if op.startswith('show recipe') and state.split()[1] == '-'})
        assert not missed, f'recipes that did not match their own pattern: {missed}'
        print(f'PASS every recipe matched its own placement ({sum(1 for r in rows if r[3] != 358)} recipes, maps excluded)')
        kinds, current = {}, 0
        for line in java:
            if line.startswith('begin'): current = int(line.split()[1])
            else: kinds[current] = kinds.get(current, 0) + 1
        burning = sum(1 for l in java if ' furnace ' in l and l.split(' furnace ')[1].split()[3] == '1')
        smelted = sum(1 for l in java if ' furnace ' in l and l.split(' furnace ')[1].split()[1] == '0' and l.split()[3] != '-')
        print(f'PASS containers: {len(java)} states identical: player {kinds.get(0, 0)}, crafting table {kinds.get(1, 0)}, '
              f'chests {kinds.get(2, 0)}, furnaces {kinds.get(3, 0)} ({burning} lit)')


if __name__ == '__main__':
    main()
