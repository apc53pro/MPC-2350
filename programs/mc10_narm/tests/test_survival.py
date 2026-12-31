"""Survival rules against Minecraft 1.0's own classes.

The local, user-owned 1.0 client classes run a real EntityPlayer (allocated
without a client, as in test_crafting.py) with a World whose Random is seeded
like the port's. The port's src/mc10_survival.tc is compiled with gcc over
small stubs (the geometry it also contains is not exercised here). Both
sides run the same random operation lists and print their whole state after
every operation; the outputs must be identical.

Checks:
  1. the ItemFood table in src/mc10_items.tc equals the game's item list;
  2. attackEntityFrom for every port damage source, with armor (reduction,
     the carried remainder, wear and breaking), the heartsLife repeat rule,
     hurtTime/prevHealth, creative immunity and death with its drops;
  3. heal, addExhaustion and FoodStats.onUpdate on every difficulty
     (saturation, hunger, regeneration, starvation);
  4. fall damage, and eating: canEat, ItemFood/ItemSoup/milk results and the
     potion-chance draws from World.rand; potions and their bottles;
  5. damage while blocking with a sword.
Enchantments are not part of these scenarios.

    python tests/test_survival.py [--minecraft DIR] [--scenarios N]
"""
from pathlib import Path
import argparse, os, random, re, subprocess, sys, tempfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
import mc10_recipe_table as table_tool

SOURCES = ['inFire', 'onFire', 'lava', 'inWall', 'drown', 'starve', 'cactus', 'fall', 'outOfWorld', 'explosion']

JAVA = r'''
import net.minecraft.src.*;import java.io.*;import java.util.*;import java.lang.reflect.*;
public class SurvivalOracle{
 static List<String> drops=new ArrayList<String>();static int potions;
 public static class P extends EntityPlayerSP{
  public P(){super(null,null,null,0);}
  public void addStat(StatBase s,int n){}
  public void addPotionEffect(PotionEffect e){potions++;} /* potions are not ported: count the applications */
  public void dropPlayerItemWithRandomChoice(ItemStack s,boolean r){if(s!=null)drops.add(st(s)+(r?"r":""));}
 }
 static String st(ItemStack s){return s==null||s.stackSize<=0?"-":s.itemID+":"+s.getItemDamage()+":"+s.stackSize;}
 static Object alloc(Class c)throws Exception{Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);
  return ((sun.misc.Unsafe)f.get(null)).allocateInstance(c);}
 static Field field(Class c,String n)throws Exception{for(;c!=null;c=c.getSuperclass())try{Field f=c.getDeclaredField(n);f.setAccessible(true);
  Field m=Field.class.getDeclaredField("modifiers");m.setAccessible(true);m.setInt(f,f.getModifiers()&~Modifier.FINAL);return f;}catch(NoSuchFieldException e){}
  throw new Error(n);}
 static void set(Object o,String n,Object v)throws Exception{field(o.getClass(),n).set(o,v);}
 static Object get(Object o,String n)throws Exception{return field(o.getClass(),n).get(o);}
 static int gi(Object o,String n)throws Exception{return ((Integer)get(o,n)).intValue();}
 static Method method(Class c,String n,Class... a)throws Exception{for(;c!=null;c=c.getSuperclass())try{Method m=c.getDeclaredMethod(n,a);m.setAccessible(true);return m;}catch(NoSuchMethodException e){}throw new Error(n);}
 public static void main(String[] a)throws Exception{
  if(Block.stone.blockID!=1)throw new Error();
  if(a[0].equals("facts")){
   for(Item it:Item.itemsList){if(!(it instanceof ItemFood))continue;
    System.out.println("F "+it.shiftedIndex+" "+get(it,"healAmount")+" "+Float.floatToIntBits((Float)get(it,"saturationModifier"))+" "+(((Boolean)get(it,"field_35431_bw"))?1:0)+" "+get(it,"potionId")+" "+Float.floatToIntBits((Float)get(it,"potionEffectProbability")));}
   return;}
  BufferedReader in=new BufferedReader(new FileReader(a[1]));String line;P p=null;World w=null;
  while((line=in.readLine())!=null){
   String[] t=line.split(" ");
   if(t[0].equals("begin")){
    w=(World)alloc(World.class);set(w,"rand",new Random(Long.parseLong(t[1])));set(w,"worldAccesses",new ArrayList());
    w.difficultySetting=Integer.parseInt(t[2]);
    p=(P)alloc(P.class);set(p,"worldObj",w);set(p,"rand",new Random(7));set(p,"inventory",new InventoryPlayer(p));
    set(p,"foodStats",new FoodStats());set(p,"capabilities",new PlayerCapabilities());
    set(p,"boundingBox",AxisAlignedBB.getBoundingBox(0,0,0,0,0,0));set(p,"activePotionsMap",new HashMap());
    set(p,"health",20);set(p,"heartsHalvesLife",20);set(p,"yOffset",1.62F);set(p,"width",.6F);set(p,"height",1.8F);
    set(p,"fireResistance",20);set(p,"username","Player");set(p,"field_9353_B",180.0F);
    DataWatcher d=new DataWatcher();d.addObject(0,Byte.valueOf((byte)0));d.addObject(1,Short.valueOf((short)300));set(p,"dataWatcher",d);
    method(EntityPlayer.class,"entityInit").invoke(p);
    if(t[3].equals("1")){p.capabilities.disableDamage=true;p.capabilities.allowFlying=true;}
    drops.clear();potions=0;System.out.println("begin "+t[1]);}
   else if(t[0].equals("armor"))p.inventory.armorInventory[Integer.parseInt(t[1])]=new ItemStack(Integer.parseInt(t[2]),1,Integer.parseInt(t[3]));
   else if(t[0].equals("held")){p.inventory.currentItem=0;p.inventory.mainInventory[0]=new ItemStack(Integer.parseInt(t[1]),Integer.parseInt(t[2]),Integer.parseInt(t[3]));}
   else if(t[0].equals("food")){p.getFoodStats().setFoodLevel(Integer.parseInt(t[1]));p.getFoodStats().setFoodSaturationLevel(Float.intBitsToFloat(Integer.parseInt(t[2])));}
   else{
    if(t[0].equals("atk"))p.attackEntityFrom((DamageSource)DamageSource.class.getField(t[1]).get(null),Integer.parseInt(t[2]));
    else if(t[0].equals("tick")){p.hurtTime=Math.max(0,p.hurtTime-1);if(p.heartsLife>0)p.heartsLife--;}
    else if(t[0].equals("update"))p.getFoodStats().onUpdate(p);
    else if(t[0].equals("exh"))p.addExhaustion(Float.intBitsToFloat(Integer.parseInt(t[1])));
    else if(t[0].equals("heal"))p.heal(Integer.parseInt(t[1]));
    else if(t[0].equals("fall"))method(EntityPlayer.class,"fall",float.class).invoke(p,Float.intBitsToFloat(Integer.parseInt(t[1])));
    else if(t[0].equals("use")){ItemStack s=p.inventory.getCurrentItem();if(s!=null)s.useItemRightClick(w,p);}
    else if(t[0].equals("stop"))p.clearItemInUse();
    else if(t[0].equals("finish")){if(p.isUsingItem())method(EntityPlayer.class,"func_35208_ae").invoke(p);}
    dump(p);}
  }}
 static void dump(P p)throws Exception{
  FoodStats f=p.getFoodStats();StringBuilder b=new StringBuilder("S");
  b.append(" "+p.getEntityHealth()+" "+p.heartsLife+" "+gi(p,"naturalArmorRating")+" "+p.hurtTime+" "+p.prevHealth+" "+gi(p,"field_40129_bA"));
  b.append(" "+f.getFoodLevel()+" "+Float.floatToIntBits(f.getFoodSaturationLevel())+" "+Float.floatToIntBits((Float)get(f,"foodExhaustionLevel"))+" "+gi(f,"foodTickTimer")+" "+f.getPrevFoodLevel());
  b.append(" use "+(p.getEntityHealth()>0&&p.isUsingItem()?1:0)+" held "+st(p.inventory.mainInventory[0])+" armor");
  for(int i=0;i<4;i++)b.append(" "+st(p.inventory.armorInventory[i]));
  b.append(" potions "+potions+" drops "+drops);
  System.out.println(b);}
}
'''

C = r'''
#include <stdio.h>
#include <string.h>
#include <math.h>
typedef unsigned int uint;
#define __prefer_sram
#define MC10_PLAYER_FOUNDATION 1
#define MC10_WORLD_EDIT 1
#define MC_WORLD_HEIGHT 128
#define MC_MATERIAL_WATER 8
#define D0001 0
#define D1 0
#define D0 0
#define D05 0
#define D001 0
@U64@
@DOUBLE@
@RANDOM@
@ITEMS@
@STATE@
struct MCJDouble{uint lo,hi;};
struct MCJDouble mc_fp_values[16];
int mc_fp_next;
int mc_fp_add(int a,int b){return 0;} int mc_fp_sub(int a,int b){return 0;} int mc_fp_mul(int a,int b){return 0;}
int mc_fp_f32(float v){return 0;} int mc_fp_floor(int a){return 0;} int mc_fp_lt(int a,int b){return 0;}
int mc_fp_i32(int v){return 0;} void mc_fp_store(int a,int b){} int mc_fp_bits(uint lo,uint hi){return 0;}
int mc_fp_sqrt(int a){return 0;} float mc_fp_to_f32(int a){return 0;} void mc_fp_reset(void){}
struct MCAABB{int low[3];int high[3];};
struct {struct MCAABB box;float yaw,pitch,y_size,fall_distance,width,height,y_offset;int grounded,water,lava,ticks,sprint,food,mayfly;} mc_player;
struct {int health,food,block_x,block_y,block_z,flying,on_ground,present;uint yaw_bits,pitch_bits,fall_distance_bits;
 struct MCJDouble pos_x,pos_y,pos_z,motion_x,motion_y,motion_z;} mc_runtime_player;
struct MCWorldInfo{int spawn_x,spawn_y,spawn_z;};
struct {struct MCWorldInfo *info;} mc_runtime_world;
struct {int difficulty;} mc_options;int mc_difficulty(void){return mc_options.difficulty;}
struct MCItemStack mc_inventory_slots[40],mc_inventory_none;
int mc_inventory_selected,mc_inventory_health,mc_inventory_food,mc_inventory_air,mc_inventory_creative,mc_inventory_changed;
int mc_inventory_xp_level,mc_inventory_xp_total;float mc_inventory_xp_progress,mc_inventory_food_saturation;
void mc_inventory_empty(struct MCItemStack *s){s->id=0;s->count=0;s->damage=0;s->tag_offset=0;s->tag_bytes=0;}
void mc_inventory_copy(struct MCItemStack *t,struct MCItemStack *f){*t=*f;}
struct MCItemStack *mc_inventory_current(void){return &mc_inventory_slots[mc_inventory_selected];}
int mc_items_add_to_inventory(struct MCItemStack *s){int i;for(i=0;i<36;i++)if(mc_inventory_slots[i].count>0&&mc_inventory_slots[i].id==s->id&&mc_inventory_slots[i].count<64){mc_inventory_slots[i].count++;return 1;}
 for(i=0;i<36;i++)if(mc_inventory_slots[i].count<=0){mc_inventory_slots[i]=*s;return 1;}return 0;}
int mc_inventory_armor_value(void){int i,v=0;for(i=36;i<40;i++)if(mc_inventory_slots[i].count>0)v+=mc_item_armor_points(mc_inventory_slots[i].id);return v;}
struct MCWorldItem{struct MCJDouble motion[3];int delay;} mc_test_item;
struct MCJavaRandom mc_world_rand,mc_entity_rand;
int mc_items_seeded=1;void mc_items_seed(void){}
float mc_items_randf(struct MCJavaRandom *r){return mc_java_random_next_float(r);}
int mc_items_randi(struct MCJavaRandom *r,int b){return mc_java_random_next_int_bound(r,b);}
void mc_fluid_bucket(struct MCItemStack *s){}
void mc_lily_use(struct MCItemStack *s){} void mc_fluid_bottle(struct MCItemStack *s){}
void mc_items_need_icon(int id,int damage){} int mc_items_add_to_inventory(struct MCItemStack *s);
int mc_animal_ride; void mc_bed_wake(int now,int spawn){} void mc_bed_update(void){} void mc_bow_release(int used){} int mc_bow_ready(void){return 1;}
int mc_tp_atan2(int y,int x){return 0;} int mc_fp_gt(int a,int b){return 0;} int mc_fp_div(int a,int b){return 0;}
int mc_items_enchant(struct MCItemStack *s,int e){return 0;}
void mc_items_store(struct MCJDouble *d,int h){}
struct MCWorldItem *mc_items_spawn(int x,int y,int z,int id,int count,int damage,int to,int tb){return &mc_test_item;}
void mc_creative_hotbar(void){}
int potions;void mc_edit_say(char *t){if(strstr(t,"Potion"))potions++;}
struct MCMenuButton{int id,x_position,y_position,width,height,enabled,draw_button;char *display_string;};
int mc_hud_hardcore;
void mc_ui_fill(int x,int y,int w,int h,uint c){} void mc_world_append_int(char *o,int c,int v){}
void mc_menu_draw_string(char *t,int x,int y,uint c){} void mc_menu_draw_centered_string(char *t,int x,int y,uint c){}
void mc_menu_draw_button(struct MCMenuButton *b){} int mc_menu_font_width(char *t){return 0;}
int mc_menu_button_hovered(struct MCMenuButton *b){return 0;}
void mc_menu_draw_transformed_string(char *t,float x,float y,float tx,float ty,float s,float a,uint c,int sh){}
int mc_runtime_try_get_block(int x,int y,int z,uint *id){*id=0;return 1;}
int mc_runtime_try_get_metadata(int x,int y,int z,uint *m){*m=0;return 1;}
struct {int material;} mc_blocks[256];
int mc_player_normal_cube(int x,int y,int z){return 0;} int mc_player_on_ladder(void){return 0;}
int mc_tick_rained_on(int x,int y,int z){return 0;} void mc_portal_stand(int inside){}
void mc_vm_rotate(int a,float d){} float narm_cos(float a){return cosf(a);} float narm_sin(float a){return sinf(a);}
float mc_math_sin(float v){return sinf(v);} float mc_math_cos(float v){return cosf(v);}
uint narm_micros(void){return 1;} void mc_player_init(void){}
int mc_save_player_present,mc_save_player_extra_len;
@SURVIVAL@
static char drops[4096];
static void st(char *o,struct MCItemStack *s){if(s->count<=0)strcpy(o,"-");else sprintf(o,"%d:%d:%d",s->id,s->damage,s->count);}
static void dump(void){char b[64];int i;
 if(mc_sv_drops_pending){mc_sv_drops_pending=0;for(i=0;i<40;i++)if(mc_sv_death_items[i].count>0){st(b,&mc_sv_death_items[i]);
  if(drops[0])strcat(drops,", ");strcat(drops,b);strcat(drops,"r");}}
 printf("S %d %d %d %d %d %d %d %d %d %d %d",mc_inventory_health,mc_survival.hearts_life,mc_survival.last_damage,mc_survival.hurt_time,
  mc_survival.prev_health,mc_survival.armor_carry,mc_inventory_food,*(int *)&mc_inventory_food_saturation,*(int *)&mc_survival.food_exhaustion,
  mc_survival.food_timer,mc_survival.prev_food);
 st(b,&mc_inventory_slots[0]);printf(" use %d held %s armor",mc_inventory_health>0&&mc_survival.use_count>0,b); /* 1.0 lets go a tick after death */
 for(i=36;i<40;i++){st(b,&mc_inventory_slots[i]);printf(" %s",b);}
 printf(" potions %d drops [%s]\n",potions,drops);}
int main(int argc,char **argv){
 FILE *f;char line[256],cmd[16];int i,a,b,c;char src[16];
 if(!strcmp(argv[1],"facts")){for(i=0;i<MC_FOOD_COUNT;i++)printf("F %d %d %d %d %d %d\n",mc_food_table[i*6],mc_food_table[i*6+1],
  mc_food_table[i*6+2],mc_food_table[i*6+3],mc_food_table[i*6+4],mc_food_table[i*6+5]);return 0;}
 f=fopen(argv[2],"r");
 while(fgets(line,sizeof line,f)){
  a=b=c=0;src[0]=0;if(sscanf(line,"%15s",cmd)<1)continue;
  if(!strcmp(cmd,"begin")){int creative;sscanf(line,"%*s %d %d %d",&a,&b,&creative);
   for(i=0;i<40;i++)mc_inventory_empty(&mc_inventory_slots[i]);memset(&mc_survival,0,sizeof mc_survival);
   mc_survival.prev_food=20;mc_survival.use_slot=-1;mc_inventory_selected=0;mc_inventory_health=20;mc_inventory_food=20;
   mc_inventory_food_saturation=5.0f;mc_inventory_air=300;mc_inventory_creative=creative;mc_player.mayfly=creative;mc_options.difficulty=b;
   mc_java_random_seed_u32(&mc_world_rand,(uint)a);mc_java_random_seed_u32(&mc_entity_rand,7);mc_java_random_seed_u32(&mc_sv_enchant_rand,1);
   potions=0;drops[0]=0;mc_sv_drops_pending=0;printf("begin %d\n",a);continue;}
  if(!strcmp(cmd,"armor")){sscanf(line,"%*s %d %d %d",&a,&b,&c);struct MCItemStack *s=&mc_inventory_slots[36+a];s->id=b;s->count=1;s->damage=c;s->tag_offset=0;s->tag_bytes=0;continue;}
  if(!strcmp(cmd,"held")){sscanf(line,"%*s %d %d %d",&a,&b,&c);struct MCItemStack *s=&mc_inventory_slots[0];s->id=a;s->count=b;s->damage=c;s->tag_offset=0;s->tag_bytes=0;continue;}
  if(!strcmp(cmd,"food")){sscanf(line,"%*s %d %d",&a,&b);mc_inventory_food=a;mc_inventory_food_saturation=*(float *)&b;continue;}
  if(!strcmp(cmd,"atk")){static const char *names[10]={@NAMES@};sscanf(line,"%*s %15s %d",src,&a);
   for(i=0;i<10;i++)if(!strcmp(src,names[i]))mc_sv_attack(i,a);}
  else if(!strcmp(cmd,"tick")){if(mc_survival.hurt_time>0)mc_survival.hurt_time--;if(mc_survival.hearts_life>0)mc_survival.hearts_life--;}
  else if(!strcmp(cmd,"update"))mc_sv_food_update();
  else if(!strcmp(cmd,"exh")){sscanf(line,"%*s %d",&a);mc_sv_exhaust(*(float *)&a);}
  else if(!strcmp(cmd,"heal")){sscanf(line,"%*s %d",&a);mc_sv_heal(a);}
  else if(!strcmp(cmd,"fall")){sscanf(line,"%*s %d",&a);mc_sv_fall(*(float *)&a);}
  else if(!strcmp(cmd,"use"))mc_sv_use_item_click();
  else if(!strcmp(cmd,"stop"))mc_sv_clear_use();
  else if(!strcmp(cmd,"finish")){if(mc_survival.use_count>0)mc_sv_finish_eating();}
  dump();
 }
 return 0;}
'''

FOODS = [260, 282, 297, 319, 320, 322, 349, 350, 357, 360, 363, 364, 365, 366, 367, 375, 335, 1, 280,
         (373, 0), (373, 16), (373, 8193), (373, 8197), (373, 8204), (373, 8206), (373, 8260)]
SWORDS = [267, 268, 272, 276, 283]


def run(cmd, **kw):
    r = subprocess.run([str(x) for x in cmd], capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit(f'{cmd[0]} failed:\n{r.stderr[-6000:]}')
    return r.stdout


def fbits(x):
    import struct
    return struct.unpack('<i', struct.pack('<f', x))[0]


def scenarios(rng, count):
    out = []
    for n in range(count):
        out.append(f'begin {rng.randrange(1, 1 << 30)} {rng.randrange(4)} {1 if rng.random() < .08 else 0}')
        for k in range(4):
            if rng.random() < .5:
                kind = rng.randrange(5)
                out.append(f'armor {k} {298 + kind * 4 + (3 - k)} {rng.randrange(0, 40) if rng.random() < .7 else 0}')
        if rng.random() < .3:
            out.append(f'food {rng.randrange(0, 21)} {fbits(rng.choice([0.0, 0.5, 1.0, 3.0, 5.0]))}')
        for _ in range(rng.randrange(10, 60)):
            r = rng.random()
            if r < .30:
                out.append(f'atk {rng.choice(SOURCES)} {rng.choice([1, 1, 2, 3, 4, 6, 9, 15, 25])}')
            elif r < .50:
                out.append('tick')
            elif r < .62:
                out.append('update')
            elif r < .72:
                out.append(f'exh {fbits(rng.choice([0.3, 0.8, 0.2, 0.025, 4.5, 12.0, 0.015]))}')
            elif r < .78:
                out.append(f'heal {rng.randrange(1, 5)}')
            elif r < .84:
                out.append(f'fall {fbits(rng.uniform(0, 30))}')
            else:
                food = rng.choice(FOODS)
                if rng.random() < .15:  # blows while blocking
                    out.append(f'held {rng.choice(SWORDS)} 1 0')
                    out.append('use')
                    out += [f'atk {rng.choice(SOURCES)} {rng.randrange(1, 20)}'] * rng.randrange(1, 4) + ['stop']
                    continue
                out.append(f'held {food[0]} {rng.randrange(1, 4)} {food[1]}' if isinstance(food, tuple) else f'held {food} {rng.randrange(1, 4)} 0')
                out.append('use')
                out.append('finish')
            if rng.random() < .1:
                out.extend(['tick'] * 12 + ['update'] * 80)
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--minecraft', type=Path, default=table_tool.DEFAULT)
    ap.add_argument('--scenarios', type=int, default=600)
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    mc = a.minecraft
    bin_dir, jar = mc / 'minecraft/bin', mc / '1.0.jar'
    with tempfile.TemporaryDirectory(prefix='mc10-survival-') as work:
        work = Path(work)
        (work / 'SurvivalOracle.java').write_text(JAVA)
        run(['javac', '-nowarn', '-cp', bin_dir, '-d', work, work / 'SurvivalOracle.java'])
        cp = os.pathsep.join([str(bin_dir), str(work), str(jar)])
        src = lambda n: (HERE / 'src' / n).read_text()
        inventory = src('mc10_inventory.tc')
        state = inventory[inventory.index('struct MCSurvival {'):inventory.index('struct MCSurvival mc_survival;') + 30]
        code = C.replace('@U64@', src('mc10_u64.tc')).replace('@DOUBLE@', src('mc10_java_double.tc')).replace('@RANDOM@', src('mc10_java_random.tc')) \
                .replace('@ITEMS@', src('mc10_items.tc')).replace('@STATE@', state) \
                .replace('@SURVIVAL@', src('mc10_survival.tc')).replace('@NAMES@', ','.join(f'"{s}"' for s in SOURCES))
        (work / 'survival.c').write_text(code)
        exe = work / 'survival.exe'
        run(['gcc', '-O1', '-w', '-fno-strict-aliasing', '-o', exe, work / 'survival.c', '-lm'])
        java_facts = sorted(l for l in run(['java', '-cp', cp, 'SurvivalOracle', 'facts']).splitlines() if l.startswith('F '))
        c_facts = sorted(run([exe, 'facts']).splitlines())
        assert java_facts == c_facts, f'food table differs:\n{java_facts}\n{c_facts}'
        print(f'PASS food table: {len(java_facts)} ItemFood items (heal, saturation, always edible, potion, chance)')
        text = scenarios(random.Random(a.seed), a.scenarios)
        (work / 'scenarios.txt').write_text(text)
        java = [l for l in run(['java', '-cp', cp, 'SurvivalOracle', 'run', work / 'scenarios.txt']).splitlines() if l.split()[0] in ('begin', 'S')]
        port = run([exe, 'run', work / 'scenarios.txt']).splitlines()
        assert len(java) == len(port), (len(java), len(port))
        ops = [l for l in text.splitlines() if l.split()[0] not in ('armor', 'held', 'food')]
        for n, (x, y) in enumerate(zip(java, port)):
            if x != y:
                raise AssertionError(f'state {n} after "{ops[n]}" differs\n java {x}\n port {y}\n ' + '\n '.join(ops[max(0, n - 8):n + 1]))
        deaths = sum(1 for p, q in zip(java, java[1:]) if q.startswith('S') and q.split(' drops ')[1] != (p.split(' drops ')[1] if p.startswith('S') else '[]'))
        eaten = sum(1 for o, s in zip(ops, java) if o == 'finish')
        print(f'PASS survival: {len(java)} states identical ({a.scenarios} players, {eaten} eating attempts, {deaths} deaths that dropped items)')


if __name__ == '__main__':
    main()
