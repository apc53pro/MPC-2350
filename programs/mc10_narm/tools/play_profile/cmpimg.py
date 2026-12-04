import sys,struct,zlib
def load(p):
    d=open(p,'rb').read(); return struct.unpack('<%dH'%(len(d)//2),d)
def rgb(v): return ((v>>11)<<3,((v>>5)&63)<<2,(v&31)<<3)
def png(path,px,w=640,h=480):
    raw=b''.join(b'\0'+bytes(c for v in px[y*w:(y+1)*w] for c in rgb(v)) for y in range(h))
    ch=lambda t,d:struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d)&0xffffffff)
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(raw,6))+ch(b'IEND',b''))
a=load(sys.argv[1]);b=load(sys.argv[2])
diff=[i for i in range(len(a)) if a[i]!=b[i]]
print('differing pixels',len(diff),'of',len(a))
if diff:
    ys=[i//640 for i in diff];xs=[i%640 for i in diff]
    print('bbox x',min(xs),max(xs),'y',min(ys),max(ys))
    mx=max(max(abs(p-q) for p,q in zip(rgb(a[i]),rgb(b[i]))) for i in diff); print('max channel diff',mx)
png(sys.argv[1]+'.png',a);png(sys.argv[2]+'.png',b)
d=[0xffff if a[i]!=b[i] else (a[i]>>1)&0x7bef for i in range(len(a))];png(sys.argv[2]+'.diff.png',d)
