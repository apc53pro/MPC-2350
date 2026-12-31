"""Item names for the tooltips of the container screens, from the local,
user-owned Minecraft 1.0 classes and language file.

Used by mc10_flash_pack.py; the result, mc10/item_names, is an asset like the
others and is never part of the sources. Little endian:
  u32 count
  count x {u32 item id << 16 | damage, u16 text offset, u16 rarity color code}
  texts: the lines of ItemStack.func_40712_q, each ended by 10, the text by 0
A damage without an entry of its own is called like damage 0. The ids from
0x8000 are the enchantments, those from 0x9000 their levels.
"""
from pathlib import Path
import os, struct, subprocess, tempfile

DUMPER = r'''
package net.minecraft.src;
import java.lang.reflect.*;import java.util.*;
public class NameDump{
 public static class P extends EntityPlayerSP{public P(){super(null,null,null,0);}}
 static void line(int id,int damage,String text,int color){StringBuilder b=new StringBuilder("N "+id+" "+damage+" "+color+" ");for(char c:text.toCharArray())b.append(String.format("%02x",(int)c));System.out.println(b);}
 static String text(ItemStack s){StringBuilder b=new StringBuilder();for(Object o:s.func_40712_q())b.append(o).append("\n");return b.toString();}
 public static void main(String[] a)throws Exception{
  if(Block.stone.blockID!=1)throw new Error("Block table");
  Field f=Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");f.setAccessible(true);
  P p=(P)((sun.misc.Unsafe)f.get(null)).allocateInstance(P.class);
  f=EntityPlayer.class.getDeclaredField("inventory");f.setAccessible(true);f.set(p,new InventoryPlayer(p));
  TreeMap<Integer,TreeSet<Integer>> all=new TreeMap<Integer,TreeSet<Integer>>();
  for(Item i:Item.itemsList)if(i!=null){TreeSet<Integer> t=new TreeSet<Integer>();t.add(0);if(i.getHasSubtypes()&&i!=Item.potion)for(int d=1;d<16;d++)t.add(d);all.put(i.shiftedIndex,t);}
  for(Object o:new ContainerCreative(p).itemList){ItemStack s=(ItemStack)o;all.get(s.itemID).add(s.getItemDamage());}
  for(int id:all.keySet()){String first=null;
   for(int d:all.get(id)){String t;int c;try{ItemStack s=new ItemStack(id,1,d);t=text(s);c=s.func_40707_s().field_40535_e;}catch(RuntimeException e){continue;}
    if(d==0)first=t;else if(t.equals(first))continue;
    line(id,d,t,c);}}
  for(Enchantment e:Enchantment.enchantmentsList)if(e!=null){String t=e.getTranslatedName(1),n=StatCollector.translateToLocal("enchantment.level.1");
   if(!t.endsWith(" "+n))throw new Error(t);line(0x8000+e.effectId,0,t.substring(0,t.length()-n.length()-1)+"\n",15);}
  for(int l=1;l<=10;l++)line(0x9000+l,0,StatCollector.translateToLocal("enchantment.level."+l)+"\n",15);
 }}
'''


def dump(minecraft: Path):
    bin_dir, jar = minecraft / 'minecraft/bin', minecraft / '1.0.jar'
    with tempfile.TemporaryDirectory(prefix='mc10-names-') as work:
        source = Path(work) / 'NameDump.java'
        source.write_text(DUMPER)
        subprocess.run(['javac', '-nowarn', '-cp', str(bin_dir), '-d', work, str(source)], check=True, capture_output=True)
        out = subprocess.run(['java', '-cp', os.pathsep.join([str(bin_dir), work, str(jar)]), 'net.minecraft.src.NameDump'],
                             check=True, capture_output=True, text=True).stdout
    rows = []
    for line in out.splitlines():
        if line.startswith('N '):
            _, item, damage, color, text = line.split(' ')
            rows.append((int(item), int(damage), int(color), bytes.fromhex(text)))
    return sorted(rows)


def build(minecraft: Path):
    rows, texts, where, entries = dump(minecraft), b'', {}, b''
    for item, damage, color, text in rows:
        if text not in where:
            where[text] = len(texts)
            texts += text + b'\0'
        entries += struct.pack('<IHH', item << 16 | damage, where[text], color)
    assert len(texts) < 65536 and len(rows) > 300
    return struct.pack('<I', len(rows)) + entries + texts
