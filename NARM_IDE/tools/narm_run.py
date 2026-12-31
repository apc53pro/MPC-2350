"""Run a NARM v1 image under Unicorn with a host directory as its file system.

    python narm_run.py image.narm [--root DIR] [--max N] [--quiet]

Implements the core services, exit, and the file interface (0x300) backed by
DIR (both storages map to it). With --keys SCRIPT it also mocks the keyboard
(0x100), a GPU (0x500) that executes uploads and heap copies into two
640x480 RGB565 buffers, focus events and program spawning:

    type TEXT        queue the characters of TEXT ("\n" for Enter)
    key NAME [mods]  F1..F12 UP DOWN LEFT RIGHT HOME END PGUP PGDN DEL INS
                     ENTER BKSP TAB ESC SPACE, or a letter; mods: ctrl shift alt
    wait N           the next N key polls find no key (lets frames present)
    shot FILE.png    save the last presented frame
    focus            deliver a focus-gained system event
    end              stop the program

and a mouse (0x101), at pixel coordinates; mods (shift alt ctrl) are held
for narm_key_down while the event is read; buttons: left right middle:

    mouse X Y [mods]            move (with the buttons held now)
    press X Y [button] [mods]   move there and press
    release X Y [button]
    click X Y [button] [mods]   press and release
    dclick X Y / tclick X Y     double / triple click
    drag X1 Y1 X2 Y2 [button] [mods]   press, move in steps, release
    wheel N [X Y] [mods]        turn the wheel (N < 0: up)

The run stops when the script is done and the program has polled 300 more
times without a key.

A spawned program is not run unless --run-children is given: then it runs
to completion in its own runner (same root; with an empty key script if the
parent has --keys) before focus returns to the parent. narm_get_program_path reports --program-path, or the
image's path under the root.

Prints the exit status (and with --count the executed instruction count),
and exits with the status.
Checks the header (magic, CRC, required flags) like the firmware loader.
"""
import math
import struct, sys, time, zlib, argparse
from pathlib import Path

try:
    import unicorn  # noqa: F401
except ImportError:
    # the copy the firmware tests use
    # (the IDE is beside the firmware folder, or inside the firmware repository)
    for firmware in ('MPC-2350_Firmware', '.'):
        sys.path.append(str(Path(__file__).resolve().parents[2] / firmware / 'build' / 'mmbasic-gpu' / 'python'))
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_BLOCK
from unicorn.arm_const import *

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'Compiler_For_NARM' / 'tools'))
import narm_image  # noqa: E402  (format 2 reader and loader)

TEXT, DATA, CTX, STACK_TOP = 0x10000000, 0x20000000, 0x30000000, 0x40000000
API = CTX + 0x100
FILE_API = CTX + 0x500
KEY_API = CTX + 0x600
GPU_API = CTX + 0x700
STUBS = CTX + 0x1000
STOP, INVOKE, YIELD, EXIT, GET, FILE, KEYDOWN, KEYEVENT, GPU, MSTATE, MPOLL, MMOTION, MVIS, MREL, MDROP = \
    range(STUBS, STUBS + 120, 8)
MOUSE_API = CTX + 0x800
LAST_STUB = MDROP
MODKEYS = {'shift': (0xE1,), 'ctrl': (0xE0,), 'alt': (0xE2,)}
BUTTONS = {'left': 1, 'right': 2, 'middle': 4}
KEYNAMES = dict(F1=0x3A, F2=0x3B, F3=0x3C, F4=0x3D, F5=0x3E, F6=0x3F, F7=0x40, F8=0x41, F9=0x42,
                F10=0x43, F11=0x44, F12=0x45, INS=0x49, HOME=0x4A, PGUP=0x4B, DEL=0x4C, END=0x4D,
                PGDN=0x4E, RIGHT=0x4F, LEFT=0x50, DOWN=0x51, UP=0x52, ENTER=0x28, ESC=0x29,
                BKSP=0x2A, TAB=0x2B, SPACE=0x2C)



# ---- numeric service 0x12 (API 1.17), after native_numeric_runtime.h ----
M64 = (1 << 64) - 1


def _f64(bits):
    return struct.unpack('<d', struct.pack('<Q', bits & M64))[0]


def _bits(x):
    return struct.unpack('<Q', struct.pack('<d', x))[0]


def _round_shift(value, shift):
    if not shift:
        return value
    if shift > 64:
        return 0
    if shift == 64:
        return 1 if value > 0x8000000000000000 else 0
    result = value >> shift
    tail = value & ((1 << shift) - 1)
    half = 1 << (shift - 1)
    return result + (1 if tail > half or (tail == half and (result & 1)) else 0)


def _integer_float(value, signed_input, single):
    negative = signed_input and (value >> 63) != 0
    magnitude = ((-value) & M64) if negative else value
    if not magnitude:
        return 0
    top = magnitude.bit_length() - 1
    precision, bias = (23, 127) if single else (52, 1023)
    sig = _round_shift(magnitude, top - precision) if top > precision else magnitude << (precision - top)
    if sig == 1 << (precision + 1):
        sig >>= 1
        top += 1
    return (int(negative) << (31 if single else 63)) | ((top + bias) << precision) | (sig & ((1 << precision) - 1))


def _float_integer(bits, single, width, unsigned_output):
    fraction, ebits, bias = (23, 8, 127) if single else (52, 11, 1023)
    negative = (bits >> (fraction + ebits)) & 1
    exponent = (bits >> fraction) & ((1 << ebits) - 1)
    mantissa = bits & ((1 << fraction) - 1)
    if exponent == (1 << ebits) - 1 and mantissa:
        return 0
    if unsigned_output and negative:
        return 0
    power = exponent - bias
    if unsigned_output:
        limit = M64 if width == 64 else 0xffffffff
    else:
        limit = (1 << (width - 1)) if negative else (1 << (width - 1)) - 1
    if power < 0:
        return 0
    if power >= width - (0 if unsigned_output else 1):
        return ((-limit) & M64) if negative else limit
    mantissa |= 1 << fraction
    mag = mantissa << (power - fraction) if power >= fraction else mantissa >> (fraction - power)
    mag = min(mag, limit)
    return ((-mag) & M64) if negative else mag


def _arith(op, a, b):
    x, y = _f64(a), _f64(b)
    if op == 4:
        if x != x:
            return a | 0x8000000000000
        if x == 0:
            return a
        if x < 0:
            return 0x7ff8000000000000
        return _bits(math.sqrt(x))
    if x != x or y != y:
        return (a if x != x else b) | 0x8000000000000
    if op == 3 and y == 0:
        if x == 0:
            return 0x7ff8000000000000
        return ((a ^ b) & (1 << 63)) | 0x7ff0000000000000
    try:
        r = x + y if op == 0 else x - y if op == 1 else x * y if op == 2 else x / y
    except OverflowError:
        r = math.inf
    if r != r:
        return 0x7ff8000000000000
    return _bits(r)


def numeric_service(op, a, b):
    if op <= 4:
        return _arith(op, a, b)
    if op <= 10:
        aa, bb = a & 0x7fffffffffffffff, b & 0x7fffffffffffffff
        nan = aa > 0x7ff0000000000000 or bb > 0x7ff0000000000000
        equal = a == b or (not aa and not bb)
        ak = (~a & M64) if a >> 63 else a | (1 << 63)
        bk = (~b & M64) if b >> 63 else b | (1 << 63)
        less = not equal and ak < bk
        greater = not equal and ak > bk
        if op == 6:
            return int(nan or not equal)
        if nan:
            return 0
        return int({5: equal, 7: less, 8: less or equal, 9: greater, 10: greater or equal}[op])
    a32 = a & 0xffffffff
    if op == 11:
        if (a32 >> 23) & 255 == 255:     # inf and NaN keep their payload, NaN made quiet
            m = a32 & 0x7fffff
            return ((a32 & 0x80000000) << 32) | 0x7ff0000000000000 | (m << 29) | (0x8000000000000 if m else 0)
        return _bits(struct.unpack('<f', struct.pack('<I', a32))[0])
    if op == 12:
        return _integer_float((a32 - (1 << 32) if a32 >> 31 else a32) & M64, True, False)
    if op == 13:
        return _integer_float(a32, False, False)
    if op in (14, 15):
        return _integer_float(a, op == 14, False)
    if op == 16:
        x = _f64(a)
        if x != x:
            return ((a >> 32) & 0x80000000) | 0x7f800000 | ((a & 0xfffffffffffff) >> 29) | 0x400000
        try:
            return struct.unpack('<I', struct.pack('<f', x))[0]
        except OverflowError:
            return ((a >> 32) & 0x80000000) | 0x7f800000
    if op in (17, 18, 19, 20):
        w = 32 if op in (17, 18) else 64
        return _float_integer(a, False, w, op in (18, 20))
    if op in (21, 22):
        return _integer_float(a, op == 21, True)
    if op in (23, 24):
        return _float_integer(a32, True, 64, op == 24)
    if op in (26, 28):
        if not b:
            return 0 if op == 26 else a
        return a // b if op == 26 else a % b
    if op in (25, 27):
        if not b:
            return 0 if op == 25 else a
        if a == 1 << 63 and b == M64:
            return a if op == 25 else 0
        sa = a - (1 << 64) if a >> 63 else a
        sb = b - (1 << 64) if b >> 63 else b
        q = abs(sa) // abs(sb)
        if (sa < 0) != (sb < 0):
            q = -q
        r = sa - q * sb
        return (q if op == 25 else r) & M64
    raise AssertionError(('numeric op', op))

def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


def align(n, a):
    return (n + a - 1) & ~(a - 1)


class Runner:
    def __init__(self, image, root, max_instr=4_000_000_000, quiet=False, count=False, keys=None,
                 program_path=None, run_children=False):
        self.count = count
        self.run_children = run_children
        self.script = []
        if keys:
            for line in Path(keys).read_text().splitlines():
                line = line.strip()
                if line and not line.startswith('#'):
                    self.script.append(line)
        self.gpu = keys is not None
        self.queue = []
        self.handles = {}  # open files: handle -> (host path, writable)
        self.next_handle = 0
        self.mx, self.my, self.mbuttons = 320, 240, 0
        self.qx, self.qy, self.qbuttons = 320, 240, 0     # as of the end of the queue
        self.mtime = 1000000
        self.held = set()
        self.idle = 0
        self.waits = 0
        self.events = []
        self.vram = bytearray(0x800000)
        self.shown = None
        self.presents = 0
        self.uploads = 0
        self.spawned = []
        self.img = Path(image).read_bytes()
        self.image = narm_image.NarmImage(self.img)
        self.root = Path(root)
        if program_path is None:
            # the image's own NARM path if it lies under the root
            try:
                program_path = '/' + Path(image).resolve().relative_to(self.root.resolve()).as_posix()
            except ValueError:
                program_path = '/ide/ide.narm'
        self.program_path = program_path
        self.max = max_instr
        self.quiet = quiet
        self.status = None
        self.instr = 0

    def host(self, p):
        return self.root / p.lstrip('/')

    def run(self):
        img = self.img
        emu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.emu = emu
        emu.mem_map(CTX, 0x2000)
        stack = self.image.stack_bytes
        emu.mem_map(STACK_TOP - align(stack, 4096), align(stack, 4096))
        self.loaded = narm_image.load_unicorn(emu, self.image, text=TEXT, data=DATA)

        def put(a, v):
            emu.mem_write(a, struct.pack('<I', v & 0xffffffff))
        put(CTX + 8, API)
        put(CTX + 64, FILE_API)
        put(API + 16, INVOKE | 1)
        put(API + 20, YIELD | 1)
        put(API + 24, EXIT | 1)
        put(API + 28, GET | 1)
        put(FILE_API + 8, FILE | 1)
        if self.gpu:
            put(CTX + 52, KEY_API)
            put(CTX + 56, GPU_API)
            put(KEY_API + 8, KEYDOWN | 1)
            put(KEY_API + 12, KEYEVENT | 1)
            put(GPU_API + 8, GPU | 1)
            for i, stub in enumerate((MSTATE, MPOLL, MMOTION, MVIS, MREL, MDROP)):
                put(MOUSE_API + 8 + 4 * i, stub | 1)
        for a in range(STOP, LAST_STUB + 1, 8):
            emu.mem_write(a, b'\x70\x47')  # bx lr
        emu.reg_write(UC_ARM_REG_R10, CTX)
        emu.reg_write(UC_ARM_REG_R0, CTX)
        emu.reg_write(UC_ARM_REG_SP, STACK_TOP)
        emu.reg_write(UC_ARM_REG_LR, STOP | 1)
        emu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        self.t0 = time.time()

        def cstr(a):
            out = bytearray()
            while len(out) < 4096:
                b = bytes(emu.mem_read(a + len(out), 64))
                z = b.find(0)
                if z >= 0:
                    out += b[:z]
                    break
                out += b
            return out.decode('latin-1')

        def args(ptr, n):
            return struct.unpack('<%dI' % n, emu.mem_read(ptr, 4 * n)) if n else ()

        def hook(cpu, address, size, _):
            try:
                hook2(cpu, address, size, _)
            except Exception:
                import traceback
                traceback.print_exc()
                self.status = None
                cpu.emu_stop()

        def hook2(cpu, address, size, _):
            r = [cpu.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            result = 0
            if address == STOP:
                if self.status is None:
                    self.status = r[0]
                cpu.emu_stop()
                return
            if address == EXIT:
                self.status = r[1]
                cpu.emu_stop()
                return
            if address == INVOKE:
                a = args(r[2], r[3])
                svc = r[1]
                ms = int((time.time() - self.t0) * 1000)
                if svc == 1:
                    result = ms
                elif svc == 2:
                    result = ms * 1000
                elif svc == 3:
                    result = 0x12345678
                elif svc == 12:
                    result = self.events.pop(0) if self.events else 0
                elif svc in (0, 4, 9, 10, 11):
                    result = 1 if svc == 9 else 0
                elif svc in (5, 13):
                    self.spawned.append(cstr(a[0]))
                    if not self.quiet:
                        print('spawn %s (storage %d)' % (cstr(a[0]), a[1]))
                    result = 2
                    child = self.host(cstr(a[0]))
                    if self.run_children and child.exists():
                        # run the child to completion in its own runner, then return focus
                        import subprocess
                        cmd = [sys.executable, __file__, str(child), '--root', str(self.root),
                               '--program-path', cstr(a[0]), '--max', str(self.max)]
                        if self.quiet:
                            cmd.append('--quiet')
                        if self.gpu:
                            # keyboard and GPU too, with no keys: a program waiting
                            # for input stops after the idle limit
                            import tempfile
                            empty = Path(tempfile.gettempdir()) / 'narm_run_nokeys.txt'
                            empty.write_text('')
                            cmd += ['--keys', str(empty)]
                        cp = subprocess.run(cmd)
                        if not self.quiet:
                            print('child %s exited with %d' % (cstr(a[0]), cp.returncode))
                    self.events.append(1)   # focus returns to the parent
                elif svc == 0x11:
                    path = self.program_path.encode()
                    self.emu.mem_write(a[0], path + b'\0')
                    self.emu.mem_write(a[2], struct.pack('<I', 1))
                    result = len(path)
                elif svc == 0x12:
                    assert len(a) == 2 and a[0] < 29, ('numeric', a)
                    rec = struct.unpack('<6I', emu.mem_read(a[1], 24))
                    out = numeric_service(a[0], rec[0] | (rec[1] << 32), rec[2] | (rec[3] << 32)) & M64
                    emu.mem_write(a[1] + 16, struct.pack('<Q', out))
                    result = 0
                elif svc in (6, 7):
                    x = struct.unpack('<f', struct.pack('<I', a[0]))[0]
                    result = struct.unpack('<I', struct.pack('<f', math.sin(x) if svc == 6 else math.cos(x)))[0]
                else:
                    raise AssertionError(('service', svc))
            elif address == YIELD:
                result = 0
            elif address == GET:
                result = {0x300: FILE_API, 0x100: KEY_API if self.gpu else 0, 0x500: GPU_API if self.gpu else 0,
                          0x101: MOUSE_API if self.gpu else 0}.get(r[1], 0)
            elif address == KEYDOWN:
                result = 1 if r[1] in self.held or (r[1] ^ 4) in self.held else 0
            elif address == MSTATE:
                cpu.mem_write(r[1], struct.pack('<iiII', self.mx, self.my, self.mbuttons, 3))
                result = 0
            elif address == MPOLL:
                ev = self.next_mouse()
                if ev is None:
                    result = 0
                else:
                    cpu.mem_write(r[1], struct.pack('<IiiiiiIII', *ev))
                    result = 1
            elif address in (MMOTION, MVIS, MREL, MDROP):
                result = 0
            elif address == KEYEVENT:
                ev = self.next_key()
                if ev is None:
                    result = 0
                else:
                    cpu.mem_write(r[1], struct.pack('<HBBI', ev[0], 1, ev[1], ev[2]))
                    result = 1
            elif address == GPU:
                result = self.gpu_cmd(r[1], args(r[2], r[3]))
            elif address == FILE:
                result = self.file(r[1], args(r[2], r[3]), cstr)
            cpu.reg_write(UC_ARM_REG_R0, result & 0xffffffff)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        emu.hook_add(UC_HOOK_CODE, hook, begin=STOP, end=LAST_STUB)
        if self.count:
            sizes = {}
            def blk(cpu, address, size, _):
                n = sizes.get(address)
                if n is None:
                    code = bytes(cpu.mem_read(address, size))
                    n, i = 0, 0
                    while i < size:
                        hw = code[i] | (code[i + 1] << 8)
                        i += 4 if (hw >> 11) in (0x1d, 0x1e, 0x1f) else 2
                        n += 1
                    sizes[address] = n
                self.instr += n
            emu.hook_add(UC_HOOK_BLOCK, blk)
        try:
            emu.emu_start(self.loaded.entry, 0xFFFFFFF0, count=self.max)
        except UcError as e:
            pc = emu.reg_read(UC_ARM_REG_PC)
            print('emulation error %s at pc=%#x (text+%#x) lr=%#x sp=%#x' % (
                e, pc, pc - TEXT, emu.reg_read(UC_ARM_REG_LR), emu.reg_read(UC_ARM_REG_SP)), file=sys.stderr)
            regs = [emu.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R7, UC_ARM_REG_R12)]
            print('r0-r3 %08x %08x %08x %08x r7 %08x r12 %08x' % tuple(regs), file=sys.stderr)
            sp = emu.reg_read(UC_ARM_REG_SP)
            tsize = self.image.size(narm_image.CODE_FLASH)
            try:
                n = min(256, (STACK_TOP - sp) // 4)
                words = struct.unpack('<%dI' % n, emu.mem_read(sp, 4 * n))
                ret = ['text+%#x' % (w - 1 - TEXT) for w in words if TEXT < w < TEXT + tsize and w & 1]
                print('return addresses on the stack:', ' '.join(ret[:16]), file=sys.stderr)
            except UcError:
                pass
            self.status = None
            return self
        if self.status is None:
            print('stopped without exit (instruction limit?) pc=%#x' % emu.reg_read(UC_ARM_REG_PC), file=sys.stderr)
        sp = emu.reg_read(UC_ARM_REG_SP)
        return self

    # ---- keyboard and mouse script ----
    def mouse_event(self, typ, x, y, buttons, changed=0, wheel=0, mods=(), dt=150000):
        self.mtime += dt
        self.queue.append(('m', (typ, x, y, 0, 0, wheel, buttons, changed, self.mtime), set(mods)))

    def mouse_cmd(self, cmd, rest):
        words = rest.split()
        mods = [k for w in words if w in MODKEYS for k in MODKEYS[w]]
        button = next((BUTTONS[w] for w in words if w in BUTTONS), 1)
        nums = [int(w) for w in words if w.lstrip('-').isdigit()]
        b = self.qbuttons
        if cmd == 'mouse':
            self.mouse_event(1, nums[0], nums[1], b, mods=mods)
        elif cmd in ('press', 'release', 'click', 'dclick', 'tclick'):
            x, y = nums[0], nums[1]
            self.mouse_event(1, x, y, b, mods=mods)
            for n in range({'dclick': 2, 'tclick': 3}.get(cmd, 1)):
                if cmd != 'release':
                    b |= button
                    self.mouse_event(2, x, y, b, button, mods=mods, dt=50000)
                if cmd != 'press':
                    b &= ~button
                    self.mouse_event(4, x, y, b, button, mods=mods, dt=50000)
        elif cmd == 'drag':
            x1, y1, x2, y2 = nums[:4]
            self.mouse_event(1, x1, y1, b, mods=mods)
            b |= button
            self.mouse_event(2, x1, y1, b, button, mods=mods)
            steps = 6
            for i in range(1, steps + 1):
                self.mouse_event(1, x1 + (x2 - x1) * i // steps, y1 + (y2 - y1) * i // steps, b, mods=mods)
            b &= ~button
            self.mouse_event(4, x2, y2, b, button, mods=mods)
        elif cmd == 'wheel':
            n = nums[0]
            x, y = (nums[1], nums[2]) if len(nums) >= 3 else (self.qx, self.qy)
            self.mouse_event(8 | (1 if (x, y) != (self.qx, self.qy) else 0), x, y, b, wheel=n, mods=mods)
        self.qbuttons = b
        last = [e for e in self.queue if e[0] == 'm']
        if last:
            self.qx, self.qy = last[-1][1][1], last[-1][1][2]

    def pump_script(self):
        # turns script lines into queued events until something is queued
        while not self.queue and self.waits == 0 and self.script:
            cmd, _, rest = self.script.pop(0).partition(' ')
            if cmd in ('mouse', 'press', 'release', 'click', 'dclick', 'tclick', 'drag', 'wheel'):
                self.mouse_cmd(cmd, rest)
                continue
            if cmd == 'type':
                text = rest.replace('\\n', '\n')
                for ch in text:
                    if ch == '\n':
                        self.queue.append(('k', (0x28, 0, 13)))
                    else:
                        self.queue.append(('k', (0, 0, ord(ch))))
            elif cmd == 'key':
                parts = rest.split()
                name = parts[0].upper()
                mods = (2 if 'ctrl' in parts else 0) | (1 if 'shift' in parts else 0) | (4 if 'alt' in parts else 0)
                if name in KEYNAMES:
                    code = KEYNAMES[name]
                    ch = {0x28: 13, 0x2A: 8, 0x2B: 9, 0x29: 27, 0x2C: 32}.get(code, 0)
                else:
                    code = 0x04 + ord(name) - ord('A')
                    ch = 0 if mods & 2 else ord(name.lower())
                self.queue.append(('k', (code, mods, ch)))
            elif cmd == 'wait':
                self.waits = int(rest)
            elif cmd == 'shot':
                self.save_shot(rest)
            elif cmd == 'focus':
                self.events.append(1)
            elif cmd == 'end':
                self.emu.emu_stop()
                self.status = 0 if self.status is None else self.status
                return False
        return True

    def next_mouse(self):
        if not self.pump_script():
            return None
        if self.waits == 0 and self.queue and self.queue[0][0] == 'm':
            _, ev, mods = self.queue.pop(0)
            self.held = mods
            self.mx, self.my, self.mbuttons = ev[1], ev[2], ev[6]
            self.idle = 0
            return ev
        return None

    def next_key(self):
        if not self.pump_script():
            return None
        if self.waits:
            self.waits -= 1
            return None
        if self.queue:
            if self.queue[0][0] == 'm':
                return None
            self.idle = 0
            self.held = set()
            return self.queue.pop(0)[1]
        self.idle += 1
        if self.idle > 300 and not self.script:
            self.emu.emu_stop()
        return None

    # ---- GPU ----
    def gpu_cmd(self, cmd, a):
        v = self.vram
        if cmd in (3, 0x10B):              # WRITE_HEAP, WRITE_HEAP_DURING_PASS
            addr, ptr, n = a
            assert 1 <= n <= 956 and 0x280000 <= addr and addr + n <= 0x800000, ('write_heap', hex(addr), n)
            v[addr:addr + n] = bytes(self.emu.mem_read(ptr, n))
            self.uploads += n
            return 0
        if cmd == 0x100:                   # BACK_TARGET
            return (self.presents & 1) ^ 1
        if cmd == 5:                       # COPY_RECT
            w = a  # the 14 copy words are the argument array
            kind, _src, target, sx, sy, dx, dy, cw, ch, base, iw, ih, pitch, _r = w
            assert kind == 1 and target in (0, 1)
            fb = 0 if target == 0 else 0x096000
            for y in range(ch):
                ty = dy + y
                if not 0 <= ty < 480 or sy + y >= ih:
                    continue
                x0, x1 = max(0, dx), min(640, dx + cw)
                if x0 >= x1:
                    continue
                s0 = base + (sy + y) * pitch + (sx + x0 - dx) * 2
                d0 = fb + ty * 1280 + x0 * 2
                v[d0:d0 + (x1 - x0) * 2] = v[s0:s0 + (x1 - x0) * 2]
            return 0
        if cmd == 7:                       # PRESENT
            self.shown = a[0]
            self.presents += 1
            return 0
        if cmd in (1, 2, 6):
            return 0
        raise AssertionError(('gpu', hex(cmd)))

    def save_shot(self, path):
        from PIL import Image
        img = Image.new('RGB', (640, 480))
        if self.shown is not None:
            fb = 0 if self.shown == 0 else 0x096000
            raw = self.vram[fb:fb + 640 * 480 * 2]
            px = []
            for i in range(0, len(raw), 2):
                c = raw[i] | (raw[i + 1] << 8)
                px.append((((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31))
            img.putdata(px)
        img.save(path)
        if not self.quiet:
            print('shot %s (frame %d, %d bytes uploaded so far%s)' % (
                path, self.presents, self.uploads, ', %d instructions' % self.instr if self.count else ''))

    def open_file(self, cmd, a):
        hp, writable = self.handles.get(a[0], (None, False))
        if not hp:
            return -1
        if cmd == 12:
            if a[2] > hp.stat().st_size:
                return -5
            with open(hp, 'rb') as f:
                f.seek(a[2])
                chunk = f.read(a[3])
            self.emu.mem_write(a[1], chunk)
            return len(chunk)
        if cmd == 13:
            if not writable:
                return -1
            if a[2] > hp.stat().st_size:
                return -5
            with open(hp, 'r+b') as f:
                f.seek(a[2])
                f.write(bytes(self.emu.mem_read(a[1], a[3])))
            return a[3]
        if cmd == 15:
            del self.handles[a[0]]
        return 0

    def file(self, cmd, a, cstr):
        if cmd == 0:
            return 1
        if cmd >= 12:
            return self.open_file(cmd, a)
        path = cstr(a[0])
        if any(c in ('.', '..') for c in path.split('/')):
            return -3 if cmd in (5, 6) else 0          # SdFat opens no such path
        hp = self.host(path)
        if cmd in (2, 3, 4, 7, 11) and any(
                hp.exists() and hp.samefile(p) and (cmd != 11 or w or a[1] & 2) for p, w in self.handles.values()):
            return -4 if cmd in (7, 11) else 0         # the file is open
        if cmd == 11:
            flags, reserve = a[1], a[2]
            if (not flags & 3 or flags > 15 or (flags & 12 and not flags & 2)
                    or (reserve and flags & 14 != 14)):
                return -1
            if len(self.handles) >= 4 or hp.is_dir():
                return -4
            if not hp.exists() and not flags & 4:
                return -3
            if not hp.exists() or flags & 8:
                hp.write_bytes(b'')
            if reserve:
                with open(hp, 'r+b') as f:
                    f.truncate(reserve)
            self.next_handle += 8
            self.handles[self.next_handle] = (hp, bool(flags & 2))
            return self.next_handle
        if cmd == 1:
            return 1 if hp.exists() else 0
        if cmd == 2:
            try:
                hp.write_bytes(b'')
                return 1
            except OSError:
                return 0
        if cmd == 3:
            try:
                hp.unlink()
                return 1
            except OSError:
                return 0
        if cmd == 4:
            try:
                hp.rename(self.host(cstr(a[1])))
                return 1
            except OSError:
                return 0
        if cmd == 5:
            if not hp.is_file():
                return -3
            self.emu.mem_write(a[2], struct.pack('<I', hp.stat().st_size))
            return 0
        if cmd == 6:
            if not hp.is_file():
                return -3
            with open(hp, 'rb') as f:
                f.seek(a[2])
                chunk = f.read(a[3])
            self.emu.mem_write(a[1], chunk)
            return len(chunk)
        if cmd == 7:
            data = bytes(self.emu.mem_read(a[1], a[3]))
            mode = 'r+b' if hp.exists() else 'w+b'
            with open(hp, mode) as f:
                f.seek(a[2])
                f.write(data)
            return a[3]
        if cmd == 8:
            try:
                hp.mkdir()
                return 1
            except OSError:
                return 0
        if cmd == 9:
            try:
                hp.rmdir()
                return 1
            except OSError:
                return 0
        if cmd == 10:
            if not hp.is_dir():
                return 0
            ents = sorted(hp.iterdir(), key=lambda p: p.name)
            if a[1] >= len(ents):
                return 0
            e = ents[a[1]]
            raw = e.name.encode('latin-1')
            cap = a[3]
            self.emu.mem_write(a[2], raw[:max(0, cap - 1)] + b'\0')
            self.emu.mem_write(a[4], struct.pack('<I', len(raw)))
            self.emu.mem_write(a[5], struct.pack('<I', 1 if e.is_dir() else 0))
            return 2 if len(raw) >= cap else 1
        raise AssertionError(('file', cmd))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image')
    ap.add_argument('--root', default='.')
    ap.add_argument('--max', type=int, default=4_000_000_000)
    ap.add_argument('--quiet', action='store_true')
    ap.add_argument('--count', action='store_true', help='count executed instructions (slower)')
    ap.add_argument('--keys', help='keyboard/GPU script (see the module docstring)')
    ap.add_argument('--program-path', help='NARM path reported by narm_get_program_path')
    ap.add_argument('--run-children', action='store_true',
                    help='run spawned programs (in their own runner) instead of skipping them')
    o = ap.parse_args()
    r = Runner(o.image, o.root, o.max, o.quiet, o.count, o.keys, o.program_path, o.run_children).run()
    if r.status is None:
        sys.exit(255)
    st = r.status if r.status < 0x80000000 else r.status - (1 << 32)
    if not o.quiet:
        print('exit %d (%.2fs)%s' % (st, time.time() - r.t0, ', %d instructions' % r.instr if o.count else ''))
    sys.exit(st & 255)


if __name__ == '__main__':
    main()
