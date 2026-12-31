"""Minecraft 1.0's sounds and music for the board, from your own install.

    python tools/mc10_sound_pack.py            the sound effects, built into the program
    python tools/mc10_sound_pack.py --music    also the music and the records, for the card

Sounds: MC10/sounds.mc10, one side, 4 bits a sample (IMA ADPCM), 22,050 Hz, or
11,025 Hz when a sound has nothing above 5 kHz. src/mc10_sound.tc unpacks them
into 16-bit buffers, so the firmware plays them as it always has.

    "MCS1", id, pools, sounds
    pool:   first sound, count                       (SoundPool: "step.grass" = grass1..4)
    sound:  first byte, samples, rate, step index
    then the sounds' bytes, low half first

src/mc10_sound_table.tc holds the pool numbers, the same id, and the step sound
of every block, read from the game's own classes. It holds no game data.

Music: MC10/music/NAME.adp and MC10/records/NAME.adp, both sides at 22,050 Hz:
the 1,024-byte blocks of an IMA ADPCM WAV file, the layout HL1 uses. Needs ffmpeg.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse, os, struct, subprocess, sys, tempfile, zlib
import numpy as np

HERE = Path(__file__).resolve().parents[1]
HOME = Path(os.environ.get('APPDATA', '')) / '.minecraft'
BANK, TABLE = HERE / 'MC10/sounds.mc10', HERE / 'src/mc10_sound_table.tc'
# Only what the port can play. A feature brings its own sounds with it.
POOLS = ('step.stone step.wood step.gravel step.grass step.cloth step.sand random.glass random.click random.pop '
         'random.break random.eat random.drink random.burp random.fizz random.splash random.door_open random.door_close '
         'random.chestopen random.chestclosed damage.fallbig damage.fallsmall damage.hurtflesh liquid.water fire.fire '
         'portal.portal ambient.cave.cave note.harp note.bd note.snare note.hat note.bassattack '
         'fire.ignite random.fuse random.explode ambient.weather.rain ambient.weather.thunder random.bow random.bowhit '
         'mob.pig mob.pigdeath mob.cow mob.cowhurt mob.sheep mob.chicken mob.chickenhurt mob.chickenplop '
         'mob.zombie mob.zombiehurt mob.zombiedeath mob.creeper mob.creeperdeath '
         'mob.skeleton mob.skeletonhurt mob.spider mob.spiderdeath').split()
MUSIC = 'calm1 calm2 calm3 hal1 hal2 hal3 hal4 nuance1 nuance2 piano1 piano2 piano3'.split()
RECORDS = '13 cat blocks chirp far mall mellohi stal strad ward 11'.split()  # items 2256..2266
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
         130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166,
         1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845,
         8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
MOVES = [-1, -1, -1, -1, 2, 4, 6, 8]


def ffmpeg(source, *args):
    return subprocess.run(['ffmpeg', '-v', 'error', '-i', str(source), '-map', '0:a:0', *args, '-'],
                          stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, check=True).stdout


def decode(path, rate):
    return np.frombuffer(ffmpeg(path, '-ac', '1', '-ar', str(rate), '-f', 's16le'), '<i2')


def pick_rate(path):
    x = decode(path, 22050).astype(float)
    power = np.abs(np.fft.rfft(x)) ** 2
    high = np.fft.rfftfreq(len(x), 1 / 22050) > 5000
    return 11025 if power[high].sum() < power.sum() * 1e-4 else 22050


def pack(samples):
    values = samples.astype(int).tolist()
    if len(values) & 1: values.append(0)
    jump = sum(abs(a - b) for a, b in zip([0] + values, values[:16])) / 16
    first = index = min(range(89), key=lambda i: abs(STEPS[i] - jump))
    value, codes = 0, []
    for target in values:
        step, rest, code = STEPS[index], target - value, 0
        if rest < 0: code, rest = 8, -rest
        change = step >> 3
        if rest >= step: code |= 4; rest -= step; change += step
        if rest >= step >> 1: code |= 2; rest -= step >> 1; change += step >> 1
        if rest >= step >> 2: code |= 1; change += step >> 2
        value = max(-32768, min(32767, value - change if code & 8 else value + change))
        index = max(0, min(88, index + MOVES[code & 7]))
        codes.append(code)
    codes = np.array(codes, 'u1')
    return (codes[::2] | codes[1::2] << 4).tobytes(), first, len(values)


def unpack(data, index, count):
    value, out = 0, np.empty(count)
    for i in range(count):
        code, step = data[i >> 1] >> (i & 1) * 4 & 15, STEPS[index]
        change = (step >> 3) + (step if code & 4 else 0) + (step >> 1 if code & 2 else 0) + (step >> 2 if code & 1 else 0)
        value = max(-32768, min(32767, value - change if code & 8 else value + change))
        index = max(0, min(88, index + MOVES[code & 7]))
        out[i] = value
    return out


def pools(resources):
    """SoundPool.addSound over sound/ and newsound/: digits at the end dropped, / becomes a dot."""
    found = {}
    for path in sorted((resources / 'newsound').rglob('*.ogg'), key=lambda p: (len(p.name), p.name)):
        name = path.relative_to(resources / 'newsound').as_posix()
        name = name[:name.index('.')].rstrip('0123456789').replace('/', '.')
        found.setdefault(name, []).append(path)
    return found


def build_bank(resources):
    found = pools(resources)
    missing = [p for p in POOLS if p not in found]
    if missing: raise SystemExit(f'not in {resources}: {missing}')
    paths = [p for name in POOLS for p in found[name]]

    def one(path):
        rate = pick_rate(path)
        samples = decode(path, rate)
        data, index, count = pack(samples)
        return data, index, count, rate, samples
    with ThreadPoolExecutor(8) as pool: sounds = list(pool.map(one, paths))
    head = 16 + 8 * len(POOLS) + 16 * len(paths)
    table, body, first = b'', b'', 0
    for name in POOLS:
        table += struct.pack('<II', first, len(found[name]))
        first += len(found[name])
    for data, index, count, rate, _ in sounds:
        table += struct.pack('<IIII', head + len(body), count, rate, index)
        body += data
    ident = zlib.crc32(table + body)
    return struct.pack('<4sIII', b'MCS1', ident, len(POOLS), len(paths)) + table + body, ident, paths, sounds


DUMPER = r'''
import net.minecraft.src.*;
public class StepDump{
 public static void main(String[] a)throws Exception{
  for(int i=0;i<256;i++){Block b=Block.blocksList[i];if(b==null)continue;StepSound s=b.stepSound;
   System.out.println("S "+i+" "+s.stepSoundDir2()+" "+s.stepSoundDir()+" "+s.getVolume()+" "+s.getPitch()+" "+(b.blockMaterial.getIsLiquid()?1:0));}
 }}
'''


def block_steps(minecraft):
    bins = minecraft / 'minecraft/bin'
    with tempfile.TemporaryDirectory(prefix='mc10-steps-', ignore_cleanup_errors=True) as work:
        (Path(work) / 'StepDump.java').write_text(DUMPER)
        # In the game's own package folder: stepSound may not be public.
        subprocess.run(['javac', '-cp', str(bins), '-d', work, str(Path(work) / 'StepDump.java')], check=True)
        text = subprocess.run(['java', '-cp', os.pathsep.join([str(bins), work, str(minecraft / '1.0.jar')]), 'StepDump'],
                              check=True, capture_output=True, text=True).stdout
    out = [0] * 256
    for line in text.splitlines():
        if not line.startswith('S '): continue
        _, block, step, broken, volume, pitch, liquid = line.split()
        assert float(volume) == 1 and float(pitch) in (1, 1.5), line
        out[int(block)] = POOLS.index(step) | POOLS.index(broken) << 3 | (float(pitch) == 1.5) << 6 | int(liquid) << 7
    return out


def render(ident, steps):
    lines = ['/* Generated by tools/mc10_sound_pack.py. Do not edit. */', f'#define MC_SOUND_BANK_ID 0x{ident:08x}u',
             f'#define MC_SOUND_POOLS {len(POOLS)}']
    lines += [f'#define MC_SND_{name.upper().replace(".", "_")} {i}' for i, name in enumerate(POOLS)]
    lines += ['/* Block.stepSound: bits 0-2 the pool of a step, 3-5 of its breaking, 6 pitch 1.5, 7 a liquid. */',
              'const unsigned char mc_sound_steps[256]={']
    lines += [','.join(str(v) for v in steps[i:i + 16]) + (',' if i < 240 else '') for i in range(0, 256, 16)]
    return '\n'.join(lines + ['};', ''])


def descramble(path):
    """CodecMus: a record is an Ogg file under a key that starts from the file's name."""
    key = 0
    for c in path.name: key = key * 31 + ord(c) & 0xffffffff
    out = bytearray(path.read_bytes())
    for i, c in enumerate(out):
        plain = (c ^ key >> 8) & 255
        out[i] = plain
        key = key * 498729871 + 85731 * (plain - 256 if plain > 127 else plain) & 0xffffffff
    return bytes(out)


def adpcm(path):
    data = ffmpeg(path, '-ar', '22050', '-ac', '2', '-c:a', 'adpcm_ima_wav', '-block_size', '1024', '-f', 'wav')
    at = 12
    while data[at:at + 4] != b'data':
        kind, size = struct.unpack_from('<4sI', data, at)
        if kind == b'fmt ': assert struct.unpack_from('<H', data, at + 10)[0] == 2 and struct.unpack_from('<H', data, at + 20)[0] == 1024
        at += 8 + size + size % 2
    body = data[at + 8:]  # written to a pipe, so the size is not filled in
    return body[:len(body) // 1024 * 1024]


def music(resources, out):
    def one(job):
        folder, name = job
        if folder == 'music':
            source = next(p for d in ('music', 'newmusic') if (p := resources / d / f'{name}.ogg').is_file())
            data = adpcm(source)
        else:
            with tempfile.TemporaryDirectory(prefix='mc10-record-') as work:
                plain = Path(work) / 'record.ogg'
                plain.write_bytes(descramble(resources / 'streaming' / f'{name}.mus'))
                data = adpcm(plain)
        (out / folder).mkdir(parents=True, exist_ok=True)
        (out / folder / f'{name}.adp').write_bytes(data)
        return f'{folder}/{name}.adp {len(data):,} bytes, {len(data) / 1024 * 1017 / 22050:.0f} s'
    with ThreadPoolExecutor(6) as pool:
        for line in pool.map(one, [('music', m) for m in MUSIC] + [('records', r) for r in RECORDS]): print(line)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--home', type=Path, default=HOME, help='the .minecraft folder')
    ap.add_argument('--music', action='store_true')
    ap.add_argument('--check', action='store_true', help='fail if the bank or the table differs')
    a = ap.parse_args()
    bank, ident, paths, sounds = build_bank(a.home / 'resources')
    table = render(ident, block_steps(a.home / 'versions/1.0'))
    if a.check:
        if TABLE.read_text() != table or BANK.read_bytes() != bank: raise SystemExit('the sound bank or its table is out of date')
        print('PASS sound bank'); return
    BANK.write_bytes(bank)
    TABLE.write_text(table, newline='\n')
    for path, (data, index, count, rate, samples) in zip(paths, sounds):
        back = unpack(data, index, count)[:len(samples)]
        noise = np.mean((back - samples) ** 2)
        print(f'{path.stem:12} {rate:6} Hz {count / rate:5.2f} s {len(data):7,} bytes, '
              f'{10 * np.log10(np.mean(samples.astype(float) ** 2) / max(noise, 1e-9)):.0f} dB over its noise')
    print(f'{BANK.name}: {len(bank):,} bytes, {len(paths)} sounds, {sum(s[2] / s[3] for s in sounds):.0f} s')
    if a.music: music(a.home / 'resources', HERE / 'MC10')


if __name__ == '__main__': main()
