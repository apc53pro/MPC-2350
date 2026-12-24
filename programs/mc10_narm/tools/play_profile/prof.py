"""prof.py IMAGE MAP BLOCKS: instruction counts per function."""
import sys,bisect,collections
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[5] / 'Compiler_For_NARM' / 'tools'))
import narm_image
image=narm_image.NarmImage(open(sys.argv[1],'rb').read());place=narm_image.harness_placement(image)
syms=[]
for l in open(sys.argv[2]):
    sec,off,name=l.split()[:3]
    if narm_image.MAP_SECTIONS[sec] in narm_image.CODE_SECTIONS: syms.append((place[narm_image.MAP_SECTIONS[sec]]+int(off,16),name))
syms.sort(); starts=[a for a,_ in syms]
fn=collections.Counter()
for l in open(sys.argv[3]):
    a,c=l.split(); a=int(a,16); i=bisect.bisect_right(starts,a)-1
    fn[syms[i][1] if i>=0 else '?']+=int(c)
tot=sum(fn.values())
for f,c in fn.most_common(int(sys.argv[4]) if len(sys.argv)>4 else 40): print(f'{c:12,} {100*c/tot:5.1f}%  {f}')
print(f'total {tot:,}')
