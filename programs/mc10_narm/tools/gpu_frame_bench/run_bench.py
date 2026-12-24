"""Run bench.narm on a dumped frame under Unicorn.

Counts Thumb instructions of the second (steady-state) frame, the decoded
heap bytes and the estimated WRITE_HEAP wire bytes, and optionally records
the GPU command trace for replay.exe. Textures are random, so any UV error
changes the replayed image.

  narmcc bench.tc -I <mc10_narm> -O3 --legacy-float-literals --stack-bytes 32768 -o bench.narm
  python run_bench.py bench.narm frame_0_0.bin [--trace out.bin] [--no-count] [--histogram out.txt]

Requires unicorn (MPC-2350_Firmware/build/mmbasic-gpu/python on PYTHONPATH)
and MC10_NUMERIC_HEADER for the numeric service. Wall time on the board is
not measured: about 3 cycles per instruction at 375 MHz was observed for
PSRAM-resident NARM code.
"""
import argparse
import collections
import random
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tests'))
from player_arm import execute
from native_numeric_probe import invoke

ATLAS, TEXP, MASKP, TAGP, TINT, AMASK, TMASK = (0x5a00000, 0x5400000, 0x5600000, 0x5700000,
                                                0x5800000, 0x5c00000, 0x5e00000)


def wire_size(data):
    """WRITE_HEAP payload size after the firmware's zero/short-word encoding."""
    size = 8
    words = [int.from_bytes(data[i:i+4].ljust(4, b'\0'), 'little') for i in range(0, len(data), 4)]
    for g in range(0, len(words), 4):
        size += 1
        for w in words[g:g+4]:
            if not w: continue
            if (w & 0xffffff80) in (0, 0xffffff80): size += 1
            elif (w & 0xffff8000) in (0, 0xffff8000): size += 2
            else: size += 4
    return size + 16


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('image', type=Path)
    parser.add_argument('frame', type=Path)
    parser.add_argument('--trace', type=Path)
    parser.add_argument('--histogram', type=Path)
    parser.add_argument('--no-count', action='store_true')
    args = parser.parse_args()
    blob = args.frame.read_bytes()
    n = struct.unpack_from('<I', blob, 0)[0]
    camera, quads = blob[4:76], blob[76:76+n*88]
    tints = struct.unpack_from('<%dI' % n, blob, 76+n*88)
    keys = {}
    texp, maskp, tags = [], [], []
    for t in tints:
        if t == 0:
            texp.append(ATLAS); maskp.append(AMASK); tags.append(0)
        else:
            k = keys.setdefault(t, len(keys))
            texp.append(TINT+k*512); maskp.append(TMASK+k*32); tags.append(k+1)
    rng = random.Random(1)
    state = collections.Counter()
    hist = collections.Counter()
    trace = bytearray() if args.trace else None

    def setup(uc, ctx):
        from unicorn import UC_HOOK_CODE
        from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC
        uc.mem_map(0x5000000, 0x1000000)
        uc.mem_write(0x5000000, struct.pack('<I', n)+camera+quads)
        uc.mem_write(TEXP, struct.pack('<%dI' % n, *texp))
        uc.mem_write(MASKP, struct.pack('<%dI' % n, *maskp))
        uc.mem_write(TAGP, struct.pack('<%dI' % n, *tags))
        uc.mem_write(ATLAS, bytes(rng.getrandbits(8) for _ in range(131072)))
        uc.mem_write(AMASK, b''.join(struct.pack('<I', 0xffffffff if rng.random() < .8 else 0x0f0ff0f0)
                                     for _ in range(2048)))
        for k in range(len(keys)):
            uc.mem_write(TINT+k*512, bytes(rng.getrandbits(8) for _ in range(512)))
            uc.mem_write(TMASK+k*32, b'\xff\x0f'*16)
        api, gpu = ctx+0x100, ctx+0x200

        def hook(offset, callback):
            entry = ctx+offset
            uc.mem_write(entry, b'\x70\x47')

            def dispatch(u, address, size, data):
                cmd, ptr, words = (u.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
                call = struct.unpack('<%dI' % words, bytes(u.mem_read(ptr, words*4))) if words else ()
                u.reg_write(UC_ARM_REG_R0, callback(u, cmd, ptr, words, call) & 0xffffffff)
                u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
            uc.hook_add(UC_HOOK_CODE, dispatch, begin=entry, end=entry)
            return entry | 1

        def service(u, cmd, ptr, words, call):
            if cmd == 0x12: return invoke(u, ptr, words)
            if cmd == 1:
                state['millis'] += 1
                state['on'] = state['millis'] == 2
                return 0
            if cmd == 2: return 0
            raise AssertionError(('service', cmd))

        def video(u, cmd, ptr, words, call):
            on = state['on']
            if trace is not None:
                if cmd in (3, 0x10b):
                    trace.extend(struct.pack('<3I', cmd, call[0], call[2])); trace.extend(u.mem_read(call[1], call[2]))
                elif cmd in (4, 6):
                    trace.extend(struct.pack('<3I', cmd, call[0], 0))
                elif cmd == 7:
                    trace.extend(struct.pack('<3I', 0x108, call[0], call[1]))
            if cmd == 0x100: return 1 - (state['presents'] & 1)
            if cmd == 1:
                u.mem_write(call[0], struct.pack('<16I', 0x20080400, 0x800000, 0x258000, 1024, 100, 1048576,
                                                 50400000, 0, 2, 256, 2, 1024, 2048, 640, 480, 511))
                return 0
            if cmd in (3, 0x10b) and on:
                data = bytes(u.mem_read(call[1], call[2]))
                state['bytes'] += call[2]; state['wire'] += wire_size(data); state['calls'] += 1
            if cmd == 4 and on: state['passes'] += 1
            if cmd == 7: state['presents'] += 1
            if cmd in (3, 0x10b, 4, 6, 7): return 0
            raise AssertionError(('video', cmd))

        uc.mem_write(ctx+8, struct.pack('<I', api))
        uc.mem_write(api+16, struct.pack('<I', hook(0x1400, service)))
        uc.mem_write(ctx+0x1700, b'\x00\x20\x70\x47')
        uc.mem_write(api+20, struct.pack('<I', ctx+0x1701)); uc.mem_write(api+28, struct.pack('<I', ctx+0x1701))
        uc.mem_write(ctx+56, struct.pack('<I', gpu))
        uc.mem_write(gpu+8, struct.pack('<I', hook(0x1500, video)))
        if not args.no_count:
            def count(u, address, size, data):
                if state['on']:
                    state['count'] += 1
                    if args.histogram: hist[address] += 1
            uc.hook_add(UC_HOOK_CODE, count)

    result = execute(args.image, setup, budget=2000000000)
    assert result == 0, ('GPU error', result)
    if trace is not None: args.trace.write_bytes(trace)
    if args.histogram:
        args.histogram.write_text(''.join(f'{a:x} {k}\n' for a, k in sorted(hist.items())))
    print(f'{args.frame.name}: {n} quads, {len(keys)} distinct tint keys')
    if not args.no_count:
        c = state['count']
        print(f"steady frame: {c:,} Thumb instructions ({c/n:,.0f} per quad), "
              f"~{c*3/375e3:.0f} ms at 3 cycles/instruction")
        print(f"uploads: {state['bytes']:,} heap bytes, ~{state['wire']:,} wire bytes, "
              f"{state['calls']:,} WRITE_HEAP calls, {state['passes']} passes")


if __name__ == '__main__':
    main()
