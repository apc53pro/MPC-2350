"""What a run of Board, of Real, of Screen, of the game or of the compiler says: python tools/board_report.py out.txt

The bytecodes in each loop are counted on the PC, so the board only has to measure time."""
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]
WORLD = 11.0e9                              # bytecodes to make a Minecraft 1.0 world of 17 x 17 chunks (docs/2026-12-27-jvm-design.md)


def per_round(kind):
    """The bytecodes of one round of a loop."""
    import subprocess
    import build_pc
    import java_tests

    def count(rounds):
        r = subprocess.run([str(build_pc.JAVA), "-Xcount", "-cp", str(java_tests.CLASSES), "Board", "one", kind, str(rounds)], capture_output=True, text=True)
        return int(re.search(r"^\[count\] bytecodes (\d+)$", r.stderr, re.M)[1])
    return (count(3000) - count(1000)) / 2000


def report(log):
    lines = []
    say = lines.append
    whole = log.endswith("exit 0\n")
    if re.search(r"^part ", log, re.M):
        end = re.search(r"^(all right|wrong:.*)$", log, re.M)
        say(("Screen: " if "part corners " in log else "Real: ") + ("NO RESULT" if not end else "all right" if end[1] == "all right" else "WRONG" + end[1][5:]))
        for name, how, ms in re.findall(r"^part (\S+) (ok|WRONG) (\d+) ms$", log, re.M):
            say(f"  {name:<18}{int(ms):>8} ms{'' if how == 'ok' else '  WRONG'}")
        whole = whole and end is not None
    elif re.search(r"^(speed|numbers|memory) ", log, re.M):
        whole = whole and "\ndone\n" in log
        speeds(log, say)
    elif whole:
        say("no errors")
    if not whole:
        say("THE RUN DID NOT REACH ITS END: " + repr(log[-200:]))
    totals(log, say)
    return "\n".join(lines) + "\n"


def speeds(log, say):
    import build_pc
    import java_tests
    build_pc.build()
    java_tests.compile_java()
    say("arithmetic: " + ("right" if "\nnumbers ok\n" in log else "WRONG: " + "".join(re.findall(r"^numbers WRONG.*$", log, re.M))))
    say("memory: " + ("right" if "\nmemory ok\n" in log and "is WRONG" not in log else "WRONG"))
    loops = [(k, int(n), int(us)) for k, n, us in re.findall(r"^speed (\S+) (\d+) rounds (\d+) us$", log, re.M)]
    with ThreadPoolExecutor(5) as pool:
        counts = dict(zip([k for k, _, _ in loops], pool.map(per_round, [k for k, _, _ in loops])))
    say(f"\n{'loop':<16}{'bytecodes':>10}{'us a round':>12}{'million a second':>18}")
    speed = {}
    for kind, rounds, micros in loops:
        speed[kind] = counts[kind] * rounds / max(micros, 1)
        say(f"{kind:<16}{counts[kind]:>10.1f}{micros / rounds:>12.2f}{speed[kind]:>18.2f}")
    if speed:
        say("\nMinecraft's world, 11.0 billion bytecodes, without swapping: " + ", ".join(
            f"{WORLD / (speed[k] * 1e6) / 60:.0f} minutes at the speed of '{k}'" for k in ("fields", "static-call") if k in speed))
    for what, blocks, ms in re.findall(r"^swap (\w+) (\d+) blocks (\d+) ms$", log, re.M):
        say(f"swap {what:<7}{blocks:>6} blocks of 4 KB {int(ms):>8} ms {int(ms) / int(blocks):>7.1f} ms each")
    for name, ms in re.findall(r"^load (\S+) (\d+) ms$", log, re.M):
        say(f"load {name}: {ms} ms")
    if "no library on the card" in log:
        say("no library on the card")


def totals(log, say):
    for line in re.findall(r"^\[stats\] (jit(?: exits| paths| cache)?: .*)$", log, re.M):
        say(line)
    frames = re.findall(r"^\[frames\] (.*)$", log, re.M)
    for line in frames if len(frames) <= 12 else [*frames[:6], "...", *frames[-5:]]:
        say(f"pictures {line}")
    for line in re.findall(r"^\[screen\] (.*)$", log, re.M):
        say(line)
    m = re.search(r"^\[stats\] start-up (\d+) ms, all (\d+) ms\n\[stats\] swap: (\d+) reads (\d+) ms, (\d+) write calls (\d+) pages (\d+) ms\n(?:\[stats\] (?:swap file|page tables|store|jars|files): .*\n)*\[stats\] collections: (.*)$", log, re.M)
    if m:
        start, whole, reads, read_ms, calls, pages, write_ms = map(int, m.groups()[:7])
        say(f"start-up {start} ms, all {whole} ms; collections: {m[8]}")
        for what, much in re.findall(r"^\[stats\] (swap file|page tables|store|jars|files): (.*)$", log, re.M):
            say(f"{what}: {much}")
        say(f"page reads: {reads}, {read_ms / max(reads, 1):.1f} ms each; writes: {calls} calls, {pages} pages, {write_ms / max(calls, 1):.1f} ms a call")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    print(report(Path(sys.argv[1]).read_text("utf-8", "replace").replace("\r\n", "\n")), end="")
