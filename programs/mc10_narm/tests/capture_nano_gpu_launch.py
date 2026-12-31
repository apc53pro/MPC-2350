"""Replay the shipped NARM image up to its first title frame."""
import argparse
from pathlib import Path
import struct

from player_arm import execute
from native_numeric_probe import invoke
from test_nano_gpu import pack, read


class Launch:
    def __init__(self, image, features, back, seed, faults, recoverable):
        self.assets = (image.parent/"assets565.mc10").read_bytes()
        self.features = features
        self.back = back
        self.seed = seed
        self.trace = bytearray()
        self.pass_count = self.upload_count = self.fence_count = 0
        self.presented = False
        self.faults = faults
        self.recoverable = recoverable
        self.offline = False
        self.abort_calls = 0

    def install(self, cpu, context):
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                                       UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC)
        api, file, gpu = (context+offset for offset in (0x100,0x220,0x200))

        def hook(offset, callback):
            entry = context+offset
            cpu.mem_write(entry,b"\x70\x47")

            def dispatch(uc, address, size, data):
                cmd, address, words = (uc.reg_read(reg) for reg in (UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3))
                args = read(uc.mem_read(address,words*4),0,words) if words else ()
                result = callback(uc,cmd,address,words,args)
                uc.reg_write(UC_ARM_REG_R0,result & 0xffffffff)
                target = context+0x1000 if self.presented else uc.reg_read(UC_ARM_REG_LR)
                uc.reg_write(UC_ARM_REG_PC,target)

            cpu.hook_add(UC_HOOK_CODE,dispatch,begin=entry,end=entry)
            return entry|1

        def service(uc, cmd, ptr, words, args):
            if cmd == 0x12:
                return invoke(uc,ptr,words)
            if cmd == 0x11:
                buffer,size,storage = args
                path=b"/MC10/mc10_narm.narm"
                assert len(path)+1 <= size
                uc.mem_write(buffer,path+b"\0")
                uc.mem_write(storage,pack(0))
                return len(path)
            if cmd in (1,2):
                return 0
            if cmd == 3:
                return self.seed
            raise AssertionError(("core service",cmd,args))

        def storage(uc, cmd, ptr, words, args):
            if cmd == 0:
                return 0
            path = bytes(uc.mem_read(args[0],192)).split(b"\0",1)[0]
            assert path == b"/MC10/assets565.mc10", (cmd,path)
            if cmd == 1:
                return 1
            if cmd == 5:
                uc.mem_write(args[2],pack(len(self.assets)))
                return 0
            if cmd == 6:
                _,out,offset,size,_ = args
                chunk = self.assets[offset:offset+size]
                uc.mem_write(out,chunk)
                return len(chunk)
            raise AssertionError(("storage",cmd,args))

        def video(uc, cmd, ptr, words, args):
            if cmd == 0x104:
                assert self.offline
                if not self.recoverable:
                    return -1
                status=[0]*16
                status[8]=6
                uc.mem_write(args[0],pack(*status))
                return 0
            if cmd == 0x105:
                assert self.offline and not words
                self.abort_calls += 1
                if not self.recoverable:
                    return -1
                self.offline=False
                self.trace.clear()
                return 0
            assert not self.offline
            if cmd == 1:
                uc.mem_write(args[0],pack(0x20080400,0x800000,0x258000,1024,100,1048576,
                                          50400000,0,2,256,2,1024,2048,640,480,self.features))
            elif cmd == 0x100:
                return self.back
            elif cmd in (3,0x10b):
                target,source,size = args
                assert 0x280000 <= target <= 0x800000-size and 0 < size <= 956
                self.trace.extend(pack(cmd,target,size))
                self.trace.extend(uc.mem_read(source,size))
                self.upload_count += 1
            elif cmd == 4:
                self.trace.extend(pack(4,args[0],0))
                self.pass_count += 1
            elif cmd == 6:
                self.fence_count += 1
                if self.faults:
                    self.faults -= 1
                    self.offline = True
                    return -5
                self.trace.extend(pack(6,args[0],0))
            elif cmd == 7:
                assert self.pass_count and args[0]==self.back
                self.trace.extend(pack(0x108,*args))
                self.presented = True
            else:
                raise AssertionError(("video",cmd,args))
            return 0

        cpu.mem_write(context+8,pack(api))
        cpu.mem_write(api+16,pack(hook(0x1400,service)))
        cpu.mem_write(context+0x1700,b"\x00\x20\x70\x47")
        cpu.mem_write(api+20,pack(context+0x1701))
        cpu.mem_write(api+28,pack(context+0x1701))
        cpu.mem_write(context+56,pack(gpu))
        cpu.mem_write(gpu+8,pack(hook(0x1500,video)))
        cpu.mem_write(context+64,pack(file))
        cpu.mem_write(file+8,pack(hook(0x1600,storage)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("image",type=Path)
    parser.add_argument("trace",type=Path)
    parser.add_argument("--features",type=lambda value:int(value,0),default=0x3ff)
    parser.add_argument("--back",type=int,choices=(0,1),default=1)
    parser.add_argument("--seed",type=lambda value:int(value,0),default=41)
    parser.add_argument("--faults",type=int,choices=(0,1),default=0)
    parser.add_argument("--no-recovery",action="store_true")
    args = parser.parse_args()
    launch=Launch(args.image,args.features,args.back,args.seed,args.faults,not args.no_recovery)
    result=execute(args.image,launch.install)
    if args.faults:
        expected=5 if args.no_recovery else 106
        assert result==expected and not launch.presented
        assert launch.abort_calls==1 and launch.fence_count==1
        print(f"Faulted launch exits with status {result} after one GPU abort request")
    else:
        assert result==0 and launch.presented and launch.abort_calls==args.faults, (
            result, launch.presented, launch.abort_calls, launch.fence_count)
        args.trace.write_bytes(launch.trace)
        print(f"Title captured: {launch.upload_count} uploads, {launch.pass_count} passes, "
              f"{launch.fence_count} fences, {launch.abort_calls} aborts, back buffer {args.back}")
