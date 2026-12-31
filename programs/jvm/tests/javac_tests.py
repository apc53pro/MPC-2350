"""Java's own compiler, run by our VM: every class file it makes from tests/java equals the real one's, byte for byte.
python tests/javac_tests.py [part of a name ...] [-Xsettings]"""
import hashlib
import shutil
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]
import build_pc  # noqa: E402
import java_tests  # noqa: E402
from build_pc import JDK, OUT  # noqa: E402
from run_tests import execute  # noqa: E402

TOOLS = JDK / "lib/tools.jar"
SETTINGS = ["-Xframes=1600", "-Xmx=32M"]           # what the board has
WRONG = "public class Wrong {\n    int a = \"text\";\n    void b() { missing(); }\n}\n"
MOST = 6                                            # at once; each takes a processor


def classes(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*.class"))}


def compiled(source, folder, vm):
    """What a compiler makes and says. vm: the command that runs it."""
    (folder / "out").mkdir(parents=True)
    shutil.copy(source, folder)
    there = "/" + java_tests.CLASSES.relative_to(java_tests.CLASSES.anchor).as_posix()       # our VM's Java believes in Linux: a : separates paths
    code, out, err = execute([*vm, "-cp", TOOLS, "com.sun.tools.javac.Main", "-nowarn", "-g:source,lines", "-XDignore.symbol.file", "-encoding", "UTF-8", "-cp", there, "-d", "out", source.name], folder, 300)
    return classes(folder / "out"), code, java_tests.clean(out + err)


def real(source, folder):
    """Kept, since the real compiler gives the same each time."""
    kept = OUT / "javac" / f"{source.stem}-{hashlib.sha256(source.read_bytes()).hexdigest()[:16]}"
    if not kept.exists():
        kept.parent.mkdir(exist_ok=True)
        _, code, said = compiled(source, folder / "real", [JDK / "bin/java"])
        (folder / "real/said").write_text(repr((code, said)), "utf-8")
        shutil.copytree(folder / "real", kept)
    return classes(kept / "out"), *eval((kept / "said").read_text("utf-8"))


def one(source, settings):
    start = time.time()
    with tempfile.TemporaryDirectory(dir=OUT, prefix="t-", ignore_cleanup_errors=True) as folder:
        want = real(source, Path(folder))
        got = compiled(source, Path(folder) / "ours", [build_pc.JAVA, *SETTINGS, *settings])
    problem = None
    if want[1:] != got[1:]:
        problem = f"wanted {want[1:]}, got {str(got[1:])[:2500]}"
    elif want[0] != got[0]:
        problem = f"different: {[n for n in {**want[0], **got[0]} if want[0].get(n) != got[0].get(n)]}"
    return source.stem, problem, time.time() - start


def main():
    wanted = [a for a in sys.argv[1:] if not a.startswith("-")]
    settings = [a for a in sys.argv[1:] if a.startswith("-X")]
    build_pc.build()
    java_tests.compile_java()
    wrong = OUT / "Wrong.java"
    wrong.write_text(WRONG)
    sources = [s for s in [wrong, *sorted(ROOT.glob("tests/java/*.java"), key=lambda s: -s.stat().st_size)] if not wanted or any(w.lower() in s.stem.lower() for w in wanted)]
    with ThreadPoolExecutor(MOST) as pool:
        results = list(pool.map(lambda s: one(s, settings), sources))
    for name, problem, seconds in results:
        if problem:
            print(f"FAIL javac.{name}: {problem}")
        elif "-t" in sys.argv:
            print(f"javac.{name} {seconds:.0f} s")
    failed = sum(p is not None for _, p, _ in results)
    print(f"{len(results) - failed} passed, {failed} failed")
    return 1 if failed or not results else 0


if __name__ == "__main__":
    sys.exit(main())
