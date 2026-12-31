"""Small programs for OpenAL: what they print, and what their sound file holds."""
import math
import wave

import build_pc
import numpy as np
from build_pc import JDK, OUT, ROOT, run

SOURCE, CLASSES = ROOT / "tests/java/al", OUT / "al-classes"


def compile_programs():
    sources = sorted(SOURCE.glob("*.java"))
    mark = CLASSES / "done"
    if not mark.exists() or any(p.stat().st_mtime > mark.stat().st_mtime for p in [*sources, OUT / "overlay.done"]):
        CLASSES.mkdir(exist_ok=True)
        run(JDK / "bin/javac", "-nowarn", "-g:source,lines", "-cp", OUT / "overlay", "-d", CLASSES, *sources)
        mark.touch()


def listen(folder, name, *settings):
    """Runs a program. What it printed, and what was heard: (n, 2) numbers from -1 to 1, 48,000 a second."""
    from run_tests import execute
    code, out, err = execute([build_pc.JAVA, "-Xsound=heard.wav", *settings, "-cp", CLASSES, name], folder)
    if code:
        raise RuntimeError(f"status {code}: {out.decode('utf-8', 'replace')[-500:]}{err.decode('utf-8', 'replace')[-1500:]}")
    return out.decode("utf-8", "replace").replace("\r\n", "\n"), sound(folder / "heard.wav")


def sound(path):
    with wave.open(str(path)) as w:
        assert (w.getnchannels(), w.getsampwidth(), w.getframerate()) == (2, 2, 48000)
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, 2) / 32768


def pieces(heard, gap=900):
    """The parts between silences of at least so many frames."""
    on = np.flatnonzero(np.abs(heard).max(axis=1) > 0)
    if not len(on):
        return []
    cuts = np.flatnonzero(np.diff(on) > gap)
    return [heard[a:b + 1] for a, b in zip([on[0], *on[cuts + 1]], [*on[cuts], on[-1]])]


def tone(piece):
    """The strongest frequency of one side, and the part of the energy that is within 30 Hz of it."""
    power = np.abs(np.fft.rfft(piece * np.hanning(len(piece)), 1 << 18)) ** 2
    top, near = int(power.argmax()), round(30 * (1 << 18) / 48000)
    return top * 48000 / (1 << 18), power[max(0, top - near):top + near].sum() / power.sum()


def tones(folder, settings):
    return tones_wrong(*listen(folder, "Tones", *settings))


def tones_wrong(text, heard):
    found = pieces(heard)
    if text != "0\n" or len(found) != 4:
        return f"{text!r}, {len(found)} sounds"
    for piece, (hz, seconds) in zip(found, ((440, 0.4), (1000, 0.4), (450, 0.4), (250, 0.4))):
        for side in range(2):
            top, part = tone(piece[:, side])
            if abs(top - hz) > 2 or part < 0.98 or abs(len(piece) / 48000 - seconds) > 0.004:
                return f"{top:.1f} Hz ({part:.3f} of it) for {len(piece) / 48000:.3f} s, wanted {hz} Hz for {seconds} s"
    return None


def level(line):
    """What OpenAL 1.1 says about one line that Places printed."""
    two, gain, all_, rolloff, x, y, z, relative = line.split()
    gain, all_, rolloff, x, y, z = map(float, (gain, all_, rolloff, x, y, z))
    if two == "true":
        return gain * all_, gain * all_
    far = math.sqrt(x * x + y * y + z * z)
    gain *= 1 / (1 + rolloff * (max(far, 1) - 1)) * all_
    side = x / far if far else 0
    return gain * math.sqrt((1 - side) / 2), gain * math.sqrt((1 + side) / 2)


def places(folder, settings):
    return places_wrong(*listen(folder, "Places", *settings))


def places_wrong(text, heard):
    *lines, end = text.split("\n")[:-1]
    found = pieces(heard)
    if end != "end 0" or len(found) != len(lines) or len(lines) != 19:
        return f"{len(found)} sounds: {text}"
    lines[15] = lines[15].replace("10.0 5.0 8.0", "0 0 -2")         # as the listener, who stands at 10, 5, 10, hears it
    lines[17] = lines[17].replace("0.0 0.0 1.0", "1 0 0")           # looking to the right
    lines[18] = lines[18].replace("1.0 0.0 0.0", "0 0 -1")
    for line, piece in zip(lines, found):
        middle = piece[480:-480]
        got = np.sqrt((middle ** 2).mean(axis=0)) / (0.5 / math.sqrt(2))
        want = level(line)
        if any(abs(g - w) > 0.02 * w + 0.0005 for g, w in zip(got, want)):
            return f"{line}: {got}, wanted {want}"
    return None


QUEUE = """new: initial, 0 queued, 0 processed
three queued: initial, 3 queued, 0 processed
playing: playing, 3 queued, 0 processed
one played: playing, 3 queued, 1 processed
two back: 40963 0 0
true
taken back, one more: playing, 3 queued, 0 processed
paused: paused, 3 queued, 0 processed
still paused: paused, 4 queued, 0 processed
all played: stopped, 4 queued, 4 processed
rewound: initial, 4 queued, 0 processed
stopped: stopped, 4 queued, 4 processed
1
2
3
4
empty: stopped, 0 queued, 0 processed
nothing to play: stopped, 0 queued, 0 processed
round and round: playing, 1 queued, 0 processed
once more and over: stopped, 1 queued, 0 processed
0
the queue again and again: playing, 3 queued, 0 processed
one back: 40963 true
nothing taken: playing, 3 queued, 0 processed
no loop: stopped, 3 queued, 3 processed
"""


def queue(folder, settings):
    text, heard = listen(folder, "Queue", *settings)
    if text != QUEUE:
        return text
    found = pieces(heard)
    if len(found) < 3 or abs((len(found[0]) + len(found[1])) / 48000 - 0.5) > 0.01:
        return f"{[len(p) / 48000 for p in found]} s"
    return None


WRONG = """OpenAL is not open
Only one OpenAL context may be instantiated at any one time.
no such source: a001
twice: a001
again: 0
true false true false true true
gain: a003
pitch: a003
name of a number: a002
looping: a003
buffer: a003
listener: a002
listener's gain: a003
format: a002
part of a frame: a003
no such buffer: a001
Buffer is not direct
Number of remaining buffer elements is 2, must be at least 3
22050 8 2 800
two formats: a004
0
queue at a source with a buffer: a004
play: 0
buffer of a playing source: a004
delete a playing buffer: a004
true
new data for a playing buffer: a004
delete one that is not there: a001
true
delete a playing source: 0
false
delete: 0
false false
63 more sources: a005
false
a sound at the end: 0
"""


def wrong(folder, settings):
    text, heard = listen(folder, "Wrong", *settings)
    return None if text == WRONG and len(heard) < 48000 * 5 else text


def silent(folder, settings):
    """Without a sound device the program learns it from create()."""
    from run_tests import execute
    code, _, err = execute([build_pc.JAVA, *settings, "-cp", CLASSES, "Tones"], folder)
    return None if code == 1 and b"org.lwjgl.LWJGLException: There is no sound device" in err else f"{code}: {err}"


def collect(settings):
    compile_programs()
    return [(f"al.{test.__name__.capitalize()}", lambda folder, test=test: test(folder, settings)) for test in (tones, places, queue, wrong, silent)]
