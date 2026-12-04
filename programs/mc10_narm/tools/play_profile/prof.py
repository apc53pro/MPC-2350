import sys,bisect,collections
syms=[]
for l in open(sys.argv[1]):
    sec,off,name=l.split(); syms.append(((0x20000000 if sec=='fast' else 0x100000)+int(off,16),name))
syms.sort(); starts=[a for a,_ in syms]
fn=collections.Counter()
for l in open(sys.argv[2]):
    a,c=l.split(); a=int(a,16); i=bisect.bisect_right(starts,a)-1
    fn[syms[i][1] if i>=0 else '?']+=int(c)
tot=sum(fn.values())
for f,c in fn.most_common(int(sys.argv[3]) if len(sys.argv)>3 else 40): print(f'{c:12,} {100*c/tot:5.1f}%  {f}')
print(f'total {tot:,}')
