"""Run the real FILEMGR main loop under Unicorn with a scripted user.

Mocks: core services, keyboard, mouse, file I/O (virtual tree), audio and
the GPU command stream (recorded as a .gdcmd trace for replay_frames.exe).
Counts executed Thumb instructions per presented frame (exact, code hook).
"""
import struct, sys, json, math
import images
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_BLOCK
from unicorn.arm_const import *

TEXT, DATA, CTX, STACK = 0x100000, 0x2000000, 0x3000000, 0x4000000
STOP, INVOKE, GET, GPU, KEYPOLL, MSTATE, MPOLL, FILE, ZERO, AUDIO, ONE = range(CTX + 0x1000, CTX + 0x1058, 8)
KEY_API, MOUSE_API, FILE_API, GPU_API, AUDIO_API = [CTX + n for n in (0x300, 0x400, 0x500, 0x200, 0x600)]


class FS:
    def __init__(self, trees):
        self.trees = trees  # storage -> {path: bytes | None(dir)}

    @staticmethod
    def norm(p):
        p = p.strip('/')
        return p

    def entries(self, storage, path):
        path = self.norm(path)
        tree = self.trees[storage]
        if path and tree.get(path, b'') is not None:
            return None
        pre = path + '/' if path else ''
        out = []
        for k in tree:
            if k.startswith(pre) and '/' not in k[len(pre):] and k != path:
                out.append((k[len(pre):], tree[k] is None))
        return out


class Machine:
    def __init__(self, image_path, fs, script, max_iters=400, count=True):
        self.image = Path(image_path).read_bytes()
        self.fs, self.script, self.max_iters = fs, script, max_iters
        self.count = count
        self.commands = []
        self.frames = []        # (iteration, instructions, upload bytes, records-ish)
        self.instr = 0
        self.frame_instr = 0
        self.frame_upload = 0
        self.frame_labels = 0
        self.frame_icons = 0
        self.frame_calls = 0
        self.iteration = 0
        self.clock = 1000
        self.keys = []
        self.mouse_events = []
        self.mouse = [320, 240, 0, 3]
        self.presents = 0
        self.audio = {'loaded': False}
        self.labels = {}
        self.iter_instr = []

    # --- script helpers -------------------------------------------------
    def apply_script(self):
        for step in [s for s in self.script if s[0] == self.iteration]:
            kind = step[1]
            if kind == 'key':
                self.keys.append((step[2], 1, step[4] if len(step) > 4 else 0, step[3] if len(step) > 3 else 0))
            elif kind == 'move':
                self.mouse[0], self.mouse[1] = step[2], step[3]
                self.mouse_events.append((1, step[2], step[3], 0, self.mouse[2], 0))
            elif kind in ('down', 'up'):
                bit = step[2]
                if kind == 'down':
                    self.mouse[2] |= bit
                    t = 2
                else:
                    self.mouse[2] &= ~bit
                    t = 4
                self.mouse_events.append((t, self.mouse[0], self.mouse[1], 0, self.mouse[2], bit))
            elif kind == 'click':
                bit = step[2] if len(step) > 2 else 1
                self.mouse[2] |= bit
                self.mouse_events.append((2, self.mouse[0], self.mouse[1], 0, self.mouse[2], bit))
                self.mouse[2] &= ~bit
                self.mouse_events.append((4, self.mouse[0], self.mouse[1], 0, self.mouse[2], bit))
            elif kind == 'wheel':
                self.mouse_events.append((8, self.mouse[0], self.mouse[1], step[2], self.mouse[2], 0))
            elif kind == 'label':
                self.labels[self.presents] = step[2]
            elif kind == 'advance':
                self.clock += step[2]

    def run(self):
        image = self.image
        u32 = lambda o: struct.unpack_from('<I', image, o)[0]
        align = lambda n, a: (n + a - 1) & ~(a - 1)
        emu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.emu = emu
        emu.mem_map(TEXT, align(u32(0x20), 4096))
        emu.mem_map(DATA, 0x800000)
        emu.mem_map(CTX, 0x2000)
        emu.mem_map(STACK, 0x10000)
        size = u32(0x2c)
        data = align(size, u32(0x3c))
        emu.mem_write(TEXT, image[u32(0x1c):u32(0x1c) + u32(0x20)])
        if size:
            emu.mem_write(DATA, image[u32(0x28):u32(0x28) + size])
        if u32(0x38):
            emu.mem_write(DATA + data, image[u32(0x34):u32(0x34) + u32(0x38)])
        fast_text, fast_data = 0x20000000, 0x20040000
        for address, offset, sz, msz in ((fast_text, u32(0x88), u32(0x8c), u32(0x8c)),
                                          (fast_data, u32(0x90), u32(0x94), u32(0x94) + u32(0x98))):
            if msz:
                emu.mem_map(address, align(msz, 4096))
            if sz:
                emu.mem_write(address, image[offset:offset + sz])

        def put(a, v):
            emu.mem_write(a, struct.pack('<I', v & 0xffffffff))
        for i in range(u32(0x54)):
            off, target, kind, flags = struct.unpack_from('<IIHH', image, u32(0x50) + 12 * i)
            if not kind:
                continue
            base = {1: DATA, 2: TEXT, 3: TEXT, 4: CTX, 5: fast_data, 6: fast_text}[kind]
            put((fast_data if flags & 1 else DATA) + off, (base + target) | (kind in (3, 6)))
        for a, v in ((CTX + 8, CTX + 0x100), (CTX + 52, KEY_API), (CTX + 56, GPU_API),
                     (CTX + 60, AUDIO_API), (CTX + 64, FILE_API), (CTX + 0x110, INVOKE | 1),
                     (CTX + 0x114, ZERO | 1), (CTX + 0x118, STOP | 1), (CTX + 0x11c, GET | 1),
                     (GPU_API + 8, GPU | 1), (KEY_API + 8, ZERO | 1), (KEY_API + 12, KEYPOLL | 1),
                     (KEY_API + 16, ZERO | 1), (KEY_API + 20, ZERO | 1),
                     (MOUSE_API + 8, MSTATE | 1), (MOUSE_API + 12, MPOLL | 1),
                     (MOUSE_API + 16, ZERO | 1), (MOUSE_API + 20, ZERO | 1),
                     (MOUSE_API + 24, ZERO | 1), (MOUSE_API + 28, ZERO | 1),
                     (FILE_API + 8, FILE | 1), (AUDIO_API + 8, ONE | 1), (AUDIO_API + 12, AUDIO | 1),
                     (AUDIO_API + 16, ZERO | 1), (AUDIO_API + 20, ZERO | 1), (AUDIO_API + 24, ZERO | 1)):
            put(a, v)
        for a in range(STOP, ONE + 1, 8):
            emu.mem_write(a, b'\x70\x47')
        for r, v in ((UC_ARM_REG_R9, DATA), (UC_ARM_REG_R10, CTX), (UC_ARM_REG_SP, STACK + 0xf000),
                     (UC_ARM_REG_LR, STOP | 1), (UC_ARM_REG_FPEXC, 1 << 30)):
            emu.reg_write(r, v)
        if u32(0x94) or u32(0x98):
            emu.reg_write(UC_ARM_REG_R11, fast_data)

        def cstr(a):
            b = bytes(emu.mem_read(a, 256))
            return b[:b.index(0)].decode('latin-1')

        def hook(cpu, address, _s, _d):
            ctx, cmd, args, words = (cpu.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            result = 0
            if address == INVOKE:
                a = struct.unpack('<%dI' % words, cpu.mem_read(args, words * 4)) if words else ()
                if cmd == 1:
                    result = self.clock
                elif cmd == 2:
                    result = self.clock * 1000
                elif cmd == 4:  # sleep: one main-loop iteration
                    self.clock += max(1, a[0] if a else 1)
                    self.iter_instr.append(self.instr)
                    self.iteration += 1
                    if self.iteration >= self.max_iters:
                        cpu.emu_stop()
                    self.apply_script()
                elif cmd == 9:
                    result = 1
                elif cmd == 0x0c:
                    result = 0
                elif cmd == 0x0d:
                    result = 7
                elif cmd == 3:
                    result = 42
                elif cmd == 0x12:
                    op, ptr = a[0], a[1]
                    x, y = struct.unpack('<qq', cpu.mem_read(ptr, 16))
                    if op in (25, 27):
                        q = abs(x) // abs(y) * (-1 if (x < 0) != (y < 0) else 1)
                        cpu.mem_write(ptr + 16, struct.pack('<q', q if op == 25 else x - y * q))
                    else:
                        raise AssertionError(('numeric op', op))
                elif cmd not in (0, 10, 11):
                    raise AssertionError(('invoke', cmd))
            elif address == GET:
                result = {0x100: KEY_API, 0x101: MOUSE_API, 0x300: FILE_API, 0x500: GPU_API, 0x700: AUDIO_API}[cmd]
            elif address == KEYPOLL:
                if self.keys:
                    k, act, mods, ch = self.keys.pop(0)
                    cpu.mem_write(cmd, struct.pack('<HBBIHH', k, act, mods, ch, 0, 0))
                    result = 1
            elif address == MSTATE:
                cpu.mem_write(cmd, struct.pack('<iiII', *self.mouse))
            elif address == MPOLL:
                if self.mouse_events:
                    t, x, y, wheel, buttons, changed = self.mouse_events.pop(0)
                    cpu.mem_write(cmd, struct.pack('<IiiiiiIII', t, x, y, 0, 0, wheel, buttons, changed, self.clock * 1000))
                    result = 1
            elif address == FILE:
                a = struct.unpack('<%dI' % words, cpu.mem_read(args, words * 4)) if words else ()
                result = self.file(cmd, a, cstr)
            elif address == AUDIO:
                a = struct.unpack('<%dI' % words, cpu.mem_read(args, words * 4)) if words else ()
                result = self.audio_cmd(cmd, a)
            elif address == ONE:
                result = 3
            elif address == GPU:
                arg = struct.unpack('<' + 'I' * words, cpu.mem_read(args, words * 4)) if words else ()
                payload = struct.pack('<' + 'I' * words, *arg)
                if cmd == 0x100:
                    result = 1 ^ (self.presents & 1)
                elif cmd == 3:
                    assert 0 < arg[2] <= 956 and 0x280000 <= arg[0] < 0x800000, arg
                    payload = struct.pack('<I', arg[0]) + bytes(cpu.mem_read(arg[1], arg[2]))
                    self.frame_upload += arg[2]
                    if 0x3f0000 <= arg[0] < 0x5f0000: self.frame_labels += arg[2]
                    elif 0x2f0000 <= arg[0] < 0x300000: self.frame_icons += arg[2]
                    self.frame_calls += 1
                elif cmd == 8:
                    cpu.mem_write(arg[2], bytes(arg[1]))
                    payload = payload[:8]
                elif cmd in (0x109,):
                    cmd = 7
                elif cmd == 0x10A:
                    cmd = None
                if cmd is not None and cmd != 0x10A:
                    self.commands.append((cmd, payload))
                if cmd == 7:
                    self.frames.append(dict(iteration=self.iteration, instructions=self.instr - self.frame_instr,
                                            upload=self.frame_upload, calls=self.frame_calls, labels=self.frame_labels, icons=self.frame_icons,
                                            label=self.labels.get(self.presents, '')))
                    self.frame_instr = self.instr
                    self.frame_upload = 0
                    self.frame_labels = 0
                    self.frame_icons = 0
                    self.frame_calls = 0
                    self.presents += 1
            elif address not in (ZERO, STOP):
                raise AssertionError(hex(address))
            cpu.reg_write(UC_ARM_REG_R0, result & 0xffffffff)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        emu.hook_add(UC_HOOK_CODE, hook, begin=STOP, end=ONE)
        if self.count:
            def blk(cpu, address, size, _d):
                self.instr += self.block_counts.get(address) or self.count_block(address, size)
            self.block_counts = {}
            emu.hook_add(UC_HOOK_BLOCK, blk)
        self.apply_script()
        emu.emu_start((TEXT + u32(0x18)) | 1, STOP, count=4_000_000_000)
        return self

    def count_block(self, address, size):
        # Count Thumb instructions by halfword decoding of the block.
        code = bytes(self.emu.mem_read(address, size))
        n, i = 0, 0
        while i < size:
            hw = code[i] | (code[i + 1] << 8)
            i += 4 if (hw >> 11) in (0x1d, 0x1e, 0x1f) else 2
            n += 1
        self.block_counts[address] = n
        return n

    # --- file service ---------------------------------------------------
    def file(self, cmd, a, cstr):
        emu = self.emu
        fs = self.fs
        if cmd == 0:
            return 1
        storage = a[2] if cmd == 4 else (a[1] if cmd in (1, 2, 3, 5, 8, 9) else a[-1])
        tree = fs.trees[storage]
        path = FS.norm(cstr(a[0]))
        if cmd == 1:
            return 1 if path in tree or path == '' else 0
        if cmd == 2:
            if path in tree:
                return 0
            tree[path] = b''
            return 1
        if cmd == 3:
            if path in tree and tree[path] is not None:
                del tree[path]
                return 1
            return 0
        if cmd == 4:
            new = FS.norm(cstr(a[1]))
            if path not in tree or new in tree:
                return 0
            for key in [k for k in tree if k == path or k.startswith(path + '/')]:
                tree[new + key[len(path):]] = tree.pop(key)
            return 1
        if cmd == 5:
            if path not in tree or tree[path] is None:
                return -3
            emu.mem_write(a[2], struct.pack('<I', len(tree[path])))
            return 0
        if cmd == 6:
            if path not in tree or tree[path] is None:
                return -3
            chunk = tree[path][a[2]:a[2] + a[3]]
            emu.mem_write(a[1], chunk)
            return len(chunk)
        if cmd == 7:
            if path not in tree or tree[path] is None:
                tree[path] = b''
            old = bytearray(tree[path])
            new = bytes(emu.mem_read(a[1], a[3]))
            if len(old) < a[2]:
                old += bytes(a[2] - len(old))
            old[a[2]:a[2] + a[3]] = new
            tree[path] = bytes(old)
            return a[3]
        if cmd == 8:
            if path in tree:
                return 0
            tree[path] = None
            return 1
        if cmd == 9:
            if path in tree and tree[path] is None and not fs.entries(storage, path):
                del tree[path]
                return 1
            return 0
        if cmd == 10:
            ents = fs.entries(storage, path)
            if ents is None or a[1] >= len(ents):
                return 0
            name, isdir = ents[a[1]]
            raw = name.encode('latin-1')
            cap = a[3]
            emu.mem_write(a[2], raw[:max(0, cap - 1)] + b'\0')
            emu.mem_write(a[4], struct.pack('<I', len(raw)))
            emu.mem_write(a[5], struct.pack('<I', 1 if isdir else 0))
            return 2 if len(raw) >= cap else 1
        raise AssertionError(('file', cmd))

    def audio_cmd(self, cmd, a):
        au = self.audio
        if cmd == 8:
            return 0
        if cmd in (0, 4, 10, 12):
            au.update(loaded=True, start=self.clock, frame0=a[1] if cmd in (4, 12) and len(a) > 1 else 0, paused=False, active=True)
            return 0
        if cmd == 2:
            au['active'] = False
            return 0
        if cmd == 7:
            au['paused'] = bool(a[1])
            return 0
        if cmd == 6:
            if not au.get('loaded'):
                return -1
            total, rate = 48000 * 200, 48000
            pos = min(total, au['frame0'] + (self.clock - au['start']) * 48)
            self.emu.mem_write(a[1], struct.pack('<I', pos))
            self.emu.mem_write(a[2], struct.pack('<I', total))
            self.emu.mem_write(a[3], struct.pack('<I', rate))
            self.emu.mem_write(a[4], struct.pack('<I', (1 if au['active'] else 0) | (2 if au['paused'] else 0)))
            return 0
        return 0

    def write_trace(self, path):
        Path(path).write_bytes(b''.join(struct.pack('<II', c, len(d)) + d for c, d in self.commands))


def demo_fs():
    narm = b'NARM' + bytes([160, 0, 1, 0, 0, 0, 0, 0, 1, 0, 8, 0]) + bytes(400)
    wav = b'RIFF' + bytes(4) + b'WAVE' + bytes(200)
    sd = {
        'Music': None, 'Music/big.bin': bytes(range(256)) * 1200, 'Music/Albums': None, 'Music/Albums/Live at the Grand Hall 2026': None, 'Music/Albums/Live at the Grand Hall 2026/Disc one': None, 'Music/Albums/Live at the Grand Hall 2026/Disc one/01 Opening.wav': b'RIFF' + bytes(4) + b'WAVE' + bytes(100), 'Music/Daft Groove.wav': wav, 'Music/Rain Loop.wav': wav,
        'Pictures': None, 'Pictures/sunset.bmp': images.bmp(), 'Pictures/garden.png': images.png(), 'Programs': None, 'Programs/calc640.narm': narm,
        'Documents': None, 'Documents/notes.txt': b'Shopping list\nMilk\nBread\n' * 4,
        'filemgr.narm': narm, 'mc10.narm': narm, 'demo9.narm': narm,
        'Readme.txt': b'Welcome to the MPC-2350 computer.\n' * 30,
        'startup.bas': b'10 PRINT "HELLO"\n20 GOTO 10\n',
        'theme song.wav': wav, 'photo.bmp': b'BM' + bytes(60),
        'A very long file name that keeps going and going.txt': b'x' * 1234,
        'config.ini': b'[video]\nmode=640x480\n', 'log 2026-11-13.txt': b'boot ok\n' * 300,
    }
    for i in range(14):
        sd[f'track{i:02d}.wav'] = wav
    flash = {'system': None, 'data': None, 'data/filemgr.narm': narm, 'boot.cfg': b'cfg'}
    return FS({0: flash, 1: sd})


if __name__ == '__main__':
    image, trace, script_file, meta = sys.argv[1:5]
    script = json.loads(Path(script_file).read_text())
    m = Machine(image, demo_fs(), [tuple(s) for s in script['steps']], max_iters=script.get('iters', 300)).run()
    m.write_trace(trace)
    Path(meta).write_text(json.dumps(m.frames, indent=1))
    for i, f in enumerate(m.frames):
        print(f"frame {i:3d} it {f['iteration']:4d} {f['instructions']:>11,} instr  {f['upload']:>8,} B upload  {f['calls']:4d} calls  text {f['labels']:>7,}  icons {f['icons']:>6,}")
