"""Ordinary library features, one small program each, from docs/milestone3-features.txt: the same output as real Java's."""
import re
import shutil
import struct
import zipfile
import zlib

import build_pc
from build_pc import JDK, OUT, ROOT, run
from java_tests import clean

FOLDER = OUT / "features"
LIST = ROOT / "docs/milestone3-features.txt"


def features():
    return dict(re.findall(r"^[+-] (\w+): (.*)$", LIST.read_text("utf-8"), re.M))


def png(width, height):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + b"".join(bytes([40 * y, 60 * x, 9]) for x in range(width)) for y in range(height))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def prepare():
    """FOLDER/work is copied for each test; FOLDER/Name/Probe.class is the program."""
    mark = FOLDER / "done"
    if mark.exists() and all(mark.stat().st_mtime > p.stat().st_mtime for p in (LIST, ROOT / "tests/feature_tests.py")):
        return
    shutil.rmtree(FOLDER, ignore_errors=True)
    work = FOLDER / "work"
    (work / "dir").mkdir(parents=True)
    for name, data in {"data.txt": b"first line\nsecond\n", "words.properties": b"hello=hi\n", "dir/a": b"", "dir/b": b"", "p.png": png(4, 3)}.items():
        (work / name).write_bytes(data)
    (FOLDER / "InJar.java").write_text('public class InJar { @Override public String toString() { return "in the jar"; } public static void main(String[] a) { System.out.println(new InJar()); } }')
    sources = []
    for name, body in features().items():
        (FOLDER / name).mkdir()
        (FOLDER / name / "Probe.java").write_text(f"public class Probe {{\n    @Deprecated public static void old() {{}}\n    public static void main(String[] args) throws Exception {{\n        {body}\n    }}\n}}\n", "utf-8")
        sources.append(FOLDER / name)
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(6) as pool:
        list(pool.map(lambda f: run(JDK / "bin/javac", "-nowarn", "-encoding", "UTF-8", "-d", f, f / "Probe.java"), sources))
    run(JDK / "bin/javac", "-d", FOLDER, FOLDER / "InJar.java")
    with zipfile.ZipFile(work / "lib.jar", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\nMain-Class: InJar\n\n")
        z.write(FOLDER / "InJar.class", "InJar.class")
        z.writestr("text.txt", "text in the jar\n")
    for f in sources:
        for name in ("data.txt", "words.properties"):
            shutil.copy(work / name, f / name)
    mark.touch()


def wanted(name, folder, execute):
    kept = FOLDER / name / "expected"
    if not kept.exists():
        shutil.copytree(FOLDER / "work", folder / "real")
        code, out, err = execute([JDK / "bin/java", "-cp", FOLDER / name, "Probe"], folder / "real")
        kept.write_text(repr((code, clean(out), clean(err))), "utf-8")
    return eval(kept.read_text("utf-8"))


def collect(settings):
    from run_tests import execute
    prepare()
    for name in features():
        def one(folder, name=name):
            want = wanted(name, folder, execute)
            shutil.copytree(FOLDER / "work", folder / "ours")
            code, out, err = execute([build_pc.JAVA, *settings, "-cp", FOLDER / name, "Probe"], folder / "ours")
            got = code, clean(out), clean(err)
            return None if want == got else f"wanted {want}, got {str(got)[:1500]}"
        yield f"feature.{name}", one
