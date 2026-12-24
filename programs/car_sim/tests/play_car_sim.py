"""Plays the real DRIVE LAB program (not a test build) under Unicorn: the main
loop, the menu and the files, with a scripted keyboard, mouse and SD card.

A test is a generator: it is resumed once per input frame (when the game reads
the mouse), presses keys and buttons on the Player it got, and looks at the
game's variables through symbols it names. When it ends, the game is asked to
close. Used by check_controls.py and check_config.py.
"""
import struct
import subprocess
import sys
from pathlib import Path

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, \
    UC_ARM_REG_R2, UC_ARM_REG_R3

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))
from check_car_sim import Machine, execute, build_replay, load_frames  # noqa: E402

COMPILER = ROOT.parent / "Compiler_For_NARM/narmcc.exe"
KEYS = dict(W=0x1A, S=0x16, A=4, C=6, D=7, E=8, F=9, X=0x1B, R=0x15, T=0x17, L=0x0F, M=0x10, Z=0x1D,
            ESC=0x29, ENTER=0x28, TAB=0x2B, B=0x05, SPACE=0x2C, F1=0x3A, F3=0x3C, G=0x0A, SHIFT=0xE1,
            CTRL=0xE0, ALT=0xE2, RALT=0xE6, V=0x19, P=0x13, Q=0x14, UP=0x52, DOWN=0x51, RIGHT=0x4F)
KEYS.update({str(i): 0x1D + i for i in range(1, 10)})
LEFT, RIGHT, MIDDLE = 1, 2, 4
FRAME_US = 33_333


def build(out, *defines):
    """The program itself, plus `defines` (CS_PLAY turns on the test's symbols)."""
    out.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(COMPILER), str(ROOT / "programs/car_sim/car_sim.tc"), "-O3", "--preemptive", "-DCS_PLAY=1",
                    *[f"-D{d}" for d in defines], "-I", str(ROOT / "sdk"), "-I", str(COMPILER.parent),
                    "-o", str(out)], check=True, capture_output=True)
    return out


class Player(Machine):
    def __init__(self, test, files=None):
        super().__init__(False)
        self.test = test(self)
        self.files = {} if files is None else files     # path -> bytes: the SD card
        self.held = set()
        self.key_events = []
        self.mouse = [320, 240, 0, 3]
        self.mouse_events = []
        self.motion = [0, 0, 0]
        self.relative = 0
        self.frame_number = 0
        self.closing = self.done = False
        self.focus = True
        self.system_events = []
        self.file_log = []               # (command, path) of everything but the sound bank
        self.short_write = False         # the card is full: writes store half
        self.saved_probe = {}

    # ---- what a test does -----------------------------------------------------------
    def key(self, name, down=True):
        code = KEYS[name]
        if down and code not in self.held:
            self.held.add(code)
            self.key_events.append((code, 1, 0, ord(name) if len(name) == 1 else 0))
        elif not down and code in self.held:
            self.held.discard(code)
            self.key_events.append((code, 2, 0, 0))

    def tap(self, name):
        """Down for two frames, up for two."""
        self.key(name)
        yield
        yield
        self.key(name, False)
        yield
        yield

    def type(self, text):
        for c in text:
            self.key_events.append((0x1E, 1, 0, ord(c)))

    def button(self, bit, down=True):
        was = self.mouse[2]
        self.mouse[2] = was | bit if down else was & ~bit
        if self.mouse[2] != was:
            self.mouse_events.append((2 if down else 4, self.mouse[0], self.mouse[1], 0, self.mouse[2], bit))

    def click(self, x, y, bit=LEFT):
        self.mouse[0], self.mouse[1] = x, y
        self.button(bit)
        yield
        self.button(bit, False)
        yield
        yield

    def lose_focus(self, sleeps):
        """Another program in front for that many of the game's sleeps."""
        self.focus, self.away = False, sleeps
        self.system_events.append(2)

    def wait(self, frames):
        for _ in range(frames):
            yield

    # ---- the game's variables, through the probe table (CS_PLAY) -----------------------
    def probe(self, index):
        """Word `index` of csPlay, which the game fills once a frame."""
        address = self.probe_base()
        return struct.unpack("<i", bytes(self.uc.mem_read(address + index * 4, 4)))[0]

    def probe_base(self):
        if "base" not in self.saved_probe:
            image = bytes(self.uc.mem_read(0x2000000, 0x800000))
            at = image.find(struct.pack("<4I", 0x434C4159, 0x50524F42, 0x45544142, 0x4C455F31))
            assert at >= 0, "no probe table in the arena"
            self.saved_probe["base"] = 0x2000000 + at + 16
        return self.saved_probe["base"]

    # ---- services -------------------------------------------------------------------------
    def file_service(self, uc, command, args):
        path = self.c_string(uc, args[0])
        if path == "/car_sim.snd":
            return super().file_service(uc, command, args)
        self.file_log.append((command, path))
        if command == 1:
            return int(path in self.files)
        if command == 2:
            self.files[path] = b""
            return 1
        if command == 3:
            return int(self.files.pop(path, None) is not None)
        if command == 4:
            to = self.c_string(uc, args[1])
            if path not in self.files or to in self.files:
                return 0
            self.files[to] = self.files.pop(path)
            return 1
        if path not in self.files and command in (5, 6):
            return -3 & 0xFFFFFFFF
        if command == 5:
            uc.mem_write(args[2], struct.pack("<I", len(self.files[path])))
            return 0
        if command == 6:
            chunk = self.files[path][args[2]:args[2] + args[3]]
            uc.mem_write(args[1], chunk)
            return len(chunk)
        assert command == 7, hex(command)
        data = bytes(uc.mem_read(args[1], args[3]))
        if self.short_write:
            data = data[:len(data) // 2]
        old = bytearray(self.files.get(path, b""))
        old += bytes(max(0, args[2] - len(old)))
        old[args[2]:args[2] + len(data)] = data
        self.files[path] = bytes(old)
        return len(data)

    def tick(self):
        # Unicorn 2.1 on Windows can fault in the host translation cache
        # during the bank stair climb even with a flush every 64 frames.
        # Flush at an input service boundary, preserving the guest state.
        if sys.platform == "win32" and self.frame_number and self.frame_number % 16 == 0:
            self.uc.ctl_flush_tb()
        self.frame_number += 1
        self.clock_us += FRAME_US // 2
        if self.done:
            return
        try:
            next(self.test)
        except StopIteration:
            self.done = self.closing = True

    def setup(self, cpu, ctx):
        self.uc = cpu
        super().setup(cpu, ctx)
        key_api, mouse_api = ctx + 0x300, ctx + 0x480
        stubs = [ctx + 0x1D00 + 0x20 * i for i in range(6)]
        key_down, key_next, m_state, m_poll, m_motion, get = stubs
        zero = ctx + 0x1C60
        for address, value in ((key_api + 8, key_down), (key_api + 12, key_next), (mouse_api + 8, m_state),
                               (mouse_api + 12, m_poll), (mouse_api + 16, m_motion), (mouse_api + 20, zero),
                               (mouse_api + 24, zero), (mouse_api + 28, zero), (ctx + 0x100 + 28, get)):
            cpu.mem_write(address, struct.pack("<I", value | 1))
        for s in stubs:
            cpu.mem_write(s, b"\x70\x47")
        interfaces = {0x500: ctx + 0x200, 0x100: key_api, 0x101: mouse_api}

        def hook(uc, address, _size, _data):
            arg = uc.reg_read(UC_ARM_REG_R1)
            result = 0
            if address == key_down:
                result = int(arg in self.held and self.focus)
            elif address == key_next:
                if self.key_events:
                    k, action, mods, ch = self.key_events.pop(0)
                    uc.mem_write(arg, struct.pack("<HBBIHH", k, action, mods, ch, 0, 0))
                    result = 1
            elif address == m_state:
                self.tick()
                uc.mem_write(arg, struct.pack("<iiII", *self.mouse))
            elif address == m_poll:
                if self.mouse_events:
                    t, x, y, wheel, buttons, changed = self.mouse_events.pop(0)
                    uc.mem_write(arg, struct.pack("<IiiiiiIII", t, x, y, 0, 0, wheel, buttons, changed, 0))
                    result = 1
            elif address == m_motion:
                uc.mem_write(arg, struct.pack("<iii", *self.motion))
                self.motion = [0, 0, 0]
            elif address == get:
                result = interfaces[arg]
            uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        cpu.hook_add(UC_HOOK_CODE, hook, begin=stubs[0], end=stubs[-1])

    def core_service(self, uc, cmd, ptr):
        """has_focus (9), the system event queue (12) and sleep (4)."""
        if cmd == 9:
            return int(self.focus)
        if cmd == 12:
            if self.closing:                # once: the game empties the queue
                self.closing = False
                return 3
            return self.system_events.pop(0) if self.system_events else 0
        if cmd == 0:
            self.clock_us += 100
        if cmd == 4:
            if not self.focus:
                self.away -= 1
                if self.away == 0:
                    self.focus = True
                    self.system_events.append(1)
            self.clock_us += 1000 * max(1, struct.unpack("<I", bytes(uc.mem_read(ptr, 4)))[0])
        return 0

    def run(self, binary):
        return execute(binary, lambda cpu, ctx: self.setup(cpu, ctx), budget=20_000_000_000)


def pictures(player, gpu, out, replay):
    """Replays the game's GPU commands through the oracle; returns its frames."""
    out.mkdir(parents=True, exist_ok=True)
    raw = out / "raw"
    raw.mkdir(exist_ok=True)
    for old in raw.glob("frame*.raw"):
        old.unlink()
    trace = out / "play.gdcmd"
    trace.write_bytes(player.trace())
    tool = replay if replay else build_replay(gpu, out)
    result = subprocess.run([str(tool), str(trace), str(raw)], capture_output=True, text=True)
    assert result.returncode == 0, f"oracle replay failed: {result.stdout}{result.stderr}"
    return load_frames(raw)
