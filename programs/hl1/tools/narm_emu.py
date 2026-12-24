"""Run a .narm program on the PC: Unicorn for the CPU, stand-ins for the firmware.

It checks behavior and counts instructions. It does not model memory speed.
"""
import collections
import math
import struct
import sys
from pathlib import Path

import numpy as np

FIRMWARE = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(FIRMWARE / "build/mmbasic-gpu/python"), str(FIRMWARE.parent / "Compiler_For_NARM/tools")]

import narm_image  # noqa: E402
from unicorn import (UC_ARCH_ARM, UC_HOOK_BLOCK, UC_HOOK_CODE, UC_MODE_THUMB, Uc, UcError)  # noqa: E402
from unicorn.arm_const import (UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,  # noqa: E402
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R10,
                               UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33)

TEXT, DATA, SRAM_CODE = 0x100000, 0x2000000, 0x20000000
STUBS, CONTEXT, TABLES, STACK, STOP = 0x30000000, 0x30001000, 0x30002000, 0x30010000, 0x30000F00
STACK_BYTES = 0x8000
FOCUS_GAINED, FOCUS_LOST = 1, 2


class EmulationError(RuntimeError):
    pass


class Emu:
    """keys: {hid: [(first frame, last frame)]}. events: {frame: system event}.
    mouse: {frame: (dx, dy)}. A frame ends at each PRESENT. For these three a sleep
    also counts as a frame, so a program that only waits still gets its input.
    buttons: {mouse button bit: [(first frame, last frame)]}. wheel: {frame: steps}."""

    def __init__(self, image, root=None, keys=None, events=None, mouse=None, frames=None, symbols=None,
                 text=TEXT, data=DATA, frame_us=16667, values=None, buttons=None, wheel=None):
        self.image, self.root = narm_image.NarmImage(bytes(image)), Path(root) if root else None
        self.keys, self.events, self.mouse = keys or {}, dict(events or {}), dict(mouse or {})
        self.buttons, self.wheel = buttons or {}, dict(wheel or {})
        self.frames, self.frame_us = frames, frame_us
        self.symbols = sorted((symbols or {}).items(), key=lambda s: s[1])
        self.text, self.data = text, data
        self.values = values or {}      # {symbol: whole number or bytes} set before the program starts
        self.frame, self.clock, self.back, self.status, self.sleeps = 0, 0, 1, None, 0
        self.shown = False          # that pass was presented, so once its swap is done it has ended
        self.drawing = []           # memory the last pass reads: (start, end)
        self.commands = []              # (command, payload), uploads as address + bytes
        self.vram = bytearray(0x800000)
        self.instructions, self.per_frame, self.functions = 0, [], collections.Counter()
        self._blocks, self._frame_start = {}, 0
        self.error = None
        self.voices, self.heard = (0, 0), []        # the voice table; what the speakers play, (n, 2) for each frame

    def _setup(self):
        uc = self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        uc.mem_map(STUBS, 0x20000)
        self.loaded = narm_image.load_unicorn(uc, self.image, text=self.text, data=self.data,
                                              code_sram=SRAM_CODE)
        names = ["invoke", "yield", "exit", "interface", "key_down", "gpu", "file",
                 "mouse_state", "mouse_poll", "mouse_motion", "mouse_cursor", "mouse_relative", "audio_status", "audio_voices"]
        stub = {n: STUBS + 4 * i for i, n in enumerate(names)}
        for address in [*stub.values(), STOP]:
            uc.mem_write(address, b"\x70\x47\x00\xbf")
        self.names = {a: n for n, a in stub.items()}

        def table(slot, functions):
            at = TABLES + 0x100 * slot
            uc.mem_write(at, struct.pack(f"<II{len(functions)}I", 8 + 4 * len(functions), 1,
                                         *(stub[f] | 1 for f in functions)))
            return at
        self.tables = {0x100: table(1, ["key_down"]), 0x500: table(2, ["gpu"]), 0x300: table(3, ["file"]),
                       0x101: table(4, ["mouse_state", "mouse_poll", "mouse_motion", "mouse_cursor",
                                        "mouse_relative"]),
                       0x700: table(5, ["audio_status", "audio_voices"])}
        uc.mem_write(TABLES, struct.pack("<8I", 32, 1 | 20 << 16, 0xFFFFFFFF, 0,
                                         *(stub[f] | 1 for f in ("invoke", "yield", "exit", "interface"))))
        words = [0] * 20
        words[2], words[10] = TABLES, TABLES + 0xF00
        words[13], words[14], words[15], words[16] = (self.tables[i] for i in (0x100, 0x500, 0x700, 0x300))
        uc.mem_write(CONTEXT, struct.pack("<20I", *words))
        uc.reg_write(UC_ARM_REG_R10, CONTEXT)
        for symbol, value in self.values.items():
            uc.mem_write(self.address(symbol), value if isinstance(value, bytes) else struct.pack("<i", value))
        uc.reg_write(UC_ARM_REG_SP, STACK + STACK_BYTES)
        uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        uc.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        uc.hook_add(UC_HOOK_CODE, self._service, begin=STUBS, end=STUBS + 4 * len(names))
        uc.hook_add(UC_HOOK_BLOCK, self._block)

    def run(self, limit=600_000_000):
        """The exit status, or None if stopped after `frames` frames."""
        self._setup()
        try:
            self.uc.emu_start(self.loaded.entry, STOP, count=limit)
        except UcError as error:
            pc = self.uc.reg_read(UC_ARM_REG_PC)
            lr = self.uc.reg_read(UC_ARM_REG_LR)
            raise EmulationError(f"{error} at {pc:#x} ({self.name(pc)}), called from {self.name(lr)}, "
                                 f"frame {self.frame}") from None
        if self.error:
            raise self.error
        pc = self.uc.reg_read(UC_ARM_REG_PC)
        if self.status is None and pc & ~1 == STOP:
            self.status = self._signed(self.uc.reg_read(UC_ARM_REG_R0))
        elif self.status is None and (self.frames is None or self.frame < self.frames):
            raise EmulationError(f"no exit after {limit} instructions, in {self.name(pc)}")
        return self.status

    def call(self, symbol, *args, limit=20_000_000):
        """Call one of the program's functions after run() has stopped. Returns r0, as an integer and as a float."""
        uc = self.uc
        sp = uc.reg_read(UC_ARM_REG_SP)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            uc.reg_write(register, value & 0xFFFFFFFF)
        inner = (sp & ~7) - 1024
        uc.mem_write(inner, struct.pack(f"<{len(args[4:])}I", *args[4:]))
        uc.reg_write(UC_ARM_REG_SP, inner)
        uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        try:
            uc.emu_start(self.address(symbol) | 1, STOP, count=limit)
        except UcError as error:
            raise EmulationError(f"{error} in {self.name(uc.reg_read(UC_ARM_REG_PC))}, called as {symbol}{args}") from None
        if uc.reg_read(UC_ARM_REG_PC) & ~1 != STOP:
            raise EmulationError(f"{symbol}{args} did not return")
        uc.reg_write(UC_ARM_REG_SP, sp)
        return self._signed(uc.reg_read(UC_ARM_REG_R0)), struct.unpack("<f", struct.pack("<I", uc.reg_read(UC_ARM_REG_R0)))[0]

    @staticmethod
    def _signed(value):
        return value - (1 << 32) if value >> 31 else value

    def address(self, symbol):
        """Where a data symbol is. Symbols hold (section, offset)."""
        section, offset = dict(self.symbols)[symbol]
        return self.loaded.placement[section] + offset

    def name(self, address):
        best = "?"
        for name, (section, offset) in self.symbols:
            if section in narm_image.CODE_SECTIONS:
                base = self.loaded.placement[section]
                if base <= base + offset <= address < base + self.image.size(section):
                    best = name
        return best

    def _block(self, uc, address, size, _):
        info = self._blocks.get(address)
        if info is None:
            code, count, at = bytes(uc.mem_read(address, size)), 0, 0
            while at < size:
                at += 4 if code[at + 1] >> 3 >= 0x1D else 2
                count += 1
            info = self._blocks[address] = (count, self.name(address) if self.symbols else "?")
        self.instructions += info[0]
        self.functions[info[1]] += info[0]

    def _cstr(self, address):
        out = bytearray()
        while (c := self.uc.mem_read(address + len(out), 1)[0]):
            out.append(c)
        return out.decode("latin-1")

    def _service(self, uc, address, _size, _):
        try:
            r = [uc.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            result = getattr(self, "_do_" + self.names[address])(*r[1:]) or 0
            uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        except Exception as error:          # an exception must not cross into Unicorn
            self.error = error
            uc.emu_stop()

    def _args(self, pointer, words):
        return struct.unpack(f"<{words}I", self.uc.mem_read(pointer, 4 * words)) if words else ()

    def now(self):
        self.clock += 1
        return self.frame * self.frame_us + self.clock

    def _do_invoke(self, service, pointer, words):
        args = self._args(pointer, words)
        if service == 1:
            return self.now() // 1000
        if service == 2:
            return self.now()
        if service == 4:
            self.clock += args[0] * 1000
            self.sleeps += 1
        if service in (6, 7):
            x, = struct.unpack("<f", struct.pack("<I", args[0]))
            return struct.unpack("<I", struct.pack("<f", (math.sin, math.cos)[service - 6](x)))[0]
        if service == 9:
            return 1
        if service == 12:
            return self.events.pop(self.frame + self.sleeps, 0)
        return 0

    def _do_yield(self, *_):
        return 0

    def _do_exit(self, status, *_):
        self.status = self._signed(status)
        self.uc.emu_stop()

    def _do_interface(self, interface, *_):
        return self.tables.get(interface, 0)

    def _do_audio_status(self, *_):
        return 3

    def _do_audio_voices(self, table, count, *_):
        self.voices = table, count
        return 0

    def _mix(self):
        """The firmware's audio_mixer.h, for the time of one frame. Gains change at once instead of over a block."""
        table, count = self.voices
        frames = round(self.frame_us * 0.048)
        out = np.zeros((frames, 2))
        for i in range(count):
            at = table + 72 * i
            v = struct.unpack("<5I3f8I2f", self.uc.mem_read(at, 72))
            samples, length, sides, loop, loop_end, rate, left, right, start, first, stop, state, position, fraction, seen, seen_stop = v[:16]
            if start != seen:
                state, position, fraction = 1, first, 0
            if stop != seen_stop:
                state = 0
            if state == 1:
                where = position + fraction / 2 ** 32 + rate * np.arange(frames + 1)
                data = np.frombuffer(bytes(self.uc.mem_read(samples, 2 * length * sides)), "<i2").astype(float).reshape(-1, sides)
                if not loop_end or loop:
                    raise AssertionError("only rings are supported")
                whole = np.floor(where[:-1]).astype(int)
                part = (where[:-1] - whole)[:, None]
                sound = data[whole % loop_end] * (1 - part) + data[(whole + 1) % loop_end] * part
                out += sound * (left, right)
                position = int(where[-1]) % loop_end
                fraction = int((where[-1] % 1) * 2 ** 32)
            self.uc.mem_write(at + 44, struct.pack("<5I", state, position, fraction, start, stop))
        self.heard.append(out)

    def _do_key_down(self, hid, *_):
        return int(any(a <= self.frame + self.sleeps <= b for a, b in self.keys.get(hid, ())))

    def _do_mouse_state(self, out, *_):
        self.uc.mem_write(out, struct.pack("<iiII", 320, 240, sum(
            bit for bit, held in self.buttons.items() if any(a <= self.frame + self.sleeps <= b for a, b in held)), 3))

    def _do_mouse_poll(self, *_):
        return 0

    def _do_mouse_motion(self, out, *_):
        self.uc.mem_write(out, struct.pack("<iii", *self.mouse.pop(self.frame + self.sleeps, (0, 0)),
                                               self.wheel.pop(self.frame + self.sleeps, 0)))

    _do_mouse_cursor = _do_mouse_relative = _do_yield

    def _do_file(self, command, pointer, words):
        args = self._args(pointer, words)
        if not self.root:
            return -2
        path = self.root / self._cstr(args[0]).lstrip("/")
        if command == 1:
            return int(path.is_file())
        if command == 2:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"")
            return 1
        if command == 3:
            existed = path.is_file()
            path.unlink(missing_ok=True)
            return int(existed)
        if not path.is_file() and command in (5, 6):
            return -3
        if command == 5:
            self.uc.mem_write(args[2], struct.pack("<I", path.stat().st_size))
            return 0
        if command == 6:
            with path.open("rb") as file:
                file.seek(args[2])
                data = file.read(args[3])
            self.uc.mem_write(args[1], data)
            return len(data)
        if command == 7:
            data = bytes(self.uc.mem_read(args[1], args[3]))
            with path.open("r+b" if path.exists() else "wb") as file:
                file.seek(args[2])
                file.write(data)
            return len(data)
        return -1

    def _pass_memory(self, address):
        """What a pass reads: its descriptor, tile table, lists and records, and the texture rows its records can reach."""
        table, tiles = struct.unpack_from("<2I", self.vram, address + 20)
        used, records = [(address, address + 32), (table, table + tiles * 8)], set()
        for at, count in struct.iter_unpack("<2I", self.vram[table:table + tiles * 8]):
            if count:
                refs = struct.unpack_from(f"<{count}I", self.vram, at)
                used.append((at, at + count * 4))
                used.append((min(r & 0x7FFFFF for r in refs), max((r & 0x7FFFFF) + (r >> 24) * 4 for r in refs)))
                records.update(refs)
        used += {rows for r in records if (rows := self._texture_rows(struct.unpack_from(f"<{r >> 24}I", self.vram, r & 0x7FFFFF)))}
        return used

    @staticmethod
    def _texture_rows(words):
        """The memory from the first to the last texture row that a record can show, or None."""
        head = words[0]
        if not head >> 27 & 1:
            return None
        rest = list(words[3 if head >> 29 & 1 else 1:])
        texture = rest.pop(0)
        base, wide, high = (texture & 0x1FFFFF) << 2, 1 << (texture >> 21 & 15), 1 << (texture >> 25 & 15)
        pitch = (rest.pop(0) >> 16) * 4 if head >> 28 & 1 else wide * 2
        point = lambda w: ((w & 0x3FFF) / 16, (w >> 16 & 0x3FFF) / 16)
        first, last = 0, high - 1                               # a repeating texture: all of it
        if head >> 24 & 3 == 3:
            (_, v), (_, top), (_, bottom) = map(point, rest[:3])
            first, last = int(v), int(v + bottom - top) - 1
        elif not texture >> 30 & 1:
            corners = [point(w) for w in rest[:4 if head >> 26 & 1 else 3]]
            signed = lambda w: (w & ~15) - (w >> 31 << 32) << (w & 15)

            def at(plane, x, y):
                return signed(plane[0]) + signed(plane[1]) * (x - corners[2][0]) + signed(plane[2]) * (y - corners[2][1])
            rows = [at(rest[-3:], *c) / at(rest[-9:-6], *c) * 1024 for c in corners]
            first, last = math.floor(min(rows) + 0.25), math.floor(max(rows) - 0.25)     # corners of slivers are a little off
        first, last = (min(max(row, 0), high - 1) for row in (first, last))
        return base + first * pitch, base + (last + 1) * pitch

    def _do_gpu(self, command, pointer, words):
        args = self._args(pointer, words)
        payload = struct.pack(f"<{words}I", *args)
        waits = command in (3, 5, 6) or (self.shown and command in (0x100, 0x109, 0x10A))
        if waits:                       # for the end of the last pass, and so does all that follows
            self.drawing, self.shown = [], False
        if command == 0x100:
            return self.back
        if command in (3, 0x10B):
            address, source, size = args
            if not 1 <= size <= 956 or address % 4 or not 0x280000 <= address <= 0x800000 - size:
                raise EmulationError(f"bad upload: {size} bytes to {address:#x}")
            if command == 0x10B and any(address < end and start < address + size for start, end in self.drawing):
                raise EmulationError(f"upload to {address:#x} would change the pass being drawn")
            command = 3
            data = bytes(self.uc.mem_read(source, size))
            self.vram[address:address + size] = data
            payload = struct.pack("<I", address) + data
        elif command == 0x10A:
            return 0
        elif command in (7, 0x109):
            if args[0] != self.back:
                raise EmulationError("presented the buffer already on screen")
            if command == 7:
                self.drawing = []
            self.shown = command == 0x109
            command, self.back = 7, self.back ^ 1
            self.commands.append((command, payload))
            self.per_frame.append((self.instructions - self._frame_start, self.functions))
            self.functions, self._frame_start = collections.Counter(), self.instructions
            self.frame, self.clock = self.frame + 1, 0
            self._mix()
            if self.frames is not None and self.frame >= self.frames:
                self.uc.emu_stop()
            return 0
        elif command == 4:
            self.drawing, self.shown = self._pass_memory(args[0]), False
        elif command not in (5, 6):
            return 0
        self.commands.append((command, payload))
        return 0
