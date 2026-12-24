"""Builds and runs the C tests in tests/pc with the PC's own compiler."""
import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "data/pc"
MSYS = Path("C:/msys64/mingw64/bin")
_built = {}


def build_test(name, *sources, flags=()):
    """The path of the program built from tests/pc/<name>.c and files under src."""
    if name not in _built:
        OUT.mkdir(parents=True, exist_ok=True)
        gcc = shutil.which("gcc", path=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
        exe = OUT / f"{name}.exe"
        env = dict(os.environ, PATH=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
        command = [gcc, "-O2", "-g", "-std=gnu11", "-Wall", "-ffp-contract=off", "-fno-strict-aliasing", "-msse2", "-mfpmath=sse", *flags,
                   ROOT / f"tests/pc/{name}.c", ROOT / "src/platform/plat_pc.c",
                   *(ROOT / s for s in sources), "-lm", "-o", exe]
        result = subprocess.run([str(c) for c in command], capture_output=True, text=True, env=env)
        if result.returncode:
            raise AssertionError(result.stderr)
        if result.stderr:
            print(result.stderr)
        _built[name] = exe
    return _built[name]


def run(exe, *args, timeout=100):
    """(exit code, output)"""
    env = dict(os.environ, PATH=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
    result = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, env=env, timeout=timeout)
    return result.returncode, result.stdout + result.stderr
