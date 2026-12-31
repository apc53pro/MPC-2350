"""Execute general NARM instruction-selection regressions in Unicorn.

Expected wide integers, memory images, and binary32 results are generated
independently in Python. Requires unicorn and capstone; no RP2350 emulator.
"""
import argparse
import math
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent / 'tools'))
import narm_image  # noqa: E402

ROOT = Path(__file__).resolve().parent
MASK = 0xffffffff

def bits(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]

def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]

def signed(value):
    return value if value < 0x80000000 else value - 0x100000000

def hashed(values):
    result = 2166136261
    for value in values:
        result = ((result ^ value) * 16777619) & MASK
    return result

def execute(path, force_polls=False, fast_in_sram=(True, True)):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
        UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R7, UC_ARM_REG_R9,
        UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR,
        UC_ARM_REG_PC, UC_ARM_REG_FPEXC, UC_ARM_REG_S0)
    data = path.read_bytes()
    u32 = lambda offset: struct.unpack_from('<I', data, offset)[0]
    align = lambda n: (n + 4095) & ~4095
    text, arena, ctx, stack, stop, poll = 0x100000, 0x2000000, 0x3000000, 0x4000000, 0x3001000, 0x3001100
    fast_text = 0x20000000 if fast_in_sram[0] else 0x11600000
    fast_data = 0x20040000 if fast_in_sram[1] else 0x11800000
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    for addr, size in ((arena, 0x800000), (ctx, 0x2000), (stack, 0x10000)):
        uc.mem_map(addr, size)
    loaded = narm_image.load_unicorn(uc, data, text=text, data=arena, fast=fast_data, code_sram=fast_text)
    uc.mem_write(stop, b'\x70\x47'); uc.mem_write(poll, b'\x70\x47')
    if force_polls:
        for address, value in ((ctx+40, ctx+0x200), (ctx+0x200, 1), (ctx+8, ctx+0x100), (ctx+0x100+20, poll|1)):
            uc.mem_write(address, struct.pack('<I', value))
    saved = {UC_ARM_REG_R4:0x44444444, UC_ARM_REG_R5:0x55555555,
             UC_ARM_REG_R7:0x77777777, UC_ARM_REG_R9:arena, UC_ARM_REG_R10:ctx, UC_ARM_REG_SP:stack+0xf000}
    if loaded.image.size(narm_image.FAST_DATA):
        saved[UC_ARM_REG_R11] = fast_data
    for reg, value in saved.items(): uc.reg_write(reg, value)
    uc.reg_write(UC_ARM_REG_LR, stop|1); uc.reg_write(UC_ARM_REG_FPEXC, 1<<30)
    counts = [0, 0]
    def hook(cpu, address, size, extra):
        counts[0] += 1
        if address == stop:
            cpu.emu_stop()
        elif address == poll:
            counts[1] += 1
            assert cpu.reg_read(UC_ARM_REG_R0) == ctx
            assert cpu.reg_read(UC_ARM_REG_R1) == 0
            assert cpu.reg_read(UC_ARM_REG_SP) % 8 == 0
            for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R12):
                cpu.reg_write(reg, 0xbad01234)
            for i in range(16): cpu.reg_write(UC_ARM_REG_S0+i, 0x7fc01234)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
    uc.hook_add(UC_HOOK_CODE, hook)
    uc.emu_start(loaded.entry, stop, count=20000000)
    assert uc.reg_read(UC_ARM_REG_PC) == stop, 'probe did not return'
    for reg, expected in saved.items():
        assert uc.reg_read(reg) == expected, ('ABI register changed', reg)
    assert uc.reg_read(UC_ARM_REG_R0) == 0, ('wrong result', path.name, uc.reg_read(UC_ARM_REG_R0))
    return counts

def wide_probe():
    rng = random.Random(314159)
    values = [0, 1, 0x7fffffff, 0x80000000, MASK, 0x10000, 0xffff]
    pairs = [(a, b) for a in values for b in values] + [(rng.getrandbits(32), rng.getrandbits(32)) for _ in range(128)]
    rows = []
    for a, b in pairs:
        ah, bh = rng.getrandbits(32), rng.getrandbits(32)
        product, sp = a*b, signed(a)*signed(b)
        wide = ((a | (ah<<32))*(b | (bh<<32))) & ((1<<64)-1)
        rows.append([a, b, ah, bh, product&MASK, product>>32, (sp>>32)&MASK, wide&MASK, wide>>32])
    table = ',\n'.join('{' + ','.join(str(x)+'u' for x in row) + '}' for row in rows)
    return '#include "narm.tch"\nunsigned rows[][9]={' + table + '};\n' + r'''
unsigned next_value;
unsigned next(void){next_value=next_value+1; return next_value;}
int main(void){
    unsigned pad[64];pad[63]=123; unsigned i,lo,hi,a,b;
    for(i=0;i<sizeof(rows)/sizeof(rows[0]);i=i+1){
        narm_umul32(rows[i][0],rows[i][1],&lo,&hi);
        if(lo!=rows[i][4] || hi!=rows[i][5])return 1;
        narm_smul32((int)rows[i][0],(int)rows[i][1],&lo,&hi);
        if(lo!=rows[i][4] || hi!=rows[i][6])return 2;
        a=rows[i][0];b=rows[i][2];
        narm_mul_u64(a,b,rows[i][1],rows[i][3],&a,&b);
        if(a!=rows[i][7] || b!=rows[i][8])return 3;
        narm_umul32(rows[i][0],rows[i][1],&a,&a);
        if(a!=rows[i][5])return 4;
    }
    narm_umul32(next(),next(),&lo,&hi);
    if(lo!=2 || hi!=0 || next_value!=2)return 5;
    return pad[63]-123;
}
'''

def early_exit_iv_probe():
    """Strength reduction must keep a counter whose derived index is still
    used after an early exit (MC10 furnace lookup, 2026-11-29: the
    increment was removed and every search returned row 0)."""
    rows = [4,1,1,0, 12,20,1,0, 14,266,1,0, 15,265,1,0, 16,263,1,0, 17,263,1,1,
            21,351,1,4, 56,264,1,0, 73,331,1,0, 81,351,1,2, 319,320,1,0, 337,336,1,0]
    init = ','.join(map(str, rows))
    return '#include "narm.tch"\n' + f'''
unsigned char pad[300]={{1}};
short s_tab[48]={{{init}}};
int i_tab[48]={{{init}}};
unsigned short u_tab[48]={{{init}}};
int s_find(int id){{int i;for(i=0;i<12;i=i+1)if(s_tab[i*4]==id)return s_tab[i*4+1];return -1;}}
int i_find(int id){{int i;for(i=0;i<12;i=i+1)if(i_tab[i*4]==id)return i_tab[i*4+1];return -1;}}
int u_find(int id){{int i;for(i=0;i<12;i=i+1)if(u_tab[i*4]==id)return u_tab[i*4+1];return -1;}}
int b_find(int id){{int i,k=-1;for(i=0;i<12;i=i+1){{if(i_tab[i*4]==id){{k=i*4+3;break;}}}}return k<0?-1:i_tab[k];}}
int g_find(int id){{int i;for(i=0;i<12;i=i+1)if(s_tab[i*4]==id)goto hit;return -1;hit:return s_tab[i*4+2]+i;}}
int main(void){{
    int r;
    for(r=0;r<12;r=r+1){{
        if(s_find(s_tab[r*4])!=s_tab[r*4+1])return 1+r;
        if(i_find(i_tab[r*4])!=i_tab[r*4+1])return 20+r;
        if(u_find(u_tab[r*4])!=u_tab[r*4+1])return 40+r;
        if(b_find(i_tab[r*4])!=i_tab[r*4+3])return 60+r;
        if(g_find(s_tab[r*4])!=s_tab[r*4+2]+r)return 80+r;
    }}
    if(s_find(5)!=-1||i_find(5)!=-1||b_find(5)!=-1||g_find(5)!=-1)return 100;
    return pad[0]-1;
}}
'''

def memory_probe():
    rng = random.Random(1729)
    model = [(i*93+71)&255 for i in range(2048)]
    operations = [('memmove', d, s, n) for d,s,n in
        [(0,0,0),(1,0,1),(0,1,3),(4,0,1024),(0,4,1024),
         (5,1,1023),(1,5,1023),(7,3,257),(3,7,257),(9,0,1024),(0,9,1024)]]
    for i in range(56):
        n = rng.choice([0,1,2,3,4,7,63,255,256,257,511,512,1024])
        kind = rng.choice(['memmove','memcpy','memset'])
        d = rng.randrange(0, 1000)
        s = rng.randrange(0,1000) if kind == 'memmove' else rng.randrange(-1000,1000) if kind == 'memset' else 1024+rng.randrange(8)
        if kind == 'memcpy': n = min(n,2048-s,1024-d)
        operations.append((kind,d,s,n))
    checks = []
    for i,(kind,d,s,n) in enumerate(operations):
        if kind == 'memset': model[d:d+n] = [s&255]*n
        else: model[d:d+n] = model[s:s+n]
        arg = str(s) if kind == 'memset' else '&buffer['+str(s)+']'
        checks.append(f'if({kind}(&buffer[{d}],{arg},{n})!=&buffer[{d}])return {i+1};'
                      f'if(hash()!= {hashed(model)}u)return {i+101};')
    initial = ','.join(str((i*93+71)&255) for i in range(2048))
    return '#include "narm.tch"\nunsigned char buffer[2048]={' + initial + '};\n' + r'''
unsigned hash(void){unsigned h=2166136261u;int i;for(i=0;i<2048;i=i+1)h=(h^buffer[i])*16777619u;return h;}
int main(void){
 if(memcpy((void*)0,(void*)0,0)!=(void*)0)return 300;
 if(memmove((void*)0,(void*)0,0)!=(void*)0)return 301;
 if(memset((void*)0,0,0)!=(void*)0)return 302;
''' + '\n'.join(checks) + '\nreturn 0;}\n'

def float_probe():
    rng = random.Random(271828)
    rows=[]
    for _ in range(128):
        a,b,c,d = [f32(math.ldexp(rng.uniform(-2,2),rng.randrange(-10,11))) for _ in range(4)]
        si,ui = signed(rng.getrandbits(32)), rng.getrandbits(32)
        results = [f32(f32(f32(a*b)+c)/f32(b-c)),
                   f32(a*f32(b+f32(c*f32(d+f32(a*b))))),
                   f32(-f32(f32(f32(a-c)*f32(b+d))+f32(si))),
                   f32(f32(f32(ui)+f32(a*b))+c)]
        rows.append([bits(x) for x in (a,b,c,d)]+[si&MASK,ui]+[bits(x) for x in results]+[int(f32(a+f32(b*c))<d)])
    table = ',\n'.join('{' + ','.join(str(x)+'u' for x in row) + '}' for row in rows)
    return '#include "narm.tch"\nunsigned rows[][11]={' + table + '};\n' + r'''
float identity(float x){return x;}
float (*indirect)(float)=identity;
int main(void){unsigned i;float a,b,c,d,v;unsigned *r;
for(i=0;i<sizeof(rows)/sizeof(rows[0]);i=i+1){
 r=rows[i];a=*((float*)&r[0]);b=*((float*)&r[1]);c=*((float*)&r[2]);d=*((float*)&r[3]);
 v=(a*b+c)/(b-c);if(*((unsigned*)&v)!=r[6])return 1;
 v=a*(b+(c*(d+(a*b))));if(*((unsigned*)&v)!=r[7])return 2;
 v=-((a-c)*(b+d)+(float)((int)r[4]));if(*((unsigned*)&v)!=r[8])return 3;
 v=(float)r[5]+a*b+c;if(*((unsigned*)&v)!=r[9])return 4;
 if((a+b*c<d)!=r[10])return 5;
 if(a+b*c<d){if(!r[10])return 6;}else if(r[10])return 7;
 v=a*indirect(b)+identity(c);if(*((unsigned*)&v)!=*((unsigned*)&(r[6]))) {
   float ref=a*b+c;if(v!=ref)return 8;
 }
}
// A float conversion in an index must not overwrite a live FP left operand.
float values[4];values[0]=3;values[1]=5;values[2]=7;values[3]=11;
float index=2;v=values[0]+values[(int)index]*values[1];if(v!=38)return 9;
float nan;unsigned nb=0x7fc01234u;nan=*((float*)&nb);
if(nan<0 || nan<=0 || nan>0 || nan>=0 || nan==nan || !(nan!=nan))return 10;
return 0;}
'''

def bits_probe():
    rng=random.Random(42)
    values=[0,1,0x80000000,MASK,0x12345678]+[rng.getrandbits(32) for _ in range(128)]
    rows=[]
    for n in values:
        rev=int.from_bytes(n.to_bytes(4,'little'),'big')
        rb=int(f'{n:032b}'[::-1],2)
        clz=32-n.bit_length()
        ctz=32 if n==0 else (n&-n).bit_length()-1
        rows.append([n,rev,rb,clz,ctz,(n>>9)&0x7ff,(signed(n)>>29)&7])
    table=','.join('{'+','.join(str(n)+'u' for n in r)+'}' for r in rows)
    return '#include "narm.tch"\nunsigned rows[][7]={'+table+'};\n'+r'''
int main(void){int i;for(i=0;i<sizeof(rows)/sizeof(rows[0]);i=i+1){unsigned *r=rows[i];
if(narm_bswap32(r[0])!=r[1])return 1;if(narm_rbit32(r[0])!=r[2])return 2;
if(narm_clz32(r[0])!=r[3])return 3;if(narm_ctz32(r[0])!=r[4])return 4;
if(((r[0]>>9)&0x7ff)!=r[5])return 5;if(((((int)r[0])>>29)&7)!=r[6])return 6;
}return 0;}
'''

def sqrt_probe():
    rng=random.Random(101)
    values=[0,0x80000000,1,0x7fffff,0x800000,0x3f800000,0x40000000,0x7f7fffff,0x7f800000]
    values += [rng.randrange(0x7f800000) for _ in range(128)]
    rows=[]
    for n in values:
        value=struct.unpack('<f',struct.pack('<I',n))[0]
        rows.append([n,bits(math.sqrt(value))])
    table=','.join('{'+','.join(str(n)+'u' for n in r)+'}' for r in rows)
    return '#include "narm.tch"\nunsigned rows[][2]={'+table+'};\n'+r'''
int main(void){int i;float x,y;for(i=0;i<sizeof(rows)/sizeof(rows[0]);i=i+1){
x=*((float*)&rows[i][0]);y=narm_sqrtf(x);if(*((unsigned*)&y)!=rows[i][1])return 1;
y=sqrtf(x);if(*((unsigned*)&y)!=rows[i][1])return 2;
}x=-1;y=narm_sqrtf(x);if(y==y)return 3;return 0;}
'''

def address_probe():
    return r'''
struct Cell {unsigned a;unsigned b;unsigned c;};
struct Cell cells[10];unsigned grid[3][5];unsigned calls;
unsigned next(void){calls=calls+1;return calls;}
int main(void){int pad[40];pad[39]=37;int i,j;
for(i=0;i<10;i=i+1){cells[i].a=i+11;cells[i].b=i+22;cells[i].c=i+33;}
for(i=0;i<3;i=i+1)for(j=0;j<5;j=j+1)grid[i][j]=i*5+j;
struct Cell *p=&cells[5];
if(p[-2].b!=25 || p[2].c!=40)return 1;
if(grid[next()][next()]!=7 || calls!=2)return 2;
unsigned k=1;cells[k++].c=123;if(k!=2 || cells[1].c!=123)return 3;
if((17+cells[next()].a)!=31 || calls!=3)return 4;
unsigned char bytes[16];unsigned short halves[16];
for(i=0;i<16;i=i+1){bytes[i]=i;halves[i]=i*100;}
for(i=0;i<16;i=i+1)if(bytes[i]!=i || halves[i]!=i*100)return 5;
return pad[39]-37;}
'''

def deep_float_probe():
    checks=[]
    for depth in range(2,20):
        expression='(float)ints[0]'
        expected=f32(16777217)
        for j in range(depth):
            expression=f'values[{j}]+({expression})'
            expected=f32(f32(0.25*(j+1))+expected)
        checks.append(f'v={expression};if(*((unsigned*)&v)!={bits(expected)}u)return {depth};')
    return 'float values[20]={' + ','.join(str(0.25*(j+1))+'f' for j in range(20)) + '};\n' + \
           'unsigned ints[1]={16777217u};\nint main(void){float v;\n'+'\n'.join(checks)+'\nreturn 0;}\n'

def run_sram_probe(compiler):
    source = r'''
#include "narm.tch"
int cold = 5;
__prefer_sram int hot = 7, scratch[20];
int *from_cold = &hot;
__prefer_sram int *from_hot = &cold;
__prefer_sram int work(int a, int b, int c, int d, int e);
int (*cold_callback)(int, int, int, int, int) = work;
int slow(int a, int b, int c, int d, int e) {
    return a + 2*b + 3*c + 4*d + 5*e + *from_cold;
}
__prefer_sram int (*hot_callback)(int, int, int, int, int) = slow;
__prefer_sram int helper(int value) { return value + *from_hot; }
int work(int a, int b, int c, int d, int e) {
    __prefer_sram static int calls = 1;
    if (scratch[19] != 0) return -1;
    memset(scratch, 0, sizeof(scratch));
    scratch[0] = slow(a, b, c, d, e);
    return helper(scratch[0] + hot_callback(a, b, c, d, e) + calls++);
}
int wrapper(void) { return work(1, 2, 3, 4, 5); }
__prefer_sram int main(void) {
    if (from_cold != &hot || from_hot != &cold || cold_callback != &work) return 1;
    if (wrapper() != 130) return 2;
    if (cold_callback(1, 2, 3, 4, 5) != 131) return 3;
    return 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='narm-sram-') as tmp:
        path = Path(tmp)/'placement.tc'
        image = path.with_suffix('.narm')
        path.write_text(source, encoding='utf-8')
        for level in range(4):
            subprocess.run([str(compiler), str(path), '-I', str(ROOT), f'-O{level}',
                            '-o', str(image)], check=True)
            placed = narm_image.NarmImage(image.read_bytes())
            assert placed.size(narm_image.CODE_SRAM_PREFER) or placed.size(narm_image.CODE_SRAM)
            assert placed.size(narm_image.FAST_DATA) > 0
            for text_sram in (True, False):
                for data_sram in (True, False):
                    execute(image, fast_in_sram=(text_sram, data_sram))
        path.write_text('int main(void) { __prefer_sram int x; return 0; }', encoding='utf-8')
        invalid = subprocess.run([str(compiler), str(path), '-o', str(image)],
                                 capture_output=True, text=True)
        assert invalid.returncode and 'needs static storage' in invalid.stderr
    print('SRAM placement: PASS at -O0..3 with code and data in all four tier combinations')


def run(compiler, selected=None):
    if not selected or 'sram' in selected:
        run_sram_probe(compiler)
        if selected:
            selected = [probe for probe in selected if probe != 'sram']
            if not selected:
                return
    from capstone import Cs,CS_ARCH_ARM,CS_MODE_THUMB,CS_MODE_MCLASS
    probes={'wide':wide_probe(),'memory':memory_probe(),'floats':float_probe(),'bits':bits_probe(),
            'sqrt':sqrt_probe(),'address':address_probe(),'deep_float':deep_float_probe(),
            'early_exit_iv':early_exit_iv_probe(),
            'user_definitions': 'void *memset(void *p,int v,unsigned n){return (void*)17;}\n'
                                'float sqrtf(float x){return x+1;}\n'
                                'int main(void){return memset((void*)0,0,0)!=(void*)17 || sqrtf(8)!=9;}\n'}
    required={'wide':{'umull','mla'},'memory':{'ldr','str'},'bits':{'rev','rbit','clz','ubfx'},'sqrt':{'vsqrt'}}
    if selected:
        probes={name:probes[name] for name in selected}
    counts={}
    with tempfile.TemporaryDirectory(prefix='narm-codegen-') as tmp:
        tmp=Path(tmp)
        for name,source in probes.items():
            path=tmp/(name+'.tc');path.write_text(source,encoding='utf-8')
            for level in range(4):
                output=tmp/f'{name}-{level}.narm'
                built=subprocess.run([str(compiler),str(path),'-I',str(ROOT),f'-O{level}','-o',str(output)],capture_output=True,text=True)
                assert built.returncode==0,built.stderr
                data=output.read_bytes();code=narm_image.NarmImage(data).section(narm_image.CODE_FLASH);off,size=code.file_offset,code.file_bytes
                decoder=Cs(CS_ARCH_ARM,CS_MODE_THUMB|CS_MODE_MCLASS)
                ops=list(decoder.disasm(data[off:off+size],0))
                assert sum(op.size for op in ops)==size,'invalid instruction encoding'
                mnemonics={op.mnemonic.split('.')[0] for op in ops}
                if level:
                    assert required.get(name,set())<=mnemonics,(name,mnemonics)
                    # A signed product is SMULL, or MUL with SMMUL for its high word.
                    if name=='wide':assert {'smull','smmul'}&mnemonics,(name,mnemonics)
                    assert not {'vfma','vfms','vmla','vmls'}&mnemonics,'unrequested FP contraction'
                counts[name,level]=execute(output,force_polls=(name=='memory'))
                if name=='memory':assert counts[name,level][1]>50,'scheduler polls were lost'
            print(name,'PASS -O0..3; ARM instruction count',counts[name,0][0],'->',counts[name,3][0],flush=True)
        invalid = [
            ('int *p;float f=1;int main(void){return (int)(p+f);}', 'pointer'),
            ('int *p;int main(void){return (int)(float)p;}', 'pointer'),
            ('int main(void){narm_umul32(1,2,(char*)0,(unsigned*)0);return 0;}', '32-bit'),
            ('int main(void){narm_mul_u64(1,2,3);return 0;}', 'argument'),
            ('int main(void){memcpy(1,(void*)0,2);return 0;}', 'argument'),
            ('int main(void){return narm_clz32(1.0f);}', 'integer'),
            ('int main(void){return (int)narm_sqrtf((float*)0);}', 'pointer'),
        ]
        for index,(source,message) in enumerate(invalid):
            path=tmp/f'invalid-{index}.tc';path.write_text('#include "narm.tch"\n'+source)
            for level in range(4):
                built=subprocess.run([str(compiler),str(path),'-I',str(ROOT),f'-O{level}','-o',str(tmp/'bad.narm')],capture_output=True,text=True)
                assert built.returncode!=0 and message in built.stderr,(index,level,built.stderr)
        print('Invalid types/arity: PASS (28 rejected images)')
    print(f'General code generation: PASS ({len(probes)*4} executed images, arithmetic/memory/ABI/encodings)')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler',type=Path,default=ROOT/'narmcc.exe')
    parser.add_argument('--probe',action='append',help='Run only the named probe (repeatable)')
    args=parser.parse_args();run(args.compiler.resolve(),args.probe)
