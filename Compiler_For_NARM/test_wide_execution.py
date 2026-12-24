"""Execute real Thumb with the actual portable firmware numeric service."""
from pathlib import Path
import math,random,struct,subprocess,sys
ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT.parent/'arm_tools'))
from test_numeric_runtime import load,bits,value,MASK
sys.path.insert(0,str(ROOT/'tools'))
import narm_image  # noqa: E402

def execute(path,lib,fail_service=False):
 from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE
 from unicorn.arm_const import (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,
    UC_ARM_REG_R4,UC_ARM_REG_R5,UC_ARM_REG_R6,UC_ARM_REG_R7,UC_ARM_REG_R9,UC_ARM_REG_R10,
    UC_ARM_REG_R11,UC_ARM_REG_R12,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC,UC_ARM_REG_FPEXC,UC_ARM_REG_S0)
 import ctypes as C
 data=path.read_bytes();u32=lambda n:struct.unpack_from('<I',data,n)[0]
 align=lambda n:(n+4095)&~4095
 text,arena,ctx,stack,stop,invoke,poll,exitfn=0x100000,0x2000000,0x3000000,0x4000000,0x3001000,0x3001100,0x3001200,0x3001300
 uc=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
 for a,n in ((arena,0x800000),(ctx,0x2000),(stack,0x10000)):uc.mem_map(a,n)
 loaded=narm_image.load_unicorn(uc,data,text=text,data=arena)
 for a in (stop,invoke,poll,exitfn):uc.mem_write(a,b'\x70\x47')
 for a,n in ((ctx+8,ctx+0x100),(ctx+0x100+16,invoke|1),(ctx+0x100+20,poll|1),(ctx+0x100+24,exitfn|1),
             (ctx+40,ctx+0x200),(ctx+0x200,1)):uc.mem_write(a,struct.pack('<I',n))
 saved={UC_ARM_REG_R4:0x44444444,UC_ARM_REG_R5:0x55555555,UC_ARM_REG_R6:0x66666666,UC_ARM_REG_R7:0x77777777,
        UC_ARM_REG_R9:arena,UC_ARM_REG_R10:ctx,UC_ARM_REG_R11:0xbbbbbbbb,UC_ARM_REG_SP:stack+0xf000}
 for n in range(16,32):saved[UC_ARM_REG_S0+n]=0x3f800000+n
 for reg,v in saved.items():uc.reg_write(reg,v)
 uc.reg_write(UC_ARM_REG_LR,stop|1);uc.reg_write(UC_ARM_REG_FPEXC,1<<30)
 counts=[0,0,0];exits=[]
 def hook(cpu,a,n,d):
  counts[0]+=1
  if a==stop:cpu.emu_stop();return
  if a==exitfn:
   exits.append(cpu.reg_read(UC_ARM_REG_R1));cpu.emu_stop();return
  if a not in (invoke,poll):return
  assert cpu.reg_read(UC_ARM_REG_SP)%8==0
  assert cpu.reg_read(UC_ARM_REG_R0)==ctx
  result=0
  if a==invoke:
   counts[1]+=1
   assert cpu.reg_read(UC_ARM_REG_R1)==0x12
   assert cpu.reg_read(UC_ARM_REG_R3)==2
   op,pointer=struct.unpack('<2I',bytes(cpu.mem_read(cpu.reg_read(UC_ARM_REG_R2),8)))
   words=(C.c_uint32*6).from_buffer_copy(bytes(cpu.mem_read(pointer,24)))
   assert lib.numeric(op,words)==1
   cpu.mem_write(pointer,bytes(words))
   if fail_service:result=0xfffffffe
  else:counts[2]+=1
  for reg in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_R12):cpu.reg_write(reg,0xbad0ffff)
  for n in range(16):cpu.reg_write(UC_ARM_REG_S0+n,0x7fc01234)
  cpu.reg_write(UC_ARM_REG_R0,result);cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
 uc.hook_add(UC_HOOK_CODE,hook)
 uc.emu_start(loaded.entry,stop,count=20000000)
 if fail_service:
  assert exits==[0xfffffffe],exits;return counts
 assert not exits,exits
 assert uc.reg_read(UC_ARM_REG_PC)==stop,'no return'
 assert uc.reg_read(UC_ARM_REG_R0)==0,('result',path.name,uc.reg_read(UC_ARM_REG_R0))
 for reg,v in saved.items():assert uc.reg_read(reg)==v,('callee-saved register',reg,hex(uc.reg_read(reg)),hex(v))
 return counts

def source():
 rng=random.Random(123);samples=[0.0,-0.0,1.0,-1.0,1e-310,-1e-310,1e300,-1e300,float('inf'),float('-inf'),float('nan')]
 samples += [math.ldexp(rng.uniform(-2,2),rng.randrange(-500,501)) for _ in range(128)]
 rows=[]
 for a in samples:
  for b in rng.sample(samples,4):
   for op,result in [(0,a+b),(1,a-b),(2,a*b)]+([(3,a/b)] if b else []):rows.append([op,bits(a),bits(b),bits(result),int(math.isnan(result))])
   for op,v in enumerate((a==b,a!=b,a<b,a<=b,a>b,a>=b),5):rows.append([op,bits(a),bits(b),int(v),0])
  if a>=0:rows.append([4,bits(a),0,bits(math.sqrt(a)),0])
 table=',\n'.join('{'+','.join(str(v)+'ULL' for v in row)+'}' for row in rows)
 return '''#include "narm.tch"
unsigned long long rows[][5]={'''+table+'''};
double operate(int op,double a,double b){
 if(op==0)return a+b;if(op==1)return a-b;if(op==2)return a*b;if(op==3)return a/b;
 return sqrt(a);}
double rec(int n,double x){double a=x+0.25;double b=x-0.25; if(!n)return a+b;return rec(n-1,a)+b;}
unsigned long long integers[5]={0,1,0x8000000000000000ULL,0xffffffffffffffffULL,0x123456789abcdef0ULL};
int main(void){unsigned i;double a,b,v;unsigned long long actual;
for(i=0;i<sizeof(rows)/sizeof(rows[0]);i=i+1){unsigned long long *r=rows[i];a=*((double*)&r[1]);b=*((double*)&r[2]);
 if(r[0]<=4){v=operate((int)r[0],a,b);actual=*((unsigned long long*)&v);if(r[4]){if(v==v)return 1;}else if(actual!=r[3])return 2;}
 else {int result;if(r[0]==5)result=a==b;else if(r[0]==6)result=a!=b;else if(r[0]==7)result=a<b;
 else if(r[0]==8)result=a<=b;else if(r[0]==9)result=a>b;else result=a>=b;if((unsigned long long)result!=r[3])return 3;}
}
v=0.1;if(*((unsigned long long*)&v)!=0x3fb999999999999aULL)return 4;
float f=0.1;if(*((unsigned*)&f)!=0x3dcccccdu)return 5;
if(-0.0)return 6;if(!1.0)return 7;
v=rec(5,1.5);if(v!=14.25)return 8;
volatile double memory=1.5;v=memory++;if(v!=1.5||memory!=2.5)return 9;
memory+=0.125;if(memory!=2.625)return 10;
unsigned long long a64=integers[4];if(a64/65537ULL!=0x123444445678ULL)return 11;
if(a64%65537ULL!=0x8878ULL)return 12;
return 0;}
'''
def run(compiler):
 lib=load();p=ROOT/'wide_all.tc';p.write_text(source())
 for level in range(4):
  output=ROOT/f'wide_all-{level}.narm'
  built=subprocess.run([str(compiler),str(p),'-I',str(ROOT),f'-O{level}','-o',str(output)],capture_output=True,text=True)
  assert built.returncode==0,built.stderr
  print('wide+numeric -O'+str(level),execute(output,lib),flush=True)
  print('numeric failure exit',execute(output,lib,True),flush=True)
if __name__=='__main__':run(ROOT/(sys.argv[1] if len(sys.argv)>1 else 'narmcc.exe'))
