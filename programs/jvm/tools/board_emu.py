"""Runs java.narm in Half-Life's board emulator, with an SD card kept in memory."""
import ctypes
import re
import struct
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT.parent / "hl1/tools")]
import build_pc  # noqa: E402
import narm_emu  # noqa: E402
import numpy as np  # noqa: E402
import library  # noqa: E402
import screen  # noqa: E402
from narm_emu import DATA, STACK, STACK_BYTES, EmulationError  # noqa: E402,F401
from unicorn import UC_HOOK_BLOCK, UC_PROT_READ, UC_PROT_WRITE, UC_PROT_EXEC  # noqa: E402
from narm_image import CODE_PSRAM, CODE_SRAM, CODE_SRAM_PREFER, FAST_DATA, RODATA  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1  # noqa: E402

LIBRARY = "/java/lib/"
SWAP, LOG = "/java/swap.bin", "/java/out.txt"
CREATE, REMOVE, RENAME, SIZE, READ, WRITE, MKDIR, RMDIR, ENTRY = 2, 3, 4, 5, 6, 7, 8, 9, 10
OPEN, HANDLE_READ, HANDLE_WRITE, SYNC, CLOSE = 11, 12, 13, 14, 15        # OPEN_FILE_DESIGN.md
BAD, NO_CARD, NOT_FOUND, NO_OPEN, NO_SEEK, FAILED, NO_PIECE = -1, -2, -3, -4, -5, -6, -7
SWAP_START = 32768
_make_uc = narm_emu.Uc
CACHE = 68 << 20            # for translated code; no other piece of memory has this size
SECTION_FLAG_OPTIONAL = 2


def claim_cache():
    """Unicorn 2.1.4 on Windows takes its cache 4 MB at a time and dies at the end of it, if less than that is left. So it gets all of it now."""
    if sys.platform != "win32":
        return
    kernel = ctypes.WinDLL("kernel32")
    kernel.VirtualQuery.argtypes = [ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
    kernel.VirtualAlloc.argtypes, kernel.VirtualAlloc.restype = [ctypes.c_size_t, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32], ctypes.c_size_t
    place, sizes, info = 0, {}, (ctypes.c_uint64 * 6)()             # start, start of the whole, protection, size, state and protection, kind
    while kernel.VirtualQuery(place, info, ctypes.sizeof(info)):
        if info[1]:
            sizes[info[1]] = sizes.get(info[1], 0) + info[3]
        place = info[0] + info[3]
    found = [start for start, size in sizes.items() if size == CACHE]
    if not found or not all(kernel.VirtualAlloc(start, CACHE, 0x1000, 0x40) for start in found):
        raise EmulationError("the emulator's cache for code was not found, or there is no memory for it")


class Board(narm_emu.Emu):
    """run: the text of /java/run.txt, or None for no such file. files: {path on the card: bytes, or a folder on the PC}.
    library: False for a card without /java/lib. fail: (n, result): the nth write to the swap file returns result.
    count: count instructions, which makes it ten times slower. microseconds: the clock's start.
    tick: how many microseconds pass at each look at the clock. happens: {microseconds: system event}.
    card_out: from this time on there is no card, and each file call takes 4.25 s to find that out, as the firmware does.
    lose_log: (n, result): the nth write to the log returns result. no_swap_file: it cannot be made.
    full: bytes until the card is full, or (n, bytes): so many are left after n pictures of the program's window. exfat: folders look as on a card with that system.
    typed: {microseconds: text}; \\b is Backspace, \\x04 Ctrl+D.
    Escape is pressed as soon as the program looks at it twice.
    actions: {microseconds, or if below 1000 after so many pictures of the program's window: [(USB's number of a key, 1 press or 2 release
    or 3 repeat, its letter) or (dx, dy, buttons, wheel) of the mouse, ...]}. The firmware keeps 32 of each.
    loses: {n: how}: at the program's nth request to the GPU another program takes the screen. "asked": when the VM asks for events;
    "forced": at once, which the firmware does 250 ms after nobody asked; "away": requests fail for a while.
    gpu_fails: {n: result}: the nth pass is not drawn, and until a reset the GPU does nothing more.
    link: data to and from the GPU takes time, 0.4 s for 1 MB. banner: (from, to), microseconds: the firmware's own text over the picture.
    red_blue: the GPU gives the screen back with red and blue exchanged.
    keeps: only the last so many pictures, and every 20th before them; the others are None.
    api_minor: the firmware's; below 23 it keeps no files open. space: the largest free piece of the card, in bytes.
    code_sram: preferred code fits in private SRAM. With False the image runs from flash.
    refuse_write: reject the nth code publication to exercise interpreter fallback.
    away: {n: what}: before the nth call that names an open file, the card was away. what: "back", "pulled" (nobody has noticed yet) or
    the content of the swap file on another card.
    sound: the firmware has its table of voices. `played` is what its mixer made of them, `voices` the table now.
    pictures: the GPU is the reference renderer (tools/screen.cpp), and `views` has every picture: (time, "window" or "console", its pixels)."""

    def __init__(self, image, symbols, run="-cp /java/classes Hello", files=None, library=True, fail=None, count=False, seconds=60, microseconds=0, tick=1, happens=None, card_out=None, lose_log=None, no_swap_file=False, full=None, exfat=False, typed=None, pictures=False, actions=None, mouse=True, loses=None, gpu_fails=None, red_blue=False, link=False, banner=None, keeps=None, api_minor=26, space=1 << 30, away=None, sound=True, code_sram=True, refuse_write=0, code_psram=True, **options):
        self.code_sram, self.refuse_write = code_sram, refuse_write
        self.code_psram = code_psram
        self.psram_bytes = self.sram_bytes = 0
        self.code_writes = self.code_bytes = 0
        super().__init__(image, symbols=symbols, **options)
        self.files = {}
        self.folders = {}
        for name, what in (files or {}).items():
            if isinstance(what, Path):
                self.folders[name] = what
            else:
                self.files[name] = bytearray(what)
        if run is not None:
            self.files["/java/run.txt"] = bytearray(run.encode())
        self.library, self.fail, self.count, self.seconds = library, fail, count, seconds
        self.time, self.tick, self.happens = microseconds, tick, dict(happens or {})
        self.card_out, self.lose_log, self.no_swap_file = card_out, lose_log, no_swap_file
        self.full_after, self.full = full if isinstance(full, tuple) else (None, None), None if isinstance(full, tuple) else full
        self.exfat, self.made, self.keeps = exfat, {"/java"}, keeps
        self.log_writes, self.file_calls, self.closing = 0, 0, None
        self.api_minor, self.space, self.away = api_minor, space, dict(away or {})
        self.handles, self.handle_uses, self.handle_calls, self.mount, self.mounted = {}, 0, 0, 0, True      # {handle: [path, writable, mount]}
        self.syncs, self.path_writes, self.exchanged = 0, 0, None
        self.sizes, self.saved = {}, {}     # of reserved files, whose bytes in self.files are only those written; what the card knows of a file being written
        self.path_reads, self.refused, self.gaps, self.open_most, self.reserved = {}, [], 0, 0, None
        self.sound, self.played, self.mixed, self.mixer, self.quiet = sound, [], 0, None, 0
        self.escape = True
        self.typed = [(t, c) for t, text in sorted((typed or {}).items()) for c in text]
        self.focused = True
        self.buffers = np.zeros((2, 480, 640), "<u2")
        self.uploaded, self.rows = 0, 0
        self.presents = []          # (time, bytes uploaded for it, copies, the picture; None for the older ones)
        self.reads, self.writes, self.library_calls, self.swap_most = 0, 0, 0, 0
        self.late = False
        self.shown_by, self.lines, self.views = None, 0, []
        self.actions, self.has_mouse = dict(actions or {}), mouse
        self.keys_waiting, self.mouse_waiting, self.keys_held, self.buttons_held = [], [], set(), 0
        self.red_blue, self.link, self.banner = red_blue, link, banner
        self.banner_flipped = self.frame_open = False
        self.log_at_reset = None
        self.loses, self.gpu_fails, self.requests, self.passes, self.gpu_works, self.resets = dict(loses or {}), dict(gpu_fails or {}), 0, 0, True, 0
        if pictures:
            self.folder = tempfile.TemporaryDirectory(dir=build_pc.OUT, prefix="t-", ignore_cleanup_errors=True)
            self.shown_by = subprocess.Popen([str(screen.EXE), self.folder.name], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    def _setup(self):
        # api_minor can simulate legacy file services in tests. On a real
        # board the loader checks the image's minimum API before launch.
        omitted = set()
        for kind, available in ((CODE_SRAM, self.code_sram), (CODE_PSRAM, self.code_psram)):
            section = self.image.section(kind)
            if (not available or self.api_minor < 26) and section.flags & SECTION_FLAG_OPTIONAL:
                assert not section.file_bytes
                omitted.add(kind)
                del self.image.sections[kind]
        load_image = narm_emu.narm_image.load_unicorn
        def load(*args, **kwargs):
            return load_image(*args, **kwargs, prefer_in_sram=self.code_sram, code_psram=0x11400000)
        def make(*args):
            uc = _make_uc(*args)
            uc.ctl_set_tcg_buffer_size(CACHE)
            add = uc.hook_add
            uc.hook_add = lambda kind, *a, **k: 0 if kind == UC_HOOK_BLOCK and not self.count else add(kind, *a, **k)
            return uc
        narm_emu.Uc = make
        narm_emu.narm_image.load_unicorn = load
        try:
            super()._setup()
        finally:
            narm_emu.Uc = _make_uc
            narm_emu.narm_image.load_unicorn = load_image
        claim_cache()
        # Unicorn defaults to RWX. Enforce RX for code and NX for all
        # process data. Only the host service may publish new instructions.
        def protect(start, size, rights):
            if size:
                lo = start & ~4095
                self.uc.mem_protect(lo, ((start + size + 4095) & ~4095) - lo, rights)
        p = self.loaded.placement
        for r in self.image.relocations:
            if r.target_section in omitted:
                self.uc.mem_write(p[r.patch_section] + r.patch_offset, bytes(4))
        self.code_base = p[CODE_SRAM]
        self.code_end = self.code_base + self.image.size(CODE_SRAM)
        if self.code_sram and self.image.size(CODE_SRAM_PREFER):
            self.code_end = p[CODE_SRAM_PREFER] + self.image.size(CODE_SRAM_PREFER)
        self.psram_base = p[CODE_PSRAM] if self.image.size(CODE_PSRAM) else 0
        self.psram_end = self.psram_base + self.image.size(CODE_PSRAM)
        self.writable = [(self.data, self.loaded.data_bytes), (p[FAST_DATA], self.image.size(FAST_DATA)),
                         (STACK + STACK_BYTES - self.image.stack_bytes, self.image.stack_bytes)]
        protect(self.code_base, self.code_end - self.code_base, UC_PROT_READ | UC_PROT_EXEC)
        protect(self.psram_base, self.image.size(CODE_PSRAM), UC_PROT_READ | UC_PROT_EXEC)
        for start, size in self.writable:
            protect(start, size, UC_PROT_READ | UC_PROT_WRITE)
        # narm_emu maps a 128 KiB sandbox for gates, tables and stack.
        # Leave no executable scratch area above the stack.
        protect(STACK + STACK_BYTES, narm_emu.STUBS + 0x20000 - STACK - STACK_BYTES, 0)
        protect(STACK, STACK_BYTES - self.image.stack_bytes, 0)
        protect(narm_emu.STUBS, 4096, UC_PROT_READ | UC_PROT_EXEC)
        protect(narm_emu.CONTEXT, STACK - narm_emu.CONTEXT, UC_PROT_READ)
        stub = {name: address | 1 for address, name in self.names.items()}
        self.uc.mem_write(narm_emu.TABLES + 4, struct.pack("<2H", 1, self.api_minor))
        self.uc.mem_write(self.tables[0x100], struct.pack("<4I", 16, 1, stub["key_down"], stub["audio_status"]))      # the VM never asks for the mouse's motion, so sound can use its place, and the keyboard's events that of sound
        self.uc.mem_write(self.tables[0x700], struct.pack("<4I", 20, 2, stub["mouse_motion"], stub["audio_voices"]))
        if not self.sound:
            del self.tables[0x700]

    def run(self, limit=0):
        def stop():
            self.late = True
            self.uc.emu_stop()
        timer = threading.Timer(self.seconds, stop)
        timer.start()
        try:
            return super().run(limit)
        except EmulationError as error:
            if self.late:
                raise EmulationError(f"took longer than {self.seconds} s; the log so far:\n{self.log[-1500:]}") from None
            raise EmulationError(f"{error}\n{self.log[-1500:]}") from None
        finally:
            timer.cancel()
            if self.shown_by:
                self.shown_by.stdin.close()
                self.shown_by.wait(10)

    @property
    def log(self):
        return self.files.get(LOG, b"").decode("utf-8", "replace")

    def stack_used(self):
        """The deepest the C stack has been, in bytes."""
        stack = bytes(self.uc.mem_read(STACK, STACK_BYTES))
        return STACK_BYTES - next((i for i, b in enumerate(stack) if b), STACK_BYTES)

    def now(self):
        """The firmware's 64-bit microseconds."""
        self.time += self.tick
        self._mix()
        return self.time

    def _do_mouse_motion(self, *_):             # the state of the firmware's sound
        return 3

    def _do_audio_voices(self, table, count, *_):
        self._mix()
        self.voices, self.mixed = (table, count), self.time
        return 0

    def _mix(self):
        """What the other processor does up to now, 128 frames at a time."""
        table, count = self.voices
        blocks = int((self.time - self.mixed) * 48 // 128000)
        if not count or not blocks:
            return
        self.mixed += blocks * 128000 / 48
        if not self.mixer:
            self.mixer = ctypes.PyDLL(str(build_pc.OUT / "mixer.dll")).mixer_run
        voices = (ctypes.c_char * (72 * count)).from_buffer_copy(self.uc.mem_read(table, 72 * count))
        begin = self.loaded.placement[narm_emu.narm_image.DATA]
        end = begin + self.image.size(narm_emu.narm_image.DATA)
        places = []
        for v in struct.iter_unpack("<5I3f8I2f", voices.raw):
            if v[8] != v[14] or v[11] == 1:
                size = 2 * v[2]
                places.append(((v[0] + size * (v[9] if v[8] != v[14] else v[12])) % 2 ** 32, (v[0] + size * v[1]) % 2 ** 32))
        low, high = (min(p[0] for p in places), max(p[1] for p in places)) if places else (begin, begin)
        if not begin <= low <= high <= end or high - low > 1 << 20:
            raise EmulationError(f"a voice plays {low:#x} to {high:#x}; the program's data is {begin:#x} to {end:#x}")
        out = np.zeros((128 * blocks, 2), "<f4")
        self.mixer(voices, count, bytes(self.uc.mem_read(low, high - low)), ctypes.c_uint32(low), ctypes.c_uint32(begin), ctypes.c_uint32(end), blocks, out.ctypes.data_as(ctypes.c_void_p))
        self.uc.mem_write(table, voices.raw)
        self.quiet = 0 if out.any() else self.quiet + blocks
        if self.quiet < 1000:                   # of a longer silence the start is enough
            self.played.append((self.time, out / 32768))

    def _contains(self, address, size):
        return any(start <= address and address + size <= start + n for start, n in self.writable)

    def _code_write(self, pointer, words):
        if self.api_minor < 26:
            return -1
        flash_end = self.loaded.placement[RODATA] + self.image.size(RODATA)
        if words != 3 or pointer & 3 or not (self._contains(pointer, 12) or self.text <= pointer <= flash_end - 12):
            return -2
        to, source, size = self._args(pointer, words)
        external = self.psram_base and self.psram_base <= to <= self.psram_end - size
        sram = self.code_base <= to <= self.code_end - size
        if (not (external or sram) or not 0 < size <= 2048 or (to | source | size) & 3 or
                not self._contains(source, size)):
            return -2
        if self.code_writes + 1 == self.refuse_write:
            return -5
        self.uc.mem_write(to, bytes(self.uc.mem_read(source, size)))
        self.uc.ctl_remove_cache(to, to + size)
        if self.count:
            self._blocks.clear()
        self.code_writes += 1
        self.code_bytes += size
        if external:
            self.psram_bytes += size
        else:
            self.sram_bytes += size
        return 0

    def _do_invoke(self, service, pointer, words):
        if service == 0x14:
            if self.uc.reg_read(UC_ARM_REG_R0) != narm_emu.CONTEXT:
                return -2
            return self._code_write(pointer, words)
        if service == 4:
            self.time += self._args(pointer, words)[0] * 1000
            self._mix()
            return 0
        if service == 9:
            return int(self.focused)
        if service == 12:
            self._show_banner()
            due = [t for t in sorted(self.happens) if t <= self.time]
            if not due:
                return 0
            event = self.happens.pop(due[0])
            if event == 3:
                self.closing = due[0]
            if event in (1, 2):
                self.focused = event == 1
                self.buttons_held = 0           # one held stays unseen until it is released
                self.keys_waiting, self.mouse_waiting = [], []
            if event == 1 and self.shown_by:
                self._ask(0x201)
            if event == 2:                      # another program draws, and loads its own pictures
                self.vram[:] = b"\x55" * len(self.vram)
            return event
        return super()._do_invoke(service, pointer, words)

    def _act(self):
        """The keyboard and the mouse, up to now."""
        windows = sum(kind == "window" for _, kind, _ in self.views)
        for when in sorted(t for t in self.actions if (t <= windows if t < 1000 else t <= self.time)):
            for action in self.actions.pop(when):
                if len(action) == 3:            # keyboard_runtime.cpp
                    key, way, c = action
                    (self.keys_held.discard if way == 2 else self.keys_held.add)(key)
                    if len(self.keys_waiting) < 32 and self.focused:
                        self.keys_waiting.append(struct.pack("<HBBIHH", key, way, 0, ord(c) if c and way != 2 else 0, 0, 0))
                    continue
                dx, dy, buttons, wheel = action             # mouse_input_state.h
                old, self.buttons_held = self.buttons_held, buttons
                kind = bool(dx or dy) | bool(buttons & ~old) << 1 | bool(old & ~buttons) << 2 | bool(wheel) << 3
                if not kind or not self.focused:
                    continue
                last = self.mouse_waiting[-1] if self.mouse_waiting else None
                if last and kind == last[0] == 1:
                    dx, dy = dx + last[3], dy + last[4]
                    self.mouse_waiting.pop()
                if len(self.mouse_waiting) == 32:
                    self.mouse_waiting, kind, dx, dy, wheel = [], 64, 0, 0, 0
                self.mouse_waiting.append((kind, 0, 0, dx, dy, wheel, buttons, old ^ buttons, 0))

    def _do_key_down(self, hid, *_):
        self._act()
        if hid != 0x29:
            return int(self.focused and hid in self.keys_held)
        if hid in self.keys_held and self.views and self.views[-1][1] == "window":
            return int(self.focused)
        self.escape = not self.escape
        return int(self.escape)

    def _do_mouse_state(self, out, *_):
        self._act()
        self.uc.mem_write(out, struct.pack("<iiII", 0, 0, self.buttons_held if self.focused else 0, self.has_mouse | 2 * self.focused))

    def _do_mouse_poll(self, out, *_):
        self._act()
        if not self.focused or not self.mouse_waiting:
            return 0
        self.uc.mem_write(out, struct.pack("<9i", *self.mouse_waiting.pop(0)))
        return 1

    def _do_audio_status(self, out, *_):        # the keyboard's poll_event
        self._act()
        if self.focused and self.keys_waiting:
            self.uc.mem_write(out, self.keys_waiting.pop(0))
            return 1
        if not self.focused or not self.typed or self.typed[0][0] > self.time:
            return 0
        c = self.typed.pop(0)[1]
        key = {"\n": 0x28, "\b": 0x2a, "\x04": 0x07}.get(c, 4)
        self.uc.mem_write(out, struct.pack("<HBBIHH", key, 1, 2 if c == "\x04" else 0, ord(c) if c >= " " else 0, 0, 0))
        return 1

    def _do_gpu(self, command, pointer, words):
        if not self.focused:
            return -4
        args = self._args(pointer, words)
        if self.shown_by:
            self.requests += 1
            due = [n for n in self.loses if n <= self.requests]
            if due and (self.loses[due[0]] != "forced" or command != 4):
                how = self.loses.pop(due[0])
                self.happens[self.time + 60_000 * (how == "away")] = 1
                if how == "forced":
                    self._ask(0x201)
                if how == "away":
                    self.focused = False
                    return -4
            return self._render(command, args)
        if command == 6:
            assert words == 1
        result = super()._do_gpu(command, pointer, words)
        self.commands.clear()
        self.heard.clear()
        if command == 3:
            self.uploaded += args[2]
        if command == 5:
            kind, _, target, _, _, x, y, w, h, base, wide, high, pitch, _ = args
            assert (kind, wide, high, pitch) == (1, w, h, 2 * w) and target == self.back and x + w <= 640 and y + h <= 480, args
            self.buffers[target, y:y + h, x:x + w] = np.frombuffer(self.vram, "<u2", w * h, base).reshape(h, w)
            self.rows += 1
        if command == 7:
            if len(self.presents) > 40:
                self.presents[-40] = (*self.presents[-40][:3], None)
            self.presents.append((self.time, self.uploaded, self.rows, self.buffers[args[0]].copy()))
            self.uploaded = self.rows = 0
        return result

    def _ask(self, command, data=b"", answer=True):
        """One request to tools/screen.cpp. Its result, and the bytes that came with it."""
        pipe = self.shown_by
        try:
            pipe.stdin.write(struct.pack("<2I", command, len(data)) + data)
            if not answer:
                return 0, b""
            pipe.stdin.flush()
            result, size = struct.unpack("<iI", pipe.stdout.read(8))
            return result, pipe.stdout.read(size)
        except (OSError, struct.error):
            raise EmulationError(pipe.stderr.read().decode("utf-8", "replace").strip()) from None

    def _draw_banner(self, target):
        """NanoGpu::draw_overlay: 64 x 16 yellow pixels at 500, 8, by way of a piece of memory that is put back."""
        at, size = 0x7FF000, 2048
        kept = b"".join(self._ask(8, struct.pack("<2I", at + i, 512))[1] for i in range(0, size, 512))
        for data in (b"\xe0\xff" * 1024, kept):
            for i in range(0, size, 512):
                self._ask(3, struct.pack("<I", at + i) + data[i:i + 512], answer=False)
            if data is not kept:
                self._ask(5, struct.pack("<14I", 1, 0, target, 0, 0, 500, 8, 64, 16, at, 64, 16, 128, 0))

    def _show_banner(self):
        """NanoGpu::overlay_present_idle and overlay_restore_idle, and the event after them."""
        if not self.banner or not self.shown_by or self.time < self.banner[0]:
            return
        back = self._ask(0x100)[0]
        if self.time < self.banner[1]:
            if not self.frame_open and not self.banner_flipped:
                self._ask(5, struct.pack("<14I", 0, 1 - back, back, 0, 0, 0, 0, 640, 480, 0, 0, 0, 0, 0))
                self._draw_banner(back)
                self._present(back, "banner")
                self.banner_flipped = True
            return
        if self.banner_flipped and not self.frame_open:
            self._present(back, "restored")
        self.banner_flipped, self.banner = False, None
        self.happens[self.time] = 5

    def _present(self, target, kind):
        self._ask(7, struct.pack("<2I", target, 0))
        path = Path(self.folder.name) / f"{len(self.views) + 1}.bmp"
        self.views.append((self.time, kind, screen.picture(self.folder.name, path.stem).astype(np.uint8)))
        path.unlink()
        old = len(self.views) - 1 - (self.keeps or len(self.views))
        if old >= 0 and old % 20:
            self.views[old] = (*self.views[old][:2], None)

    def _render(self, command, args):
        """What the firmware does with a command for the GPU (native_gpu_api_impl.h)."""
        wanted = {3: 3, 4: 1, 5: 14, 6: 1, 7: 2, 8: 3, 0x100: 0}
        if command == 0x106:
            self.gpu_works = True
            self.resets += 1
            self.time += 1_000_000              # while the GPU loads its configuration
            self.log_at_reset = self.log
            return self._ask(0x201, b"\1\0\0\0")[0]
        if command == 0x104:
            self.uc.mem_write(args[0], bytes(range(64)))
            return 0
        if command not in wanted:
            return -1
        if self.link and command in (3, 8):
            self.time += args[2 if command == 3 else 1] * 4 // 10
        self.passes += command == 4
        if command == 4 and self.passes in self.gpu_fails:
            self.gpu_works = False
            return self.gpu_fails[self.passes]
        if not self.gpu_works:
            return -5
        if len(args) != wanted[command] or command in (5, 7) and args[2 if command == 5 else 0] != self._ask(0x100)[0]:
            return -2
        if command == 3:
            address, source, size = args
            if not 1 <= size <= 956 or address % 4 or not 0x280000 <= address <= 0x800000 - size:
                raise EmulationError(f"bad upload: {size} bytes to {address:#x}")
            self.uploaded += size
            return self._ask(3, struct.pack("<I", address) + self.uc.mem_read(source, size), answer=False)[0]
        if command == 8:
            result, data = self._ask(8, struct.pack("<2I", *args[:2]))
            if self.red_blue and args[0] < 0x12C000:
                p = np.frombuffer(data, "<u2")
                data = (p >> 11 | p & 0x7E0 | (p & 31) << 11).astype("<u2").tobytes()
            self.uc.mem_write(args[2], data)
            return result
        if command == 0x100:
            self.frame_open = True
        if command == 7:
            if self.banner and self.time >= self.banner[0]:
                self._draw_banner(args[0])
            self.banner_flipped = self.frame_open = False
            self._present(args[0], "console" if self.lines == 30 else "window")
            self.lines = 0
            self.time += 16_667                 # it waits for the screen
            return 0
        result, _ = self._ask(command, struct.pack(f"<{len(args)}I", *args))
        if command == 5:
            self.lines += args[0] == 1 and args[7:9] == (640, 16)
        return result

    def windows(self):
        """The pictures of the program's own window."""
        return [picture for _, kind, picture in self.views if kind == "window"]

    def screen(self, present=-1):
        """The 30 lines shown, without the spaces at their ends."""
        picture = self.views[present][2].max(axis=2) if self.shown_by else self.presents[present][3]
        return ["".join(c for c, _ in line).rstrip() for line in self._cells(picture)]

    def color(self, column, row, present=-1):
        return self._cells(self.presents[present][3])[row][column][1]

    @staticmethod
    def _cells(picture):
        text = (ROOT / "src/board/font.h").read_text("utf-8")
        letters = {bytes(int(b, 16) for b in g.split(",")): chr(32 + i) for i, g in enumerate(re.findall(r"^    \{([^}]*)\}", text, re.M))}
        assert len(letters) == 95
        out = []
        for y in range(0, 480, 16):
            line = []
            for x in range(0, 640, 8):
                cell = picture[y:y + 16, x:x + 8]
                line.append((letters.get(np.packbits(cell != 0, axis=1).tobytes(), "\ufffd"), int(cell.max())))
            out.append(line)
        return out

    def nanos(self, microseconds):
        """What plat_nanos answers at this time."""
        self.time = microseconds
        low, _ = self.call("plat_nanos")
        return (low & 0xFFFFFFFF) | self.uc.reg_read(UC_ARM_REG_R1) << 32

    def _place(self, path):
        """The spelling the card has for a path: upper and lower case are the same."""
        path = "/" + "/".join(part for part in path.split("/") if part)
        small = path.lower()
        for known in (*self.files, *self.made, *self.folders):
            if known.lower() == small:
                return known
        head, _, tail = path.rpartition("/")
        return (self._place(head) if head else "") + "/" + tail

    def _content(self, path):
        """The bytes of a file, or a file of the PC, or None."""
        if path in self.files:
            return self.files[path]
        if path.startswith(LIBRARY):
            self.library_calls += 1
            name = path[len(LIBRARY):]
            real = (build_pc.JDK / "lib" if name in ("tools.jar", "ct.sym") else library.LIB) / name
            return real if self.library and real.is_file() else None
        for folder, real in self.folders.items():
            if path.startswith(folder + "/") and (real / path[len(folder) + 1:]).is_file():
                return real / path[len(folder) + 1:]
        return None

    def _entries(self, path):
        """The names in a folder, or None if it is none."""
        start = path.rstrip("/") + "/"
        names = {p[len(start):].split("/")[0]: 0 for p in (*self.files, *self.made, *self.folders) if p.startswith(start) and len(p) > len(start)}
        for folder, real in self.folders.items():
            inside = real / (start[len(folder) + 1:]) if start.startswith(folder + "/") else None
            if inside and inside.is_dir():
                return list({**names, **{p.name: 0 for p in inside.iterdir()}})
        return list(names) if names or path == "/" or path in self.made else None

    def _do_file(self, command, pointer, words):
        result = self._file(command, pointer, words)
        if command == WRITE:
            self.path_writes += 1
            other = self.away.pop(("write", self.path_writes), None)
            if other is not None:               # another card, with the same files but this swap file
                self.mounted, self.files[SWAP] = False, bytearray(other)
                self.saved.pop(SWAP, None)
                self.exchanged = {p: bytes(d) for p, d in self.files.items() if isinstance(d, bytearray)}
        return result

    def _file(self, command, pointer, words):
        args = self._args(pointer, words)
        self.file_calls += 1
        closing = min([self.closing or 1e18, *(t for t, e in self.happens.items() if e == 3)])
        if self.time > closing + 250_000:       # F4: the firmware ends the program itself
            self.status = "killed"
            self.uc.emu_stop()
            return 0
        if self.card_out is not None and self.time >= self.card_out:
            if command > OPEN:              # these do not look for the card
                self.mounted = False
                return self._do_handle(command, args)
            self.time += 4_250_000
            return 0 if command in (CREATE, REMOVE, RENAME, MKDIR, RMDIR) else NO_CARD
        if command >= OPEN:
            assert self.api_minor >= 23, "this firmware keeps no files open"
            if command != OPEN:
                return self._do_handle(command, args)
        self._mount()
        path = self._cstr(args[0])
        if command == OPEN:
            return self._open(self._place(path), *args[1:])
        assert 0 < len(path.encode()) < 256 and args[{SIZE: 1, RENAME: 2, ENTRY: 6}.get(command, -1)] == 1, (command, path)
        path = self._place(path)
        parent = path.rpartition("/")[0] or "/"
        if command in (CREATE, REMOVE, RENAME, WRITE) and self._users(path):
            self.refused.append((command, path))
            return NO_OPEN if command == WRITE else 0
        if command == CREATE:
            if path == SWAP and self.no_swap_file or self._entries(path) is not None or self._entries(parent) is None or set(path) & set('"*:<>?|'):
                return 0
            self.files[path] = bytearray()
            return 1
        if command == REMOVE:
            gone = self.files.pop(path, None)
            self.sizes.pop(path, None)
            if self.full is not None and path not in (SWAP, LOG):
                self.full += len(gone or b"")
            return int(gone is not None)
        if command == MKDIR:                    # with the folders above it
            if self._content(path) is not None or self._entries(path) is not None:
                return 0
            while path and self._entries(path) is None:
                self.made.add(path)
                path = path.rpartition("/")[0]
            return 1
        if command == RMDIR:
            if self._entries(path) != [] or path not in self.made:
                return 0
            self.made.remove(path)
            return 1
        if command == RENAME:
            to = self._cstr(args[1])
            to = self._place(to.rpartition("/")[0] or "/").rstrip("/") + "/" + to.rpartition("/")[2]
            if self._content(self._place(to)) is not None or self._entries(self._place(to)) is not None or self._entries(to.rpartition("/")[0] or "/") is None:
                return 0
            if path in self.files:
                self.files[to] = self.files.pop(path)
                return 1
            if path not in self.made or (to + "/").startswith(path + "/"):
                return 0
            self.files = {to + p[len(path):] if p.startswith(path + "/") else p: d for p, d in self.files.items()}
            self.made = {to + p[len(path):] if (p + "/").startswith(path + "/") else p for p in self.made}
            return 1
        if command == ENTRY:
            names = self._entries(path) or []
            if args[1] >= len(names):
                return 0
            name = names[args[1]].encode()[:args[3] - 1]
            self.uc.mem_write(args[2], name + b"\0")
            self.uc.mem_write(args[4], struct.pack("<I", len(name)))
            self.uc.mem_write(args[5], struct.pack("<I", int(self._entries(path.rstrip("/") + "/" + names[args[1]]) is not None)))
            return 1 if len(name) == len(names[args[1]].encode()) else 2
        content = self._content(path)
        folder = content is None and self._entries(path) is not None
        if command == SIZE:
            if content is None and not folder:
                return NOT_FOUND
            size = 32768 * self.exfat if folder else self._size(path)
            self.uc.mem_write(args[2], struct.pack("<I", size))
            return 0
        _, memory, at, count, _ = args
        if command == READ:
            if folder:                          # its entries, as they are on the card
                content = (b"\0" if not self._entries(path) else b"\x85\3") * 32768 if self.exfat else b".          \x10" + bytes(500)
            if content is None:
                return NOT_FOUND
            self.reads += path == SWAP and at >= SWAP_START
            self.path_reads[path] = self.path_reads.get(path, 0) + 1
            if isinstance(content, Path):
                with content.open("rb") as file:
                    file.seek(at)
                    data = file.read(count)
            else:
                if at > len(content):
                    return NO_SEEK
                data = bytes(content[at:at + count])
            self.uc.mem_write(memory, data)
            return len(data)
        if command == WRITE:
            if folder or content is None and self._entries(parent) is None:
                return NO_OPEN
            if path == SWAP and at >= SWAP_START:
                self.writes += 1
                if self.fail and self.writes >= self.fail[0]:
                    return self.fail[1]
            if at > (content.stat().st_size if isinstance(content, Path) else len(content or b"")):         # as the card's file system does
                return NO_SEEK
            if isinstance(content, Path):
                raise AssertionError(f"writes to {path}, a file of the PC")
            content = self.files.setdefault(path, bytearray())
            if path == LOG:
                self.log_writes += 1
                if self.lose_log and self.log_writes == self.lose_log[0]:
                    count = max(self.lose_log[1], 0)
                    content[at:at + count] = self.uc.mem_read(memory, count)
                    return self.lose_log[1]
            grows = max(0, at + count - len(content))
            if self.full_after[0] is not None and len(self.windows()) >= self.full_after[0]:
                self.full, self.full_after = self.full_after[1], (None, None)
            if self.full is not None and path not in (SWAP, LOG):
                if grows > self.full:
                    return 0
                self.full -= grows
            content[at:at + count] = self.uc.mem_read(memory, count)
            if path == SWAP:
                self.swap_most = max(self.swap_most, len(content))
            return count
        raise AssertionError(f"file command {command}")

    # ---- files that stay open: OPEN_FILE_DESIGN.md and file_io_handles.cpp ----

    def _mount(self):
        """Each call with a path looks for the card. If it was away, no old handle is valid any more."""
        if self.mounted:
            return
        self.mounted = True
        self.mount += 1
        for path, (written, size) in self.saved.items():    # what no SYNC has told the card is lost
            if path in self.files:
                del self.files[path][written:]
                self.sizes[path] = size

    def _users(self, path):
        return [h for h in self.handles.values() if h[0] == path and h[2] == self.mount]

    def _size(self, path):
        content = self._content(path)
        return content.stat().st_size if isinstance(content, Path) else max(len(content), self.sizes.get(path, 0))

    def _open(self, path, flags, reserve):
        write, create, empty = bool(flags & 2), bool(flags & 4), bool(flags & 8)
        if not flags & 3 or flags > 15 or not write and flags & 12 or reserve and not (create and empty):
            return BAD
        users, content = self._users(path), self._content(path)
        if len(self.handles) == 4 or [u for u in users if write or u[1]]:
            return NO_OPEN
        if self._entries(path) is not None or path == SWAP and self.no_swap_file and create:
            return NO_OPEN
        if content is None:
            if not create:
                return NOT_FOUND
            self.files[path] = bytearray()
        if write:
            assert path in self.files, f"{path} is a file of the PC"
            if empty:
                self.files[path] = bytearray()
                self.sizes.pop(path, None)
                self.saved[path] = 0, 0
            if reserve > self.space:
                return NO_PIECE
            if reserve:
                self.sizes[path] = reserve
                if path == SWAP:
                    self.reserved = reserve
        self.handle_uses += 1
        handle = self.handle_uses * 8 + len(self.handles)
        self.handles[handle] = [path, write, self.mount]
        self.open_most = max(self.open_most, len(self.handles))
        return handle

    def _do_handle(self, command, args):
        self.handle_calls += 1
        what = self.away.pop(self.handle_calls, None)
        if command == SYNC and what is None:
            self.syncs += 1
            what = self.away.pop(("sync", self.syncs), None)
        if what is not None:
            self.mounted = False
            if isinstance(what, bytes):
                self.files[SWAP] = bytearray(what)
                self.saved.pop(SWAP, None)
            if what != "pulled":
                self._mount()
        if args[0] not in self.handles:
            return BAD
        path, write, mount = self.handles[args[0]]
        if not self.mounted:
            return FAILED
        if mount != self.mount:
            if command == CLOSE:
                del self.handles[args[0]]
            return NO_CARD
        content = self._content(path)
        if command in (SYNC, CLOSE):
            if write:
                self.saved[path] = len(content), self.sizes.get(path, 0)
            if command == CLOSE:
                del self.handles[args[0]]
            return 0
        _, memory, at, count = args
        size = self._size(path)
        if at > size:
            return NO_SEEK
        if command == HANDLE_READ:
            self.reads += path == SWAP and at >= SWAP_START
            if isinstance(content, Path):
                with content.open("rb") as file:
                    file.seek(at)
                    data = file.read(count)
            else:
                data = bytes(content[at:at + count])
                data += (b"\0" if self.exfat else b"\xa5") * (min(count, size - at) - len(data))      # reserved and never written
            self.uc.mem_write(memory, data)
            return len(data)
        if not write:
            return BAD
        if path == SWAP and at >= SWAP_START:
            self.writes += 1
            if self.fail and self.writes >= self.fail[0]:
                if self.fail[1] == NO_CARD:
                    self.card_out, self.mounted = self.time, False
                return FAILED
        if at > len(content):
            self.gaps += at - len(content)
            content.extend((b"\0" if self.exfat else b"\xa5") * (at - len(content)))
        content[at:at + count] = self.uc.mem_read(memory, count)
        if path == SWAP:
            self.swap_most = max(self.swap_most, len(content))
        return count


def jar(classes):
    """A stored jar from {name: bytes}."""
    import io
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as z:
        for name, data in sorted(classes.items()):
            z.writestr(zipfile.ZipInfo(name), data)
    return out.getvalue()
