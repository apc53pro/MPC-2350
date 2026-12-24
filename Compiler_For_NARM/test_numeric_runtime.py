"""Independent IEEE/64-bit vectors for the firmware's generic numeric service."""
import ctypes as C,math,random,shutil,struct,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parent
MASK=(1<<64)-1
def bits(v):return struct.unpack('<Q',struct.pack('<d',v))[0]
def value(v):return struct.unpack('<d',struct.pack('<Q',v))[0]
def single(v):return struct.unpack('<f',struct.pack('<I',v))[0]
def fbits(v):
    try:return struct.unpack('<I',struct.pack('<f',v))[0]
    except OverflowError:return 0xff800000 if v<0 else 0x7f800000
def load():
    source=ROOT/'numeric_fixture.cpp';dll=ROOT/'numeric_fixture.dll'
    header=(ROOT/'firmware/native_numeric_runtime.h')
    if not header.is_file():header=ROOT.parent/'MPC-2350_Firmware/native_numeric_runtime.h'
    if not header.is_file():header=ROOT.parent/'native_numeric_runtime.h'  # this folder is inside the firmware repository
    source.write_text('#include "'+header.as_posix()+'"\nextern "C" int numeric(unsigned op,unsigned *words){return narm_numeric::execute(op,words);}\nextern "C" unsigned long long strict_sqrt(unsigned long long bits){return narm_numeric::sqrt_strict(bits);}\nextern "C" unsigned long long strict_numeric(unsigned op,unsigned long long a,unsigned long long b){return op==0?narm_numeric::add_strict(a,b):op==1?narm_numeric::add_strict(a,b^0x8000000000000000ULL):op==2?narm_numeric::multiply_strict(a,b):narm_numeric::divide_strict(a,b);}\n')
    subprocess.run(['g++','-shared','-O2','-std=c++17','-ffp-contract=off',str(source),'-o',str(dll)],check=True,capture_output=True)
    lib=C.CDLL(str(dll));lib.numeric.argtypes=[C.c_uint32,C.POINTER(C.c_uint32)];lib.numeric.restype=C.c_int
    lib.strict_sqrt.argtypes=[C.c_uint64];lib.strict_sqrt.restype=C.c_uint64
    lib.strict_numeric.argtypes=[C.c_uint32,C.c_uint64,C.c_uint64];lib.strict_numeric.restype=C.c_uint64
    return lib
def run(lib):
    rng=random.Random(32768);count=0;strict_count=0
    def invoke(op,a,b=0):
        nonlocal count
        words=(C.c_uint32*6)(a&MASK,a>>32,b&MASK,b>>32,0xdeadbeef,0xdeadbeef)
        assert lib.numeric(op,words)==1
        count+=1;return words[4]|(words[5]<<32)
    raw=[0,1,2,0xfffffffffffff,0x10000000000000,0x10000000000001,
         0x3ff0000000000000,0x7fefffffffffffff,0x7ff0000000000000,0x7ff8000000000000]
    raw += [v|(1<<63) for v in raw]
    raw += [rng.getrandbits(64) for _ in range(3000)]
    for a in raw:
        x=value(a)
        for b in rng.sample(raw,7):
            y=value(b)
            for op,expected in [(0,x+y),(1,x-y),(2,x*y)]+([(3,x/y)] if y else []):
                actual=invoke(op,a,b)
                assert (math.isnan(expected) and math.isnan(value(actual))) or actual==bits(expected),(op,hex(a),hex(b),hex(actual),hex(bits(expected)))
                actual=lib.strict_numeric(op,a,b);strict_count+=1
                assert (math.isnan(expected) and math.isnan(value(actual))) or actual==bits(expected),('strict',op,hex(a),hex(b),hex(actual),hex(bits(expected)))
            for op,expected in enumerate((x==y,x!=y,x<y,x<=y,x>y,x>=y),5):
                assert invoke(op,a,b)==expected,('cmp',op,hex(a),hex(b))
        actual=invoke(16,a)
        assert (math.isnan(x) and math.isnan(single(actual))) or actual==fbits(x),('narrow',hex(a),hex(actual),hex(fbits(x)))
        if x>=0:
            expected=bits(math.sqrt(x));actual=lib.strict_sqrt(a)
            assert actual==expected,('strict sqrt',hex(a),hex(actual),hex(expected))
            assert invoke(4,a)==expected,('sqrt',hex(a))
        if math.isfinite(x):
            for op,width,unsigned in [(17,32,False),(18,32,True),(19,64,False),(20,64,True)]:
                lo=0 if unsigned else -(1<<(width-1));hi=(1<<width)-1 if unsigned else (1<<(width-1))-1
                expected=max(lo,min(hi,int(x)))&MASK
                assert invoke(op,a)==expected,('to int',op,hex(a))
    for _ in range(12000):
        a=rng.getrandbits(64);s=a if a<(1<<63) else a-(1<<64)
        assert invoke(14,a)==bits(float(s)),('i64->double',hex(a))
        assert invoke(15,a)==bits(float(a)),('u64->double',hex(a))
        assert invoke(21,a)==fbits(s),('i64->float',hex(a))
        assert invoke(22,a)==fbits(a),('u64->float',hex(a))
        f=rng.getrandbits(32);x=single(f);actual=invoke(11,f)
        assert (math.isnan(x) and math.isnan(value(actual))) or actual==bits(x),('widen',hex(f))
        b=rng.getrandbits(64);sb=b if b<(1<<63) else b-(1<<64)
        for op,expected in [(26,a//b),(28,a%b),(25,(abs(s)//abs(sb))*(-1 if (s<0)!=(sb<0) else 1))]:
            assert invoke(op,a,b)==expected&MASK,('divide',op,hex(a),hex(b))
    from fractions import Fraction
    def exact_integer_float(n):
        negative=n<0;n=abs(n);lo=0;hi=0x5f800000
        while lo<hi:
            mid=(lo+hi)//2
            if Fraction.from_float(single(mid))<n:lo=mid+1
            else:hi=mid
        if lo and Fraction(n)-Fraction.from_float(single(lo-1)) <= Fraction.from_float(single(lo))-n:
            lower=Fraction(n)-Fraction.from_float(single(lo-1));upper=Fraction.from_float(single(lo))-n
            if lower<upper or (lower==upper and ((lo-1)&1)==0):lo-=1
        return lo|(0x80000000 if negative else 0)
    for exponent in range(24,64):
        for delta in (-1,0,1):
            a=(1<<exponent)+(1<<(exponent-24))+delta
            if a<=MASK:
                assert invoke(22,a)==exact_integer_float(a),('direct u64 rounding',a)
                if a<1<<63:
                    assert invoke(21,a)==exact_integer_float(a)
                    assert invoke(21,(-a)&MASK)==exact_integer_float(-a)
    boundaries=[0,1,0x7ffffe,0x7fffff,0x800000,0x3effffff,0x3f800000,0x7f7ffffe]
    boundaries += [rng.randrange(0x7f7fffff) for _ in range(128)]
    for f in boundaries:
        midpoint=(single(f)+single(f+1))/2
        for step in (-2,-1,0,1,2):
            a=bits(midpoint)+step
            for sign in (0,1<<63):
                a_signed=a^sign
                assert invoke(16,a_signed)==fbits(value(a_signed)),('narrow tie',hex(a_signed))
    for a in (bits(0.),bits(-0.),bits(1.),bits(-1.),bits(float('inf')),bits(float('-inf'))):
        for b in (bits(0.),bits(-0.)):
            x=value(a);y=value(b)
            expected=float('nan') if x==0 else math.copysign(float('inf'),math.copysign(1.,x)*math.copysign(1.,y))
            actual=invoke(3,a,b)
            assert (math.isnan(expected) and math.isnan(value(actual))) or actual==bits(expected)
    print('Numeric runtime PASS',count,'independent service vectors;',strict_count,'forced strict arithmetic vectors, sqrt and dense rounding boundaries',flush=True)
if __name__=='__main__':run(load())
