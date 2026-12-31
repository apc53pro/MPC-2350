"""Run the real MC10 NARM image under Unicorn into gameplay and profile frames.

Virtual SD at --root (a directory containing MC10/...). Clock model: cycles
per instruction for PSRAM text (--cpi-text) and SRAM text (--cpi-fast) at
375 MHz. GPU services are acknowledged instantly; uploads/passes/fences are
counted per frame so bus and GPU time can be modelled separately.
"""
import argparse, bisect, collections, ctypes, json, math, os, shutil, struct, subprocess, sys, tempfile, time, zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests"))
sys.path.insert(0, str(Path(__file__).resolve().parents[5] / "Compiler_For_NARM" / "tools"))
import narm_image
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_fit
from native_numeric_probe import install as install_numeric, invoke as numeric_invoke

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_BLOCK, UcError
from unicorn.arm_const import *

pack = lambda *v: struct.pack('<%dI' % len(v), *[x & 0xffffffff for x in v])
f2b = lambda f: struct.unpack('<I', struct.pack('<f', f))[0]
b2f = lambda b: struct.unpack('<f', struct.pack('<I', b & 0xffffffff))[0]


def wire_size(data):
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


class ClockState(ctypes.Structure):  # struct clock of blockclock.c
    _fields_ = [('cycles', ctypes.c_double), ('cpi_text', ctypes.c_double), ('cpi_fast', ctypes.c_double),
                ('instr_text', ctypes.c_uint64), ('instr_fast', ctypes.c_uint64),
                ('fast_begin', ctypes.c_uint32), ('fast_end', ctypes.c_uint32),
                ('profile', ctypes.c_int32), ('used', ctypes.c_uint32)]


def load_clock():
    """The native block hook, built on first use; None without a compiler."""
    if os.environ.get('MC10_PYTHON_CLOCK'): return None
    src = Path(__file__).with_name('blockclock.c')
    out = Path(tempfile.gettempdir()) / f'mc10_blockclock_{zlib.crc32(src.read_bytes()):08x}.dll'
    if not out.exists():
        gcc = shutil.which('gcc') or next((c for c in (r'C:\msys64\ucrt64\bin\gcc.exe', r'C:\msys64\mingw64\bin\gcc.exe') if Path(c).exists()), None)
        if not gcc: print('no gcc: slow Python clock'); return None
        made = out.with_name(f'{out.stem}_{os.getpid()}.dll')
        env = dict(os.environ, PATH=str(Path(gcc).parent) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([gcc, '-O2', '-shared', '-static-libgcc', '-o', str(made), str(src)], env=env, capture_output=True, text=True)
        if r.returncode: print('slow Python clock:', r.stderr); return None
        try: made.replace(out)
        except OSError: pass  # another run was first
    dll = ctypes.CDLL(str(out))
    dll.clock_new.restype = ctypes.POINTER(ClockState); dll.clock_new.argtypes = [ctypes.c_void_p]
    dll.clock_take.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]
    return dll


class Game:
    # With the native clock, cycles and the profile live in its memory.
    native = None
    @property
    def cycles(s): return s.native.contents.cycles if s.native else s._cycles
    @cycles.setter
    def cycles(s, v):
        if s.native: s.native.contents.cycles = v
        else: s._cycles = v
    @property
    def prof(s):
        if s.native and s._prof is not None:
            n = s.clock.clock_take(s.native, s.taken, len(s.taken) // 2)
            for i in range(0, 2 * n, 2): s._prof[s.taken[i]] += s.taken[i + 1]
        return s._prof
    @prof.setter
    def prof(s, v):
        s.prof  # what was counted belongs to the old one
        s._prof = v
        if s.native: s.native.contents.profile = int(v is not None)

    def __init__(s, args):
        s._prof = None
        s.a = args
        s.root = Path(args.root)
        img = Path(args.image).read_bytes(); s.img = img
        for what, used, limit in check_fit.fit(img): assert used <= limit, f'does not fit the board: {what} {used:,} of {limit:,}'
        u32 = lambda o: struct.unpack_from('<I', img, o)[0]
        al = lambda n, a: (n + a - 1) & ~(a - 1)
        s.text, s.arena, s.ctx, s.stack, s.stop = 0x100000, 0x2000000, 0x3000000, 0x4000000, 0x3001000
        s.fast_text, s.fast_data = 0x20000000, 0x20040000
        uc = s.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        try: uc.ctl_set_tcg_buffer_size(512 * 1024 * 1024)  # avoid the translation-buffer crash on large SRAM text
        except Exception as e: print('tcg buffer size not set:', e)
        uc.mem_map(s.arena, 0x1000000)
        uc.mem_map(s.ctx, 0x2000); uc.mem_map(s.stack, 0x10000)
        s.loaded = narm_image.load_unicorn(uc, img, text=s.text, data=s.arena, fast=s.fast_data, code_sram=s.fast_text)
        uc.mem_write(s.stop, b'\x70\x47'); uc.reg_write(UC_ARM_REG_R9, s.arena); uc.reg_write(UC_ARM_REG_R10, s.ctx)
        imports = [service for service, _ in s.loaded.image.imports]
        # symbols
        s.funcs = []; s.globals = {}
        for line in open(args.map):
            sec, off, name = line.split()[:3]; off = int(off, 16)
            # section names written by NARMCC_MAP
            base = {'flash': narm_image.CODE_FLASH, 'psram': narm_image.CODE_PSRAM,
                    'sram': narm_image.CODE_SRAM, 'prefer': narm_image.CODE_SRAM_PREFER,
                    'data': narm_image.DATA, 'fdata': narm_image.FAST_DATA, 'rodata': narm_image.RODATA}[sec]
            address = s.loaded.placement[base] + off
            if sec in ('data', 'fdata', 'rodata'): s.globals[name] = address
            else: s.funcs.append((address, name))
        s.funcs.sort(); s.fstarts = [a for a, _ in s.funcs]
        # state
        s.cycles = 0.0; s.blockn = {}; s.prof = None
        s.keys = collections.deque(); s.held = set()
        s.presents = 0; s.back = 1; s.frame = collections.Counter(); s.frames = []
        s.files = {}; s.trace = None; s.on_tick = None; s.on_frame = None
        s.file_log = None  # Counter of (command, caller) while profiling, if set
        s.install()
        import os
        if not os.environ.get('NOGUARD'): s.install_guards(img, u32, al)

    def install_guards(s, img, u32, al):
        # The firmware's MPU grants exactly these spans; the emulator maps more.
        # Trap any data access in the slack: past the arena (rodata, data, bss,
        # heap), past the SRAM data region, or below the 32 KB stack.
        from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
        stack = s.loaded.image.stack_bytes
        arena_end = s.arena + s.loaded.data_bytes
        fast_end = s.fast_data + s.loaded.image.size(narm_image.FAST_DATA)
        stack_top = s.stack + 0xf000
        s.guard_ranges = [(arena_end, s.arena + 0x1000000, 'past data arena'),
                          (fast_end, s.fast_data + al(fast_end - s.fast_data, 4096), 'past SRAM data'),
                          (s.stack, stack_top - stack, 'below 32 KB stack')]
        s.guard_hits = []
        def guard(u, access, address, size, value, label):
            from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP
            pc = u.reg_read(UC_ARM_REG_PC)
            s.guard_hits.append((label, address, pc))
            print(f'GUARD {label}: {"write" if access == 17 else "read"} {address:#x} size {size} pc {pc:#x} {s.func_of(pc)} '
                  f'lr {s.func_of(u.reg_read(UC_ARM_REG_LR))} sp {u.reg_read(UC_ARM_REG_SP):#x}', flush=True)
            u.emu_stop()
        for lo, hi, label in s.guard_ranges:
            if hi > lo:
                s.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, guard, label, begin=lo, end=hi - 1)
        print(f'guards: arena end {arena_end:#x}, SRAM data end {fast_end:#x}, stack floor {stack_top - stack:#x}', flush=True)

    # ---------------- helpers
    def gaddr(s, name): return s.globals[name]
    def rd(s, name, fmt='<i'): return struct.unpack(fmt, bytes(s.uc.mem_read(s.gaddr(name), struct.calcsize(fmt))))[0]
    def wr(s, name, value, fmt='<i'): s.uc.mem_write(s.gaddr(name), struct.pack(fmt, value))
    def now_us(s): return s.cycles / 375.0
    def cstr(s, p): return bytes(s.uc.mem_read(p, 256)).split(b'\0', 1)[0].decode()
    def path(s, p):
        p = s.cstr(p)
        return s.root / p.lstrip('/')

    def ninstr(s, address, size):
        key = (address, size); n = s.blockn.get(key)
        if n is None:
            code = bytes(s.uc.mem_read(address, size)); i = 0; n = 0
            while i < size:
                hw = code[i] | (code[i+1] << 8) if i + 1 < size else 0
                i += 4 if (hw >> 11) in (0x1d, 0x1e, 0x1f) else 2; n += 1
            s.blockn[key] = n
        return n

    def install(s):
        uc, ctx = s.uc, s.ctx
        api, gpu, fil, kbd = ctx+0x100, ctx+0x200, ctx+0x220, ctx+0x240

        def hook(offset, cb):
            entry = ctx+offset; uc.mem_write(entry, b'\x70\x47')
            def dispatch(u, address, size, data):
                r = [u.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
                res = cb(u, r)
                u.reg_write(UC_ARM_REG_R0, res & 0xffffffff)
                u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
            uc.hook_add(UC_HOOK_CODE, dispatch, begin=entry, end=entry)
            return entry | 1

        def words(u, ptr, n): return struct.unpack('<%dI' % n, bytes(u.mem_read(ptr, n*4))) if n else ()

        def service(u, r):
            cmd, ptr, n = r[1], r[2], r[3]; args = words(u, ptr, n)
            if s.sound: s.sound.advance()
            if cmd == 0x12: return numeric_invoke(u, ptr, n)
            if cmd == 0:
                if not s.__dict__.get('free_yields'): s.cycles += 375*20
                s.frame['yields'] += 1
                if s.on_tick: s.on_tick(s)
                return 0
            if cmd == 1: return int(s.now_us()/1000)
            if cmd == 2: return int(s.now_us())
            if cmd == 3: return 0x12345678
            if cmd == 4:
                s.cycles += 375000*args[0]; s.frame['sleep_ms'] += args[0]
                if s.on_tick: s.on_tick(s)
                return 0
            if cmd in (6, 7):
                x = b2f(args[0]); return f2b(math.sin(x) if cmd == 6 else math.cos(x))
            if cmd == 8: return 7
            if cmd in (9, 10, 11): return 1
            if cmd == 12: return 0
            if cmd == 0x11:
                buf, cap, storage = args; p = b'/MC10/mc10_narm.narm'
                u.mem_write(buf, p+b'\0'); u.mem_write(storage, pack(1)); return len(p)
            raise AssertionError(('service', cmd, args))

        def exit_(u, r):
            s.exit_status = r[1]; u.emu_stop(); return 0

        def zero(u, r): return 0

        # Board SD cost: every firmware file call opens the path, seeks and
        # closes (MC10_FILE_CALL_US, 0 = off); data moves at ~2 MB/s.
        file_call_us = float(os.environ.get('MC10_FILE_CALL_US', '0'))
        def storage(u, r):
            cmd, ptr, n = r[1], r[2], r[3]; a = words(u, ptr, n)
            if s.a.__dict__.get('log_files'): print('FILE', cmd, s.cstr(a[0]) if cmd and n else '', a[1:], flush=True)
            if cmd:
                s.frame['file_calls'] += 1
                if not s.a.__dict__.get('fixed_clock'): s.cycles += file_call_us*375
                if s.file_log is not None: s.file_log[(cmd, s.func_of(u.reg_read(UC_ARM_REG_LR)))] += 1
            if cmd == 0: return 1
            if cmd == 1: return 1 if s.path(a[0]).exists() else 0
            if cmd == 2:
                p = s.path(a[0]); p.parent.mkdir(parents=True, exist_ok=True); p.touch(); return 0
            if cmd == 3:
                p = s.path(a[0]); s.files.pop(p, None)
                if p.exists(): p.unlink(); return 0
                return -3  # FILE_IO_ERR_NOT_FOUND
            if cmd == 4: s.files.pop(s.path(a[0]), None); s.files.pop(s.path(a[1]), None); s.path(a[0]).replace(s.path(a[1])); return 0
            if cmd == 5:
                p = s.path(a[0])
                if not p.is_file(): return -3  # FILE_IO_ERR_NOT_FOUND
                u.mem_write(a[2], pack(p.stat().st_size)); return 0
            if cmd == 6:
                p = s.path(a[0])
                if not p.is_file(): return -3  # FILE_IO_ERR_NOT_FOUND
                data = s.files.get(p)
                if data is None: data = s.files[p] = p.read_bytes()
                chunk = data[a[2]:a[2]+a[3]]; u.mem_write(a[1], chunk)
                s.frame['file_read'] += len(chunk)
                if not s.a.__dict__.get('fixed_clock'): s.cycles += len(chunk)*375/2.0  # ~2 MB/s SD
                return len(chunk)
            if cmd == 7:
                p = s.path(a[0]); s.files.pop(p, None)
                b = bytearray(p.read_bytes() if p.exists() else b'')
                data = bytes(u.mem_read(a[1], a[3])); end = a[2]+a[3]
                s.frame['file_write'] += a[3]
                if file_call_us and not s.a.__dict__.get('fixed_clock'): s.cycles += a[3]*375/2.0
                if len(b) < end: b.extend(b'\0'*(end-len(b)))
                b[a[2]:end] = data; p.write_bytes(bytes(b)); return a[3]
            if cmd == 8: s.path(a[0]).mkdir(parents=True, exist_ok=True); return 0
            if cmd == 9:
                p = s.path(a[0])
                if not p.is_dir() or any(p.iterdir()): return -3
                p.rmdir(); return 0
            if cmd == 10:
                p = s.path(a[0])
                if not p.is_dir(): return -3  # FILE_IO_ERR_NOT_FOUND
                entries = sorted(p.iterdir())
                if a[1] >= len(entries): return 0
                e = entries[a[1]]; name = e.name.encode()
                u.mem_write(a[2], name[:a[3]-1]+b'\0'); u.mem_write(a[4], pack(len(name)))
                u.mem_write(a[5], pack(1 if e.is_dir() else 0)); return 1
            raise AssertionError(('storage', cmd, a))

        def video(u, r):
            cmd, ptr, n = r[1], r[2], r[3]; a = words(u, ptr, n); f = s.frame
            if cmd == 1:
                u.mem_write(a[0], pack(0x20080400, 0x800000, 0x258000, 1024, 100, 1048576,
                                       50400000, 0, 2, 256, 2, 1024, 2048, 640, 480, 1023)); return 0
            if cmd == 0x100: return s.back
            if cmd in (3, 0x10b):
                data = bytes(u.mem_read(a[1], a[2]))
                f['heap_bytes'] += a[2]; f['wire_bytes'] += wire_size(data); f['heap_calls'] += 1
                # Two banks of pass+table, lists and records (mc10_gpu.tc).
                bank, at = divmod(a[0] - 0x280000, 0x59000)
                f['asset_bytes' if bank > 1 else 'pass_bytes' if at < 0x1000 else 'list_bytes' if at < 0xd000 else 'record_bytes'] += a[2]
                if cmd == 0x10b and bank == s.__dict__.get('drawing_bank'):
                    raise AssertionError(('upload into a pass that may still be drawing', hex(a[0]), a[2]))
                if s.trace is not None:
                    s.trace.extend(pack(cmd, a[0], a[2])); s.trace.extend(data)
                return 0
            if cmd == 4:
                f['passes'] += 1; s.drawing_bank = (a[0] - 0x280000) // 0x59000
                # Fixed clock: time advances per submitted pass, which sits at
                # the same place in every frame whatever the present timing.
                if getattr(s, 'fixed_pass_us', 0): s.cycles += 375 * s.fixed_pass_us
                if s.trace is not None: s.trace.extend(pack(4, a[0], 0))
                return 0
            if cmd == 6:
                f['fences'] += 1; s.drawing_bank = None
                if s.trace is not None: s.trace.extend(pack(6, a[0], 0))
                return 0
            if cmd == 5:
                f['copies'] += 1
                if s.trace is not None: s.trace.extend(pack(5, a[0], 56)); s.trace.extend(pack(*a[:14]))
                return 0
            if cmd == 0x10a: return 0
            if cmd in (7, 0x109):
                if s.trace is not None: s.trace.extend(pack(0x108, a[0], a[1]))
                s.on_present(); return 0
            if cmd == 2:
                u.mem_write(a[0], pack(*([0]*16))); return 0
            if cmd == 0x104:
                u.mem_write(a[0], pack(*([0]*16))); return 0
            raise AssertionError(('video', hex(cmd), a))

        def kdown(u, r): return 1 if r[1] in s.held else 0
        def knext(u, r):
            if not s.keys: return 0
            key, action, *char = s.keys.popleft()  # a third part: the character it types
            if action == 1: s.held.add(key)
            elif action == 2: s.held.discard(key)
            u.mem_write(r[1], pack(key | (action << 16), char[0] if char else 0)); return 1

        z0 = hook(0x1b00, lambda u, r: 0); s.sound = None
        if not os.environ.get('MC10_SILENT') and 'mc_sound_bank' in s.globals:
            from sound import Sound
            s.sound = Sound(s)
            if not s.sound.dll: s.sound = None
        if s.sound:
            aud = ctx+0x260
            uc.mem_write(ctx+60, pack(aud))
            uc.mem_write(aud, pack(20, 2, hook(0x1a00, lambda u, r: 3), hook(0x1a80, lambda u, r: s.sound.register(r[1], r[2])), z0))
        uc.mem_write(ctx+8, pack(api))
        uc.mem_write(api+16, pack(hook(0x1400, service)))
        uc.mem_write(api+24, pack(hook(0x1480, exit_)))
        z = hook(0x1700, zero)
        uc.mem_write(api+20, pack(z)); uc.mem_write(api+28, pack(z))
        uc.mem_write(ctx+56, pack(gpu)); uc.mem_write(gpu+8, pack(hook(0x1500, video)))
        uc.mem_write(ctx+64, pack(fil)); uc.mem_write(fil+8, pack(hook(0x1600, storage)))
        uc.mem_write(ctx+52, pack(kbd))
        uc.mem_write(kbd+8, pack(hook(0x1900, kdown))); uc.mem_write(kbd+12, pack(hook(0x1980, knext)))
        uc.mem_write(kbd+20, pack(z))

        fast_end = s.fast_text + 0x40000
        def block(u, address, size, data):
            n = s.ninstr(address, size)
            fast = s.fast_text <= address < fast_end
            s.cycles += n * (s.a.cpi_fast if fast else s.a.cpi_text)
            s.frame['instr_fast' if fast else 'instr_text'] += n
            if s.prof is not None: s.prof[address] += n
        s.clock = load_clock()
        if not s.clock: uc.hook_add(UC_HOOK_BLOCK, block); return
        from unicorn.unicorn_py3 import unicorn as binding
        lib = binding.uclib; address = lambda f: ctypes.cast(f, ctypes.c_void_p).value
        start = s._cycles; s.native = s.clock.clock_new(address(lib.uc_mem_read)); c = s.native.contents
        c.cycles = start; c.cpi_text, c.cpi_fast = s.a.cpi_text, s.a.cpi_fast
        c.fast_begin, c.fast_end = s.fast_text, fast_end
        s.taken = (ctypes.c_uint64 * (2 << 17))(); s.counted = (0, 0)
        handle = ctypes.c_size_t()
        # begin > end: every block
        err = lib.uc_hook_add(uc._uch, ctypes.byref(handle), UC_HOOK_BLOCK, ctypes.c_void_p(address(s.clock.clock_block)),
                              ctypes.cast(s.native, ctypes.c_void_p), ctypes.c_uint64(1), ctypes.c_uint64(0))
        if err: raise UcError(err)

    # --------------- frame bookkeeping
    def on_present(s):
        s.presents += 1; s.back ^= 1
        f = s.frame; f['t_us'] = s.now_us()
        if s.native:
            now = (s.native.contents.instr_text, s.native.contents.instr_fast)
            f['instr_text'], f['instr_fast'] = now[0] - s.counted[0], now[1] - s.counted[1]; s.counted = now
        s.frames.append(dict(f)); s.frame = collections.Counter()
        if s.on_frame: s.on_frame(s)
        # Unicorn 2.1 on Windows corrupts host memory once the translation
        # cache has grown for a long run; restart from a flushed cache.
        if s.presents % 8 == 0 and not os.environ.get('NOFLUSH'):
            s.flush_req = True; s.raw_stop()

    def set_time(s, ticks):
        """Set the open world's time of day (MCWorldInfo.world_time_lo/hi):
        0 sunrise, 6000 noon, 12500 sunset, 18000 midnight."""
        base = s.gaddr('mc_world_list'); at = 64 + 80 + 7 * 4
        for off in range(0, 64, 4):
            info = struct.unpack('<I', bytes(s.uc.mem_read(s.gaddr('mc_runtime_world') + off, 4)))[0]
            if base <= info < base + 0x10000:
                s.uc.mem_write(info + at, struct.pack('<II', ticks, 0)); return
        raise SystemExit('no open world')

    def run(s, on_frame, on_tick=None):
        s.on_frame = on_frame; s.on_tick = on_tick; s.exit_status = None
        uc = s.uc
        uc.reg_write(UC_ARM_REG_SP, s.stack+0xf000); uc.reg_write(UC_ARM_REG_LR, s.stop | 1)
        uc.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        uc.hook_add(UC_HOOK_CODE, lambda u, a, z, d: u.emu_stop(), begin=s.stop, end=s.stop)
        u32 = lambda o: struct.unpack_from('<I', s.img, o)[0]
        s.done = False; s.flush_req = False; s.user_stopped = False
        s.raw_stop = uc.emu_stop
        def user_stop(): s.user_stopped = True; s.raw_stop()
        uc.emu_stop = user_stop
        uc.emu_start(s.loaded.entry, s.stop)
        while s.flush_req and not s.user_stopped:
            s.flush_req = False
            for add in s.__dict__.pop('late_hooks', ()): add()
            uc.ctl_flush_tb()
            uc.emu_start(uc.reg_read(UC_ARM_REG_PC) | 1, s.stop)
        # The stack starts zeroed, so the lowest written byte is its deepest use.
        used = bytes(uc.mem_read(s.stack, 0xf000)); s.stack_used = len(used.lstrip(b'\0'))
        if s.sound: s.sound.advance(); s.sound.save()
        print(f'stack used {s.stack_used} bytes', flush=True)

    def func_of(s, address):
        i = bisect.bisect_right(s.fstarts, address)-1
        return s.funcs[i][1] if i >= 0 else '?'

    def report(s, prof, top=60, out=None):
        fn = collections.Counter()
        for a, c in prof.items(): fn[s.func_of(a)] += c
        tot = sum(fn.values())
        lines = [f'total {tot:,} instructions']
        for f, c in fn.most_common(top): lines.append(f'{c:13,} {100*c/tot:5.1f}%  {f}')
        text = '\n'.join(lines)
        if out: Path(out).write_text(text)
        return text
