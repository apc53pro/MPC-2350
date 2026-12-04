"""Generate DRIVE LAB's sound bank (car_sim.snd) and preview WAVs.

The bank holds 16-bit mono PCM at 20 kHz:

  * engine loops at rpm points from idle to beyond the redline, on and off
    throttle, each a whole number of engine cycles (the rpm is nudged so one
    cycle is a whole number of samples) so it loops without a seam;
  * effect loops: tyre squeal, scrape, road rumble, wind, starter motor;
  * one-shots: a gear-shift clunk and three impacts.

Every loop is built over its whole length and filtered circularly (in the
frequency domain), so its end runs straight into its start.

Bank layout (little-endian):
  header, 32 bytes: "CSND", u32 version 1, u32 rate 20000, u32 sound count,
      u32 table offset, u32 PCM offset, 8 reserved bytes;
  table, 32 bytes per sound: u32 id, u32 kind, f32 rpm, u32 first frame
      (from the PCM start), u32 frames, u32 loop start, u32 loop end
      (0: a one-shot), u32 reserved;
  PCM.
Kinds: 0 engine on throttle, 1 engine off throttle, 2 effect loop, 3 one-shot.
Effect ids: 1 squeal, 2 scrape, 3 road, 4 wind, 5 shift, 6 impact light,
7 impact medium, 8 impact heavy, 9 starter. Engine sounds: id 0x100 + index.

The engine is a parameter set (ENGINES); another engine type is another
entry, chosen with --engine.

Recordings replace generated effect loops: a file named after the sound in
programs/car_sim/sounds/ (squeal.wav, squeal.mp3, squeal.m4a... for squeal;
also scrape, road, wind, starter) is decoded with ffmpeg, and its steadiest loud
stretch is cut into a seamless loop.

  python make_car_sounds.py [--engine inline4] [--out ../../car_sim.snd]
                            [--previews DIR]
"""
import argparse
import shutil
import struct
import subprocess
import wave
from pathlib import Path

import numpy as np

RATE = 20000
KIND_ENGINE_ON, KIND_ENGINE_OFF, KIND_LOOP, KIND_ONESHOT = 0, 1, 2, 3
SQUEAL, SCRAPE, ROAD, WIND, SHIFT, IMPACT_LIGHT, IMPACT_MEDIUM, IMPACT_HEAVY, STARTER = range(1, 10)
HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parent.parent / "car_sim.snd"     # beside programs/car_sim.narm

ENGINES = {
    "inline4": {
        "cylinders": 4,
        "firing": [0.0, 180.0, 360.0, 540.0],    # crank degrees of each cylinder's firing
        "spread": [1.00, 0.93, 1.06, 0.97],      # per-cylinder pulse strength
        "rpm_points": [900, 1850, 2800, 3750, 4700, 5650, 6600, 7550],
        "loop_seconds": 0.5,
        # Exhaust: resonances (Hz, Q, gain), then a low-pass corner (Hz).
        "formants": [(140.0, 1.8, 1.0), (520.0, 2.5, 0.55), (1500.0, 3.0, 0.25)],
        "lowpass": 3800.0,
        # Body: broad low-frequency pressure pulsation (corner Hz, gain); it
        # carries the firing fundamental at idle, below the first formant.
        "body": (110.0, 1.2),
        # Pulse width (ms) and strength, on and off throttle.
        "pulse_ms": {"on": 0.55, "off": 0.9},
        "pulse_gain": {"on": 1.0, "off": 0.22},
        "roughness": {"on": 0.10, "off": 0.30},  # per-cycle pulse variation
        "intake": {"on": 0.10, "off": 0.03},     # intake noise, relative
        "drive": {"on": 1.8, "off": 1.2},        # saturation drive
        "seed": 4,
    },
}


# ---- Circular helpers --------------------------------------------------------------------

def circular_filter(x, response):
    """Filters x circularly with the frequency response response(f) (Hz)."""
    spectrum = np.fft.rfft(x)
    freqs = np.fft.rfftfreq(len(x), 1.0 / RATE)
    return np.fft.irfft(spectrum * response(freqs), len(x))


def resonance(f, centre, q, gain):
    """Magnitude of a band-pass resonance at centre with quality q."""
    ratio = f / centre
    return gain / np.sqrt(1.0 + (q * (ratio - 1.0 / np.maximum(ratio, 1e-6))) ** 2)


def band(f, low, high, order=2):
    """A smooth band-pass from low to high (Hz)."""
    hp = 1.0 / np.sqrt(1.0 + (low / np.maximum(f, 1e-6)) ** (2 * order))
    lp = 1.0 / np.sqrt(1.0 + (f / high) ** (2 * order))
    return hp * lp


def periodic_noise(n, rng, response):
    return circular_filter(rng.standard_normal(n), response)


def whole_cycles(freq, n):
    """freq moved to the nearest frequency with a whole number of cycles in n samples."""
    return max(1, round(freq * n / RATE)) * RATE / n


# ---- Engine ------------------------------------------------------------------------------

def engine_loop(params, rpm, mode):
    """One engine loop near rpm ('on' or 'off' throttle). Returns (pcm float, real rpm)."""
    period = max(8, round(RATE * 120.0 / rpm))          # samples per 720-degree cycle
    real_rpm = RATE * 120.0 / period
    cycles = max(2, round(params["loop_seconds"] * real_rpm / 120.0))
    n = period * cycles
    rng = np.random.default_rng(params["seed"] * 1000 + int(rpm) * 2 + (mode == "off"))
    width = params["pulse_ms"][mode] * 1e-3 * RATE
    t = np.arange(n)
    excitation = np.zeros(n)
    for c in range(cycles):
        for cyl, angle in enumerate(params["firing"]):
            start = c * period + angle / 720.0 * period
            strength = params["spread"][cyl] * (1.0 + params["roughness"][mode] * rng.standard_normal())
            # Blowdown pulse: fast rise, exponential fall; wrapped circularly.
            d = (t - start) % n
            excitation += strength * (d / width) * np.exp(1.0 - d / width) * (d < 12 * width)
    excitation *= params["pulse_gain"][mode]
    # Exhaust resonances and roll-off.
    def exhaust(f):
        r = sum(resonance(f, c, q, g) for c, q, g in params["formants"])
        corner, gain = params["body"]
        r = r + gain / (1.0 + (f / corner) ** 2)
        return r / np.sqrt(1.0 + (f / params["lowpass"]) ** 4) * (f > 20.0)
    sound = circular_filter(excitation, exhaust)
    # Intake: band noise, louder with rpm, pulsing with the firing.
    envelope = 1.0 + 0.6 * np.cos(2 * np.pi * t * 2 / period * 2)
    intake = periodic_noise(n, rng, lambda f: band(f, 900.0, 3200.0))
    intake *= envelope * params["intake"][mode] * (real_rpm / 4000.0)
    sound = sound / (np.abs(sound).max() + 1e-9) + intake
    # Saturation, then loudness rising with rpm (and much louder on throttle).
    drive = params["drive"][mode]
    sound = np.tanh(drive * sound) / np.tanh(drive)
    loud = (0.35 + 0.65 * (real_rpm / 7550.0) ** 0.8) * (1.0 if mode == "on" else 0.45)
    return sound * loud, real_rpm


# ---- Effects -----------------------------------------------------------------------------

# The squeal's partials: frequency ratio to the base, level, and the
# narrow-band roughness around each (relative to the partial).
SQUEAL_BASE = 1000.0
SQUEAL_PARTIALS = ((1.0, 1.0), (1.47, 0.35), (2.13, 0.22), (2.86, 0.10))
SQUEAL_ROUGH = 0.18
SQUEAL_ROUGH_HZ = 6.0     # its half-width: slow, not buzzy
SQUEAL_WANDER = 0.004      # slow pitch drift, +- fraction
SQUEAL_HISS = 0.10


def squeal(rng, seconds=1.2):
    """Tyre squeal. Tread blocks stick and slip against the road and ring the
    tread and carcass at a few fixed, inharmonic frequencies: a strong
    partial near 1 kHz and weaker ones above it. Their pitch only drifts
    slowly (under 3 Hz, +-0.4%) and their level is steady. Each has a
    little narrow-band roughness, and a quiet scrub hiss sits above them.
    A fast vibrato or level flutter is what makes a squeal sound like a
    deflating balloon; the checks forbid it. Every partial completes a whole
    number of cycles in the loop, so it wraps without a seam."""
    n = int(seconds * RATE)
    wander = periodic_noise(n, rng, lambda f: (f > 0.0) & (f < 3.0))
    wander /= np.abs(wander).max()
    out = np.zeros(n)
    for ratio, level in SQUEAL_PARTIALS:
        centre = SQUEAL_BASE * ratio
        inst = centre * (1.0 + SQUEAL_WANDER * wander)
        cycles = inst.sum() / RATE
        inst *= round(cycles) / cycles
        phase = 2 * np.pi * np.cumsum(inst) / RATE + rng.uniform(0.0, 2 * np.pi)
        out += level * np.sin(phase)
        rough = periodic_noise(n, rng, lambda f, c=centre: np.exp(-((f - c) / SQUEAL_ROUGH_HZ) ** 2))
        out += level * SQUEAL_ROUGH * rough / np.sqrt(2.0 * np.mean(rough ** 2))
    hiss = periodic_noise(n, rng, lambda f: band(f, 2500.0, 7000.0))
    out += SQUEAL_HISS * hiss / np.sqrt(2.0 * np.mean(hiss ** 2))
    return out


def scrape(rng, seconds=0.6):
    n = int(seconds * RATE)
    grind = periodic_noise(n, rng, lambda f: band(f, 300.0, 2600.0, 1))
    grind /= np.abs(grind).max()
    chatter = periodic_noise(n, rng, lambda f: (f > 8.0) * (f < 60.0) * 1.0)
    chatter = 0.6 + 0.4 * chatter / (np.abs(chatter).max() + 1e-9)
    grit = np.zeros(n)
    grit[rng.integers(0, n, 60)] = rng.standard_normal(60)
    grit = circular_filter(grit, lambda f: band(f, 1500.0, 6000.0))
    grit /= np.abs(grit).max() + 1e-9
    return grind * chatter + 0.5 * grit


def road(rng, seconds=0.8):
    n = int(seconds * RATE)
    rumble = periodic_noise(n, rng, lambda f: band(f, 35.0, 260.0))
    rumble /= np.abs(rumble).max()
    t = np.arange(n) / RATE
    hum = np.sin(2 * np.pi * whole_cycles(95.0, n) * t)
    return 0.85 * rumble + 0.2 * hum


def wind(rng, seconds=0.8):
    n = int(seconds * RATE)
    rush = periodic_noise(n, rng, lambda f: band(f, 180.0, 2800.0, 1) / np.sqrt(np.maximum(f, 1.0) / 180.0))
    rush /= np.abs(rush).max()
    gust = periodic_noise(n, rng, lambda f: (f > 0.5) * (f < 4.0) * 1.0)
    gust = 0.8 + 0.2 * gust / (np.abs(gust).max() + 1e-9)
    return rush * gust


def starter(rng, seconds=0.6):
    """The starter motor turning the engine: a geared whine of harmonics of
    about 180 Hz with light brush noise, slowed and loaded by each
    compression stroke (about 8 a second, a four-cylinder cranked at 250 rpm)."""
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    load = np.cos(2 * np.pi * whole_cycles(8.33, n) * t)
    base = whole_cycles(180.0, n)
    # A whole number of whine and load cycles: it wraps without a seam.
    phase = 2 * np.pi * base * t - 1.2 * np.sin(2 * np.pi * whole_cycles(8.33, n) * t)
    out = sum(level * np.sin(k * phase + rng.uniform(0.0, 2 * np.pi))
              for k, level in ((1, 0.8), (2, 1.0), (3, 0.5), (4, 0.35), (6, 0.2)))
    noise = periodic_noise(n, rng, lambda f: band(f, 600.0, 4000.0))
    out += 0.25 * noise / np.sqrt(np.mean(noise ** 2))
    return out * (1.0 + 0.3 * load)


def decay(n, seconds):
    return np.exp(-np.arange(n) / (seconds * RATE))


def shift_clunk(rng, seconds=0.12):
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    body = np.sin(2 * np.pi * 170.0 * t) * decay(n, 0.025) + 0.5 * np.sin(2 * np.pi * 880.0 * t) * decay(n, 0.01)
    click = rng.standard_normal(n) * decay(n, 0.003)
    out = body + 0.6 * click
    out[:20] *= np.linspace(0.0, 1.0, 20)
    return out


def impact(rng, seconds, weight):
    n = int(seconds * RATE)
    t = np.arange(n) / RATE
    freq = 55.0 + 35.0 * np.exp(-t / 0.05)
    thud = np.sin(2 * np.pi * np.cumsum(freq) / RATE) * decay(n, 0.06 + 0.08 * weight)
    crunch = rng.standard_normal(n) * decay(n, 0.03 + 0.12 * weight)
    crunch = np.convolve(crunch, np.ones(3) / 3.0, mode="same")
    rattle = np.zeros(n)
    hits = int(6 + 30 * weight)
    at = rng.integers(int(0.03 * RATE), n, hits)
    rattle[at] = rng.standard_normal(hits) * np.exp(-at / (0.25 * RATE))
    rattle = np.convolve(rattle, np.hanning(9), mode="same")
    out = thud + (0.5 + 0.4 * weight) * crunch + 0.4 * weight * rattle
    out[:10] *= np.linspace(0.0, 1.0, 10)
    out[-200:] *= np.linspace(1.0, 0.0, 200)
    return out


# ---- Recordings --------------------------------------------------------------------------

RECORDINGS_DIR = Path(__file__).resolve().parent.parent / "sounds"
RECORDABLE = ("squeal", "scrape", "road", "wind", "starter")      # effect loops a recording may replace
# High-pass corner (Hz) per recorded sound: the recording car's engine and
# road rumble under a squeal; the game plays its own.
RECORDING_HIGHPASS = {"squeal": 400.0}


def find_recordings(directory=RECORDINGS_DIR):
    """{name: path} for every recording in directory named after a sound."""
    found = {}
    if directory.is_dir():
        for path in sorted(directory.iterdir()):
            if path.is_file() and path.stem in RECORDABLE:
                if path.stem in found:
                    raise SystemExit(f"two recordings for {path.stem}: {found[path.stem]} and {path}")
                found[path.stem] = path
    return found


def load_recording(path):
    """The file at path as mono float samples at RATE, decoded by ffmpeg."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise SystemExit("ffmpeg is needed to read recordings; it was not found on PATH")
    out = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(RATE),
                          "-f", "f32le", "-"], capture_output=True, check=True).stdout
    return np.frombuffer(out, dtype="<f4").astype(np.float64)


def loop_from_recording(x, seconds=1.2, fade=0.1, highpass=0.0, smooth=0.2):
    """A seamless loop of `seconds` cut from x's steadiest loud stretch.

    x is high-passed at `highpass` Hz (0: not), then split into 50 ms blocks;
    the stretch whose quietest block is the loudest (so no gap, fade-in or
    tail) wins. Its slow swell is flattened: it is divided by its level
    averaged over `smooth` seconds (gain limited to 1/3..3), which keeps the
    squeal's own fast warble. Its end is crossfaded into its start over
    `fade` seconds; the blend keeps the level constant whether the two ends
    are in phase or unrelated."""
    x = np.asarray(x, dtype=np.float64)
    x = x - x.mean()
    if highpass > 0.0:
        size = 1 << int(np.ceil(np.log2(2 * len(x))))         # zero-padded: no wrap-around
        freqs = np.fft.rfftfreq(size, 1.0 / RATE)
        response = 1.0 / np.sqrt(1.0 + (highpass / np.maximum(freqs, 1e-6)) ** 8)
        x = np.fft.irfft(np.fft.rfft(x, size) * response, size)[:len(x)]
    block = RATE // 20
    fade_n = int(fade * RATE)
    n = int(seconds * RATE)
    if len(x) < n + fade_n:
        n = len(x) - fade_n
        n -= n % block
        if n < int(0.3 * RATE):
            raise SystemExit("recording too short: at least 0.4 s of sound is needed")
    blocks = len(x) // block
    env = np.sqrt(np.mean(x[:blocks * block].reshape(blocks, block) ** 2, axis=1))
    span = -(-(n + fade_n) // block)
    best, start = -1.0, 0
    for i in range(blocks - span + 1):
        e = env[i:i + span]
        score = e.min() + 0.1 * e.mean()
        if score > best:
            best, start = score, i * block
    seg = x[start:start + n + fade_n]
    win = max(1, int(smooth * RATE))
    power = np.convolve(seg ** 2, np.ones(win), "same") / np.convolve(np.ones(len(seg)), np.ones(win), "same")
    level = np.sqrt(np.maximum(power, 1e-20))
    seg = seg * np.clip(level.mean() / level, 1.0 / 3.0, 3.0)
    head, tail = seg[:fade_n], seg[n:n + fade_n]
    rho = float(np.dot(head, tail) / max(np.sqrt(np.dot(head, head) * np.dot(tail, tail)), 1e-12))
    rho = min(max(rho, 0.0), 1.0)
    s = (np.arange(fade_n) + 0.5) / fade_n
    loop = seg[:n].copy()
    loop[:fade_n] = (s * head + (1.0 - s) * tail) / np.sqrt(s * s + (1.0 - s) ** 2 + 2.0 * rho * s * (1.0 - s))
    return loop


# ---- Bank -------------------------------------------------------------------------------

def build_bank(engine="inline4", recordings=None):
    """Returns (header dict, entries, pcm int16 array). recordings is
    {name: path} for effect loops taken from recordings (default: those in
    sounds/; {} for none)."""
    if recordings is None:
        recordings = find_recordings()
    for name in recordings:
        if name not in RECORDABLE:
            raise SystemExit(f"no effect loop named {name}: recordings can replace {', '.join(RECORDABLE)}")

    def loop(name, generate, level):
        """The effect loop `name`, scaled to peak at `level` of full scale.
        A recording is scaled to the generated sound's loudness (RMS)
        instead, capped at full scale: a recording peaks higher above its
        average than the generated sounds, so matching peaks would leave it
        quieter."""
        # Always generate, so the other generated sounds stay the same
        # (they share one random stream).
        made = generate()
        made = made / np.abs(made).max() * level
        if name not in recordings:
            return made
        rec = loop_from_recording(load_recording(recordings[name]),
                                  highpass=RECORDING_HIGHPASS.get(name, 0.0))
        rec = rec * (np.sqrt(np.mean(made ** 2)) / np.sqrt(np.mean(rec ** 2)))
        return rec / max(1.0, np.abs(rec).max())

    params = ENGINES[engine]
    sounds = []            # (id, kind, rpm, float samples, loop)
    engines = []
    for mode, kind in (("on", KIND_ENGINE_ON), ("off", KIND_ENGINE_OFF)):
        for rpm in params["rpm_points"]:
            samples, real = engine_loop(params, rpm, mode)
            engines.append((kind, real, samples))
    top = max(np.abs(s).max() for _, _, s in engines)
    for i, (kind, real, samples) in enumerate(engines):
        sounds.append((0x100 + i, kind, real, samples / top, True))
    rng = np.random.default_rng(params["seed"])
    def shot(samples, level):
        return samples / np.abs(samples).max() * level

    effects = [
        (SQUEAL, KIND_LOOP, loop("squeal", lambda: squeal(rng), 0.8)),
        (SCRAPE, KIND_LOOP, loop("scrape", lambda: scrape(rng), 0.7)),
        (ROAD, KIND_LOOP, loop("road", lambda: road(rng), 0.5)),
        (WIND, KIND_LOOP, loop("wind", lambda: wind(rng), 0.5)),
        (SHIFT, KIND_ONESHOT, shot(shift_clunk(rng), 0.6)),
        (IMPACT_LIGHT, KIND_ONESHOT, shot(impact(rng, 0.3, 0.0), 0.6)),
        (IMPACT_MEDIUM, KIND_ONESHOT, shot(impact(rng, 0.5, 0.5), 0.85)),
        (IMPACT_HEAVY, KIND_ONESHOT, shot(impact(rng, 0.8, 1.0), 1.0)),
        (STARTER, KIND_LOOP, loop("starter", lambda: starter(rng), 0.6)),
    ]
    for sid, kind, samples in effects:
        sounds.append((sid, kind, 0.0, samples, kind == KIND_LOOP))
    scale = 28000.0 / max(np.abs(s).max() for _, _, _, s, _ in sounds)
    entries, chunks, first = [], [], 0
    for sid, kind, rpm, samples, loop in sounds:
        pcm = np.clip(np.round(samples * scale), -32767, 32767).astype("<i2")
        frames = len(pcm)
        entries.append({"id": sid, "kind": kind, "rpm": float(np.float32(rpm)), "first": first,
                        "frames": frames, "loop_start": 0, "loop_end": frames if loop else 0})
        chunks.append(pcm)
        first += frames
    pcm = np.concatenate(chunks)
    table = 32
    pcm_at = (table + 32 * len(entries) + 3) & ~3
    header = {"magic": b"CSND", "version": 1, "rate": RATE, "count": len(entries),
              "table": table, "pcm": pcm_at}
    return header, entries, pcm


def write_bank(path, header, entries, pcm):
    out = bytearray(struct.pack("<4s5I8x", header["magic"], header["version"], header["rate"],
                                header["count"], header["table"], header["pcm"]))
    for e in entries:
        out += struct.pack("<2If5I", e["id"], e["kind"], e["rpm"], e["first"], e["frames"],
                           e["loop_start"], e["loop_end"], 0)
    out += bytes(header["pcm"] - len(out))
    out += pcm.astype("<i2").tobytes()
    Path(path).write_bytes(bytes(out))
    return len(out)


def write_wav(path, samples):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(samples.astype("<i2").tobytes())


def write_previews(directory, entries, pcm):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    names = {SQUEAL: "squeal", SCRAPE: "scrape", ROAD: "road", WIND: "wind", SHIFT: "shift",
             IMPACT_LIGHT: "impact_light", IMPACT_MEDIUM: "impact_medium", IMPACT_HEAVY: "impact_heavy",
             STARTER: "starter"}
    for e in entries:
        s = pcm[e["first"]:e["first"] + e["frames"]]
        if e["loop_end"]:
            s = np.tile(s, max(1, int(2.0 * RATE / len(s))))     # about 2 s of the loop
        if e["kind"] in (KIND_ENGINE_ON, KIND_ENGINE_OFF):
            name = f"engine_{'on' if e['kind'] == KIND_ENGINE_ON else 'off'}_{round(e['rpm'])}rpm"
        else:
            name = names[e["id"]]
        write_wav(directory / f"{name}.wav", s)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", default="inline4", choices=sorted(ENGINES))
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--previews", type=Path)
    args = parser.parse_args()
    recordings = find_recordings()
    for name, path in recordings.items():
        print(f"{name}: from {path}")
    header, entries, pcm = build_bank(args.engine, recordings)
    size = write_bank(args.out, header, entries, pcm)
    print(f"{args.out}: {len(entries)} sounds, {size} bytes, {len(pcm) / RATE:.2f} s of audio")
    if args.previews:
        write_previews(args.previews, entries, pcm)
        print(f"previews in {args.previews}")


if __name__ == "__main__":
    main()
