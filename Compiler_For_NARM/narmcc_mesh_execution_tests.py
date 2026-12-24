"""Execute NARMCC's indexed-mesh call lowering, not an RP2350 emulator.

The Thumb probe intercepts the existing checked video-submit interface and
verifies all five actual argument words, missing-interface handling and errors.
Requires Unicorn, as do the existing call-argument regression probes.
"""
import argparse
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent / 'tools'))
import narm_image  # noqa: E402
import struct
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parent

def execute(path,mode,result,interface=True):
    from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE
    from unicorn.arm_const import (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,
        UC_ARM_REG_R3,UC_ARM_REG_R9,UC_ARM_REG_R10,UC_ARM_REG_SP,UC_ARM_REG_LR,
        UC_ARM_REG_PC,UC_ARM_REG_FPEXC)
    image=path.read_bytes();u32=lambda off:struct.unpack_from('<I',image,off)[0]
    align=lambda n,a:(n+a-1)&~(a-1)
    text,arena,ctx,stack,stop,submit=0x100000,0x2000000,0x3000000,0x4000000,0x3001000,0x3001100
    uc=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
    uc.mem_map(arena,0x800000);uc.mem_map(ctx,0x2000);uc.mem_map(stack,0x10000)
    loaded=narm_image.load_unicorn(uc,image,text=text,data=arena)
    uc.mem_write(stop,b'\x70\x47');uc.mem_write(submit,b'\x70\x47')
    if interface:
        uc.mem_write(ctx+56,struct.pack('<I',ctx+0x100))
        uc.mem_write(ctx+0x100+28,struct.pack('<I',submit|1))
    uc.reg_write(UC_ARM_REG_R9,arena);uc.reg_write(UC_ARM_REG_R10,ctx)
    uc.reg_write(UC_ARM_REG_SP,stack+0xf000);uc.reg_write(UC_ARM_REG_LR,stop|1)
    uc.reg_write(UC_ARM_REG_FPEXC,1<<30)
    calls=[]
    def hook(cpu,address,size,data):
        if address==stop:cpu.emu_stop();return
        if address!=submit:return
        assert cpu.reg_read(UC_ARM_REG_R0)==ctx
        assert cpu.reg_read(UC_ARM_REG_R1)==0x020c
        assert cpu.reg_read(UC_ARM_REG_R3)==5
        args=cpu.reg_read(UC_ARM_REG_R2)
        words=struct.unpack('<5I',bytes(cpu.mem_read(args,20)))
        assert words==(arena+0x100,arena+0x200,2,arena+0x300,mode),words
        calls.append(words)
        cpu.reg_write(UC_ARM_REG_R0,result&0xffffffff)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    uc.hook_add(UC_HOOK_CODE,hook)
    uc.emu_start(loaded.entry,stop,count=2000000)
    assert uc.reg_read(UC_ARM_REG_PC)==stop,'probe did not return'
    assert len(calls)==int(interface),'wrong service count'
    expected=result if interface else -1
    assert uc.reg_read(UC_ARM_REG_R0)==expected&0xffffffff,'service result changed'

def run(compiler):
    with tempfile.TemporaryDirectory(prefix='narm-mesh-lowering-') as tmp:
        tmp=Path(tmp);source=tmp/'mesh.tc';total=0
        for mode in (0,1,2):
            source.write_text('#include "narm.tch"\n'
                'unsigned count(void){return 2;}\n'
                f'unsigned mode(void){{return {mode};}}\n'
                'int main(void){int padding[96];padding[95]=17;'
                'int result=drawTexturedMesh((unsigned*)0x2000100,'
                '(unsigned*)0x2000200,count(),(float*)0x2000300,mode());'
                'return result+padding[95]-17;}\n',encoding='utf-8')
            for level in range(4):
                output=tmp/f'mesh-{mode}-{level}.narm'
                built=subprocess.run([str(compiler),str(source),'-I',str(ROOT),
                    f'-O{level}','-o',str(output)],capture_output=True,text=True)
                assert built.returncode==0,built.stderr
                for result in (0,73,-3):execute(output,mode,result);total+=1
                execute(output,mode,0,False);total+=1
        invalid=(
            ('drawTexturedMesh((float*)0,(unsigned*)0,0,(float*)0,0)', 'unsigned*'),
            ('drawTexturedMesh((unsigned*)0,(float*)0,0,(float*)0,0)', 'unsigned*'),
            ('drawTexturedMesh((unsigned*)0,(unsigned*)0,0,(unsigned*)0,0)', 'float*'),
            ('drawTexturedMesh((unsigned*)0,(unsigned*)0,0,(float*)0)', 'argument'),
        )
        for call,expected in invalid:
            source.write_text('#include "narm.tch"\nint main(void){return '+call+';}\n',encoding='utf-8')
            built=subprocess.run([str(compiler),str(source),'-I',str(ROOT),'-O3',
                '-o',str(tmp/'invalid.narm')],capture_output=True,text=True)
            assert built.returncode!=0 and expected in built.stderr,built.stderr
    print(f'Indexed mesh lowering: PASS {total} executed Thumb probes, all five '
          'arguments/modes/results/missing-interface, -O0..-O3; pointer types and arity rejected')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler',type=Path,default=ROOT/'narmcc.exe')
    args=parser.parse_args();run(args.compiler.resolve())
