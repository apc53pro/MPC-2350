"""Checks of the DRIVE LAB sound bank generator (make_car_sounds.py).

  python tools/test_make_car_sounds.py

Each check prints PASS or FAIL; the script exits 1 on any failure.
"""
import struct
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_car_sounds as M  # noqa: E402

failures = 0


def check(name, ok, detail=""):
    global failures
    print(f"{'PASS' if ok else 'FAIL'} {name}{': ' + detail if detail else ''}")
    if not ok:
        failures += 1


def sound(pcm, e):
    return pcm[e["first"]:e["first"] + e["frames"]].astype(np.int64)


def main_peak(s):
    s = s.astype(np.float64) - s.mean()
    spectrum = np.abs(np.fft.rfft(s * np.hanning(len(s))))
    freqs = np.fft.rfftfreq(len(s), 1.0 / 20000.0)
    return float(freqs[np.argmax(spectrum)])


def band_rms(v, low, high):
    """RMS of v's content between low and high Hz (v is periodic)."""
    spectrum = np.fft.rfft(v - v.mean())
    freqs = np.fft.rfftfreq(len(v), 1.0 / 20000.0)
    return float(np.sqrt(np.mean(np.fft.irfft(spectrum * ((freqs >= low) & (freqs <= high)), len(v)) ** 2)))


def partial_wobble(s, peak):
    """The main partial's fast wobble: (pitch, level). It takes the band
    peak +-200 Hz as an analytic signal; pitch is the RMS of its instantaneous
    frequency at 3-40 Hz over the peak frequency, level the RMS of its
    envelope at 8-40 Hz over the envelope's mean. A fast warble of pitch or
    level is what makes a squeal sound like a deflating balloon."""
    s = s.astype(np.float64) - s.mean()
    n = len(s)
    freqs = np.fft.fftfreq(n, 1.0 / 20000.0)
    a = np.fft.ifft(np.fft.fft(s) * ((freqs > peak - 200.0) & (freqs < peak + 200.0)) * 2.0)
    env = np.abs(a)
    turn = np.angle(np.roll(a, -1) * np.conj(a))          # circular phase step per sample
    inst = turn * 20000.0 / (2.0 * np.pi)
    return band_rms(inst, 3.0, 40.0) / peak, band_rms(env, 8.0, 40.0) / env.mean()


def recording_checks():
    """A recording becomes a seamless loop cut from its steadiest loud part."""
    rng = np.random.default_rng(1)
    rate = 20000

    def burst(seconds, level, freq):
        t = np.arange(int(seconds * rate)) / rate
        return level * (np.sin(2 * np.pi * freq * t) + 0.3 * rng.standard_normal(len(t)))

    def ramp(x):
        return x * np.minimum(1.0, np.arange(len(x)) / (0.2 * rate))

    # A sound-effect file: silence, a short squeal that fades in, silence,
    # a long steady squeal, silence.
    rec = np.concatenate([np.zeros(6000), ramp(burst(0.4, 0.5, 800.0)), np.zeros(8000),
                          burst(2.5, 0.6, 1100.0), np.zeros(6000)])
    steady = slice(6000 + 8000 + 8000, 6000 + 8000 + 8000 + 50000)
    loop = M.loop_from_recording(rec, seconds=1.2)
    check("recording loop length", len(loop) == 24000, f"{len(loop)} frames")
    win = 1000
    rms = np.sqrt(np.convolve(loop ** 2, np.ones(win) / win, "valid"))
    want = np.sqrt(np.mean(rec[steady] ** 2))
    check("recording loop cut from the steady squeal (no silence, no fade-in)",
          rms.min() > 0.8 * want and rms.max() < 1.2 * want, f"{rms.min():.3f}..{rms.max():.3f} vs {want:.3f}")
    spectrum = np.abs(np.fft.rfft(loop))
    top = np.fft.rfftfreq(len(loop), 1.0 / rate)[np.argmax(spectrum)]
    check("recording loop is the 1100 Hz squeal", abs(top - 1100.0) < 5.0, f"{top:.0f} Hz")
    inner = np.abs(np.diff(loop)).max()
    check("recording loop seamless", abs(loop[0] - loop[-1]) <= inner, f"wrap {abs(loop[0] - loop[-1]):.3f} inner {inner:.3f}")
    # A squeal that swells and fades (as every squeal in a sound-effect file
    # does) loops at a steady level: the loop does not pulse.
    t = np.arange(int(1.6 * rate)) / rate
    swell = np.sin(np.pi * (0.15 + 0.7 * t / t[-1]))           # 0.45 .. 1 .. 0.45
    rec = np.concatenate([np.zeros(4000), swell * burst(1.6, 0.6, 1080.0), np.zeros(4000)])
    loop = M.loop_from_recording(rec, seconds=1.2)
    rms = np.sqrt(np.mean(loop[:len(loop) // 1000 * 1000].reshape(-1, 1000) ** 2, axis=1))
    check("recording swell flattened (50 ms levels within 15% of their mean)",
          rms.min() > 0.85 * rms.mean() and rms.max() < 1.15 * rms.mean(),
          f"{rms.min() / rms.mean():.2f}..{rms.max() / rms.mean():.2f}")
    # Rumble under the squeal (the recording car's engine) is removed.
    t = np.arange(int(2.0 * rate)) / rate
    rec = 0.5 * np.sin(2 * np.pi * 1080.0 * t) + 0.5 * np.sin(2 * np.pi * 90.0 * t)
    loop = M.loop_from_recording(rec, seconds=1.2, highpass=400.0)
    spectrum = np.abs(np.fft.rfft(loop))
    freqs = np.fft.rfftfreq(len(loop), 1.0 / rate)
    low = spectrum[(freqs > 60) & (freqs < 120)].max() / spectrum.max()
    check("recording rumble below 400 Hz removed", low < 0.05, f"90 Hz at {low:.3f} of the squeal")
    check("starter can be replaced by a recording, unfiltered",
          "starter" in M.RECORDABLE and M.RECORDING_HIGHPASS.get("starter", 0.0) == 0.0)
    # Through a file and the bank: a WAV at 44.1 kHz stereo is decoded to 20 kHz mono.
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "squeal.wav"
        t = np.arange(int(3.0 * 44100)) / 44100
        tone = 0.5 * np.sin(2 * np.pi * 1300.0 * t)
        with wave.open(str(path), "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            w.writeframes(np.repeat(np.round(tone * 32767).astype("<i2"), 2).tobytes())
        decoded = M.load_recording(path)
        check("recording decoded to 20 kHz mono", abs(len(decoded) - 60000) <= 100, f"{len(decoded)} frames")
        _, entries, pcm = M.build_bank("inline4", {"squeal": path})
        sq = next(e for e in entries if e["id"] == M.SQUEAL)
        s = sound(pcm, sq).astype(np.float64)
        top = np.fft.rfftfreq(len(s), 1.0 / rate)[np.argmax(np.abs(np.fft.rfft(s)))]
        check("bank squeal comes from the recording", abs(top - 1300.0) < 5.0 and sq["loop_end"] == sq["frames"],
              f"{top:.0f} Hz, {sq['frames']} frames")
        if "starter" in M.RECORDABLE:
            _, entries2, pcm2 = M.build_bank("inline4", {"starter": path})
            st = next(e for e in entries2 if e["id"] == 9)
            s2 = sound(pcm2, st).astype(np.float64)
            top = np.fft.rfftfreq(len(s2), 1.0 / rate)[np.argmax(np.abs(np.fft.rfft(s2)))]
            check("bank starter comes from the recording", abs(top - 1300.0) < 5.0 and st["loop_end"] == st["frames"],
                  f"{top:.0f} Hz, {st['frames']} frames")
        # As loud as the generated squeal it replaces (same RMS), unless that
        # would pass full scale.
        _, gen_entries, gen_pcm = M.build_bank("inline4", {})
        gen = sound(gen_pcm, next(e for e in gen_entries if e["id"] == M.SQUEAL)).astype(np.float64)
        rms, gen_rms = np.sqrt(np.mean(s ** 2)), np.sqrt(np.mean(gen ** 2))
        check("recorded squeal as loud as the generated one, or at full scale",
              abs(rms / gen_rms - 1.0) < 0.02 or np.abs(s).max() >= 27900,
              f"rms {rms:.0f} vs {gen_rms:.0f}, peak {np.abs(s).max():.0f}")


def main():
    recording_checks()
    # The generated bank (no recordings), whatever is in sounds/.
    header, entries, pcm = M.build_bank("inline4", {})

    # Header and table contents.
    on = [e["rpm"] for e in entries if e["kind"] == M.KIND_ENGINE_ON]
    off = [e["rpm"] for e in entries if e["kind"] == M.KIND_ENGINE_OFF]
    effect_ids = sorted(e["id"] for e in entries if e["kind"] in (M.KIND_LOOP, M.KIND_ONESHOT))
    check("header", header["magic"] == b"CSND" and header["version"] == 1 and
          header["rate"] == 20000 and header["count"] == len(entries),
          str(header))
    check("engine rpm points", len(on) >= 8 and on == off and on == sorted(on) and
          on[0] <= 1000 and on[-1] >= 7400, f"on {on}")
    check("effect ids 1..9 once each", effect_ids == list(range(1, 10)), str(effect_ids))

    # Seamless loops: the wrap step is no larger than the largest inner step.
    bad = []
    for e in entries:
        if e["loop_end"] == 0:
            continue
        s = sound(pcm, e)
        loop = s[e["loop_start"]:e["loop_end"]]
        inner = np.abs(np.diff(loop)).max()
        wrap = abs(int(loop[0]) - int(loop[-1]))
        if wrap > inner:
            bad.append((e["id"], wrap, int(inner)))
    check("loops seamless", not bad, str(bad[:4]))

    # Tyre squeal: a steady squeal with its main pitch at 600-1500 Hz, no
    # fast warble of its pitch or level (the balloon sound), and a loop of at
    # least 1 s so its repeat is not heard as a pulse.
    sq = next(e for e in entries if e["id"] == M.SQUEAL)
    s = sound(pcm, sq)
    p = main_peak(s)
    check("squeal main pitch 600-1500 Hz", 600.0 <= p <= 1500.0, f"{p:.0f} Hz")
    pitch, level = partial_wobble(s, p)
    check("squeal pitch steady (3-40 Hz wobble under 0.5%)", pitch < 0.005, f"{100 * pitch:.2f}%")
    check("squeal level steady (8-40 Hz wobble under 5%)", level < 0.05, f"{100 * level:.1f}%")
    check("squeal loop at least 1 s", sq["frames"] >= 20000, f"{sq['frames']} frames")

    # Starter motor: a loop with its geared whine near 180 Hz or an overtone of it.
    starters = [e for e in entries if e["id"] == 9]
    check("starter is a loop of about 0.6 s", len(starters) == 1 and
          starters[0]["loop_end"] == starters[0]["frames"] and 10000 <= starters[0]["frames"] <= 14000,
          str(starters))
    if starters:
        p = main_peak(sound(pcm, starters[0]))
        check("starter whine pitch 150-800 Hz", 150.0 <= p <= 800.0, f"{p:.0f} Hz")

    # No clipping, healthy level.
    peak = int(np.abs(pcm.astype(np.int64)).max())
    check("no clipping", 20000 <= peak <= 31000, f"peak {peak}")

    # Engine fundamentals match the stored rpm.
    bad = []
    for e in entries:
        if e["kind"] not in (M.KIND_ENGINE_ON, M.KIND_ENGINE_OFF):
            continue
        s = sound(pcm, e).astype(np.float64)
        s -= s.mean()
        spectrum = np.abs(np.fft.rfft(s * np.hanning(len(s))))
        freqs = np.fft.rfftfreq(len(s), 1.0 / 20000.0)
        firing = e["rpm"] / 60.0 * 2.0
        band = (freqs > firing * 0.5) & (freqs < firing * 3.0)
        top = freqs[band][np.argmax(spectrum[band])]
        if not (abs(top - firing) <= 0.03 * firing or abs(top - 2 * firing) <= 0.06 * firing):
            bad.append((e["kind"], round(e["rpm"]), round(top, 1), round(firing, 1)))
    check("engine fundamentals", not bad, str(bad[:4]))

    # Size.
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "bank.snd"
        M.write_bank(path, header, entries, pcm)
        data = path.read_bytes()
        check("size under 600,000 bytes", len(data) < 600_000, f"{len(data)} bytes")
        # Round trip through the documented layout.
        magic, version, rate, count, table, pcm_at = struct.unpack_from("<4s5I", data, 0)
        ok = magic == b"CSND" and count == len(entries)
        for i, e in enumerate(entries):
            sid, kind, rpm, first, frames, ls, le, _ = struct.unpack_from("<2If5I", data, table + 32 * i)
            ok &= (sid, kind, first, frames, ls, le) == (e["id"], e["kind"], e["first"], e["frames"],
                                                         e["loop_start"], e["loop_end"])
            ok &= abs(rpm - e["rpm"]) < 1e-3
        back = np.frombuffer(data[pcm_at:], dtype="<i2")
        ok &= np.array_equal(back, pcm)
        check("round trip", bool(ok))

    print("FAIL: %d checks" % failures if failures else "PASS: all checks")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
