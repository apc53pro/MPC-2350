from pathlib import Path
import random,subprocess,sys
ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT.parent/'arm_tools'))
from test_numeric_runtime import load
from test_wide_execution import execute
rng=random.Random(554)
program=r'''
struct Bits {unsigned long long prefix:5;unsigned long long value:37;long long sign:22;};
unsigned char initialized_byte=7;
unsigned long long zero_array[8];
unsigned long long edge_values[]={0,1,0x7fffffffULL,0xffffffffULL,0x100000000ULL,0x100000001ULL,0x7fffffffffffffffULL,0x8000000000000000ULL,0xffffffffffffffffULL};
int code(unsigned long long x){switch(x){case 0:return 1;case 0x100000000ULL:return 2;case -1:return 3;case 0x8000000000000000ULL:return 4;default:return 5;}}
int main(void){int i,j;unsigned long long a,b;long long sa,sb;
for(i=0;i<9;i=i+1)for(j=0;j<9;j=j+1){a=edge_values[i];b=edge_values[j];sa=(long long)a;sb=(long long)b;
 if((a<b)!=(i<j) || (a<=b)!=(i<=j) || (a>b)!=(i>j) || (a>=b)!=(i>=j))return 1;
 if((a==b)!=(i==j) || (a!=b)!=(i!=j))return 2;
 if((sa<sb)!=(i>=7?(j<7||i<j):(j<7&&i<j)))return 3;
 if((sa<=sb)!=(sa<sb||sa==sb) || (sa>=sb)!=(sa>sb||sa==sb))return 4;
}
if(code(0)!=1 || code(0x100000000ULL)!=2 || code(-1LL)!=3 || code(0x8000000000000000ULL)!=4 || code(7)!=5)return 5;
struct Bits fields={31,0x1fffffffffULL,-12345};
if(sizeof(fields)!=8 || fields.prefix!=31 || fields.value!=0x1fffffffffULL || fields.sign!=-12345)return 6;
fields.value=0x123456789ULL;fields.sign=-12;fields.prefix=3;
if(fields.prefix!=3 || fields.value!=0x123456789ULL || fields.sign!=-12)return 7;
if((fields.value=1ULL<<40)!=0 || fields.sign!=-12)return 8;
volatile float vf=3.5f;float old=vf++;if(vf!=4.5f || old!=3.5f)return 9;
volatile long long negative=-1;unsigned int u=0xffffffffu;
if(negative+u!=4294967294LL || negative<u!=1 || (long long)(unsigned)-1!=4294967295LL)return 10;
unsigned long long halfway=0x8000008000000001ULL;float rounded=(float)halfway;
if(*((unsigned*)&rounded)!=0x5f000001u)return 11;
double narrow=1.0;float left=3.0f;
long long numerator=7,divisor=3;
float result=left+(float)(int)(numerator/divisor);if(result!=5.0f)return 12;
unsigned *raw=(unsigned*)&narrow;if(raw[0]!=0 || raw[1]!=0x3ff00000u)return 13;
/* L is binary64 under either literal policy. */
double exact=0.3L;raw=(unsigned*)&exact;if(raw[0]!=0x33333333u || raw[1]!=0x3fd33333u || sizeof(0.3L)!=8)return 14;
return initialized_byte-7;}
'''
path=ROOT/'wide_edges.tc';path.write_text(program)
lib=load();compiler=ROOT/(sys.argv[1] if len(sys.argv)>1 else 'narmcc.exe')
for level in range(4):
 image=ROOT/f'wide_edges-{level}.narm'
 result=subprocess.run([str(compiler),str(path),'-I',str(ROOT),f'-O{level}','-o',str(image)],capture_output=True,text=True)
 assert result.returncode==0,result.stderr
 print(level,execute(image,lib),flush=True)
