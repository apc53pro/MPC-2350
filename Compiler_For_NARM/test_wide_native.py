from pathlib import Path
import random,subprocess,sys
sys.path.insert(0,str(Path(__file__).parent.parent/'arm_tools'))
from narmcc_codegen_execution_tests import execute
r=Path(__file__).resolve().parent;rng=random.Random(1771);mask=(1<<64)-1
rows=[]
for i in range(96):
    a,b=rng.getrandbits(64),rng.getrandbits(64);n=i%64
    sa=a if a<(1<<63) else a-(1<<64)
    sb=b if b<(1<<63) else b-(1<<64)
    rows.append([a,b,(a+b)&mask,(a-b)&mask,(a*b)&mask,a&b,a|b,a^b,(a<<n)&mask,a>>n,(sa>>n)&mask,(-a)&mask,(~a)&mask,n,int(a<b),int(sa<sb)])
table=',\n'.join('{'+','.join(str(v)+'ULL' for v in row)+'}' for row in rows)
source='''unsigned long long rows[][16]={'''+table+'''};
long long identity(long long x){return x;}
unsigned long long combine(int a,unsigned long long b,int c,unsigned long long d,int e,unsigned long long f){return a+b+c+d+e+f;}
unsigned long long (*indirect)(int,unsigned long long,int,unsigned long long,int,unsigned long long)=combine;
int main(void){unsigned i;unsigned long long a,b,x;long long s;
for(i=0;i<96;i=i+1){unsigned long long *p=rows[i];a=p[0];b=p[1];
if(a+b!=p[2])return 1;if(a-b!=p[3])return 2;if(a*b!=p[4])return 3;
if((a&b)!=p[5] || (a|b)!=p[6] || (a^b)!=p[7])return 4;
if((a<<p[13])!=p[8] || (a>>p[13])!=p[9] || (((long long)a)>>p[13])!=(long long)p[10])return 5;
if((0ULL-a)!=p[11] || (~a)!=p[12])return 6;
if((a<b)!=p[14] || (((long long)a)<((long long)b))!=p[15])return 7;
if((unsigned long long)identity((long long)a)!=a)return 8;
x=a;x+=b;if(x!=p[2])return 9;x=a;x*=b;if(x!=p[4])return 10;
x=a;if(x++!=a || x!=a+1)return 11;if(--x!=a)return 12;
}
if(combine(1,0x100000000ULL,3,0x200000000ULL,5,0x300000000ULL)!=0x600000009ULL)return 13;
if(17+indirect(1,0x100000000ULL,3,0x200000000ULL,5,0x300000000ULL)!=0x60000001aULL)return 14;
if(sizeof(long long)!=8 || sizeof(double)!=8 || sizeof(float)!=4 || sizeof(long)!=4)return 15;
s=-9223372036854775807LL-1;if((unsigned long long)s!=0x8000000000000000ULL)return 16;
if((long long)-2147483647-1!=-2147483648LL)return 17;
if((unsigned long long)(int)-1!=0xffffffffffffffffULL)return 18;
double values[3]={1.25,-0.0,3.0};unsigned *words=(unsigned*)values;
if(words[0]!=0 || words[1]!=0x3ff40000u || words[2]!=0 || words[3]!=0x80000000u)return 19;
return 0;}
'''
p=r/'native_wide.tc';p.write_text(source)
compiler=r/(sys.argv[1] if len(sys.argv)>1 else 'narmcc.exe')
for level in range(4):
    output=r/f'native_wide-{level}.narm'
    built=subprocess.run([str(compiler),str(p),f'-O{level}','-o',str(output)],capture_output=True,text=True)
    assert built.returncode==0,built.stderr
    print(level,execute(output),flush=True)
