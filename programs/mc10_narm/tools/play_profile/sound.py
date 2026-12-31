"""The board's sound for the emulated game: the firmware's mixer over the
program's voices, 128 frames at a time, as the virtual clock moves.

g.sound.heard lists (seconds, pool name, left, right, pitch) of every start.
MC10_WAV=file.wav writes what the speakers get. MC10_SILENT=1 turns it off.
"""
import array, ctypes, os, re, shutil, struct, subprocess, tempfile, wave, zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
VOICE = 72


def load():
    source, mixer = HERE / 'sound_mixer.cpp', HERE.parents[3] / 'audio_mixer.h'
    out = Path(tempfile.gettempdir()) / f'mc10_mixer_{zlib.crc32(source.read_bytes() + mixer.read_bytes()):08x}.dll'
    if not out.exists():
        gcc = next((c for c in (r'C:\msys64\ucrt64\bin\g++.exe', r'C:\msys64\mingw64\bin\g++.exe') if Path(c).exists()), None) or shutil.which('g++')
        if not gcc: print('no g++: silent'); return None
        made = out.with_name(f'{out.stem}_{os.getpid()}.dll')
        env = dict(os.environ, PATH=str(Path(gcc).parent) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([gcc, '-O2', '-shared', '-static', '-o', str(made), str(source)], env=env, capture_output=True, text=True)
        if r.returncode: print('silent:', r.stderr); return None
        try: made.replace(out)
        except OSError: pass
    return ctypes.CDLL(str(out))


class Sound:
    def __init__(s, game):
        s.g, s.dll, s.table, s.count, s.blocks = game, load(), 0, 0, 0
        s.heard, s.pcm = [], array.array('h')
        s.wav = os.environ.get('MC10_WAV')
        text = (HERE.parents[1] / 'src/mc10_sound_table.tc').read_text()
        s.names = [m.lower() for m in re.findall(r'#define MC_SND_(\w+) \d+', text)]
        bank = (HERE.parents[1] / 'MC10/sounds.mc10').read_bytes(); s.pool = {}
        for i, name in enumerate(s.names):
            first, count = struct.unpack_from('<II', bank, 16 + 8 * i)
            for k in range(count): s.pool[first + k] = name, struct.unpack_from('<I', bank, 16 + 8 * len(s.names) + 16 * (first + k) + 8)[0]

    def register(s, table, count):
        s.table, s.count = table, count; s.blocks = int(s.g.now_us() * 48 / 128000); return 0

    def advance(s):
        g = s.g; due = int(g.now_us() * 48 / 128000) - s.blocks
        if due <= 0 or not s.table: return
        s.blocks += due
        raw = bytearray(g.uc.mem_read(s.table, s.count * VOICE)); base = g.arena; memory = None
        for v in range(s.count):
            samples, frames, channels, _, _, rate, left, right, start, _, stop, state, _, _, seen, seen_stop = struct.unpack_from('<5I3f8I', raw, v * VOICE)
            if state != 1 and start == seen and stop == seen_stop: continue
            if memory is None: memory = s.__dict__.setdefault('memory', ctypes.create_string_buffer(0x1000000))
            if start != seen or state == 1:
                n = frames * channels * 2; assert base <= samples and samples + n <= base + 0x1000000, (v, hex(samples), n)
                ctypes.memmove(ctypes.addressof(memory) + samples - base, bytes(g.uc.mem_read(samples, n)), n)
            if start != seen:
                if v == s.count - 1: name, hz = 'music', 22050
                else: name, hz = s.pool[struct.unpack('<i', bytes(g.uc.mem_read(g.gaddr('mc_sound_state') + v * 72, 4)))[0]]
                s.heard.append((g.now_us() / 1e6, name, left, right, rate * 48000 / hz))
        if memory is None:
            if s.wav: s.pcm.extend([0] * (due * 256))
            return
        done = 0
        while done < due:  # a long stall in pieces
            n = min(due - done, 256); out = (ctypes.c_float * (n * 256))(); table = (ctypes.c_char * len(raw)).from_buffer(raw)
            s.dll.sound_mix(table, s.count, memory, base, 0x1000000, n, out); done += n
            if s.wav: s.pcm.extend(max(-32768, min(32767, int(x))) for x in out)
        for v in range(s.count):
            if struct.unpack_from('<I', raw, v * VOICE + 44)[0] == 3: raise AssertionError(('voice rejected', v))
        g.uc.mem_write(s.table, bytes(raw))

    def save(s):
        if not s.wav: return
        with wave.open(s.wav, 'wb') as w: w.setparams((2, 2, 48000, 0, 'NONE', '')); w.writeframes(s.pcm.tobytes())
