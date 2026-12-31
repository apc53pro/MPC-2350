"""Runs the VM's tests in parallel: python tests/run_tests.py [part of a name ...] [-Xsetting ...] [--aligned]

Unit tests are C programs. Java tests run on real Java 8 and on our VM, and must print the same.
--aligned runs them with the build that stops at misaligned accesses.
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from build_pc import OUT, BuildError, build  # noqa: E402


LIMIT = 700 if "-Xgc-always" in sys.argv and any(a.startswith("-Xstore=") for a in sys.argv) else 150       # millions of pages are squeezed then


def execute(args, folder, limit=LIMIT):
    env = {**os.environ, "VM_TEST_DIR": str(folder), "VM_CLASSES": str(OUT / "classes")}
    try:
        r = subprocess.run([str(a) for a in args], capture_output=True, env=env, timeout=limit, cwd=folder)
    except subprocess.TimeoutExpired:
        return None, b"", b"took too long"
    return r.returncode, r.stdout, r.stderr


def unit_tests():
    import zip_data
    for exe in sorted(OUT.glob("test_*.exe")):
        if not (ROOT / "tests/unit" / (exe.stem + ".c")).exists():
            continue
        for line in subprocess.run([str(exe)], capture_output=True, text=True).stdout.splitlines():
            name, status, message = line.split("\t")

            def run(folder, exe=exe, name=name, status=int(status), message=message):
                helper = zip_data if exe.stem == "test_zip" else None
                if helper:
                    helper.before(folder)
                code, out, err = execute([exe, name], folder)
                text = (out + err).decode("utf-8", "replace").strip()
                if code != status or message not in text:
                    return f"status {code}, wanted {status} {message}: {text[-1500:]}"
                return helper.after(folder) if helper else None
            yield f"{exe.stem[5:]}.{name}", run


def main():
    sys.stdout.reconfigure(errors="backslashreplace")
    wanted = [a for a in sys.argv[1:] if not a.startswith("-")]
    try:
        build()
        if "--aligned" in sys.argv:
            build(aligned=True)
    except BuildError as error:
        sys.exit(f"BUILD FAILED\n{error}")
    tests = list(unit_tests())
    import error_tests
    import feature_tests
    import game_tests
    import gl_tests
    import java_tests
    import sound_tests
    settings = [a for a in sys.argv[1:] if a.startswith("-") and a != "--aligned"]
    tests += [java_tests.library_names(), *java_tests.collect(settings), java_tests.script(settings), *error_tests.collect(settings), *feature_tests.collect(settings), *gl_tests.collect(settings), *sound_tests.collect(settings), *game_tests.collect(settings)]
    if not settings and "--aligned" not in sys.argv:
        tests.append(java_tests.coverage(java_tests.compile_java()))
    tests = [t for t in tests if not wanted or any(w.lower() in t[0].lower() for w in wanted)]

    def one(test):
        with tempfile.TemporaryDirectory(dir=OUT, prefix="t-", ignore_cleanup_errors=True) as folder:
            try:
                return test[0], test[1](Path(folder))
            except Exception as error:
                return test[0], f"{type(error).__name__}: {error}"
    with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as pool:
        results = list(pool.map(one, tests))
    for name, problem in results:
        if problem:
            print(f"FAIL {name}: {problem}")
    failed = sum(p is not None for _, p in results)
    print(f"{len(results) - failed} passed, {failed} failed")
    return 1 if failed or not results else 0


if __name__ == "__main__":
    sys.exit(main())
