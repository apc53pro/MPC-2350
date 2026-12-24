"""Execute actual Thumb code to catch call-register corruption (requires unicorn)."""
import argparse
import struct
import subprocess
import tempfile
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent / 'tools'))
import narm_image  # noqa: E402

PROBES = {
    "indirect_rhs": """int inc(int x){return x+1;}
int (*target)(int)=inc;
int main(void){int x=9; return x+target(2)-12;}
""",
    "indirect_pointer_offset": """int offset(int x){return x+1;}
int (*target)(int)=offset;
int cells[4];
int main(void){int *p=cells; *(p+target(1))=42; return cells[2]-42;}
""",
    "indirect_rhs_large_frame": """int sum(int a,int b,int c,int d,int e,int f){return a+b+c+d+e+f;}
int (*target)(int,int,int,int,int,int)=sum;
int main(void){int pad[40];pad[39]=9;return pad[39]+target(1,2,3,4,5,6)-30;}
""",
    "four_registers": """int check(int a,int b,int c,int d){return a==11 && b==22 && c==33 && d==44?0:1;}
int main(void){int pad[40]; pad[39]=7; return check(11,22,33,44)+pad[39]-7;}
""",
    "stack_arguments": """int check(int a,int b,int c,int d,int e,int f){return a==11 && b==22 && c==33 && d==44 && e==55 && f==66?0:2;}
int main(void){int pad[40]; pad[39]=7; return check(11,22,33,44,55,66)+pad[39]-7;}
""",
    "indirect_call": """int check(int a,int b,int c,int d){return a==11 && b==22 && c==33 && d==44?0:3;}
int (*target)(int,int,int,int)=check;
int main(void){int pad[40]; pad[39]=7; return target(11,22,33,44)+pad[39]-7;}
""",
    "float_vertices": """int check(float x0,float y0,float z0,float u0,float v0,float x1,float y1,float z1,float u1,float v1,float x2,float y2,float z2,float u2,float v2,float x3,float y3,float z3,float u3,float v3,int mask){
return x0==9 && y0==72 && z0==15 && u0==16 && v0==15.99f && x1==9 && y1==72 && z1==14 && u1==16 && v1==0 && x2==10 && y2==72 && z2==14 && u2==31.99f && v2==0 && x3==10 && y3==72 && z3==15 && u3==31.99f && v3==15.99f && mask==1?0:4;}
int main(void){int pad[40]; pad[39]=7; return check(9,72,15,16,15.99f,9,72,14,16,0,10,72,14,31.99f,0,10,72,15,31.99f,15.99f,1)+pad[39]-7;}
""",
    "nested_calls": """int value(int x){return x+1;}
int check(int a,int b,int c,int d){return a==11 && b==22 && c==33 && d==44?0:5;}
int main(void){int pad[40]; pad[39]=7; return check(value(10),value(21),value(32),value(43))+pad[39]-7;}
""",
}

def execute(image_path):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_FPEXC
    image=image_path.read_bytes()
    u32=lambda offset:struct.unpack_from('<I',image,offset)[0]
    align=lambda n,a:(n+a-1)&~(a-1)
    text,arena,context,stack,stop=0x100000,0x2000000,0x3000000,0x4000000,0x3001000
    uc=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
    uc.mem_map(arena,0x800000);uc.mem_map(context,0x2000);uc.mem_map(stack,0x10000)
    loaded=narm_image.load_unicorn(uc,image,text=text,data=arena)
    uc.mem_write(stop,b'\x70\x47')
    uc.reg_write(UC_ARM_REG_R9,arena);uc.reg_write(UC_ARM_REG_R10,context)
    uc.reg_write(UC_ARM_REG_SP,stack+0xf000);uc.reg_write(UC_ARM_REG_LR,stop|1)
    uc.reg_write(UC_ARM_REG_FPEXC,1<<30)
    uc.hook_add(UC_HOOK_CODE,lambda u,a,s,d:u.emu_stop(),begin=stop,end=stop)
    uc.emu_start(loaded.entry,stop,count=2000000)
    assert uc.reg_read(UC_ARM_REG_PC)==stop, 'probe did not return'
    return uc.reg_read(UC_ARM_REG_R0)

def run_regressions(compiler, directory):
    total=0
    for name,source in PROBES.items():
        path=directory/(name+'.tc');path.write_text(source,encoding='utf-8')
        for level in range(4):
            output=directory/(name+f'-O{level}.narm')
            subprocess.run([str(compiler),str(path),f'-O{level}','-o',str(output)],check=True,capture_output=True)
            result=execute(output)
            assert result==0,f'{name} -O{level}: corrupted argument, exit={result}'
            total+=1
    print(f'NARM call argument execution: PASS ({total} ARM probes, -O0 through -O3)')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler',type=Path,default=Path(__file__).parent/'narmcc.exe')
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='narmcc-arm-args-') as tmp:
        run_regressions(args.compiler.resolve(),Path(tmp))
