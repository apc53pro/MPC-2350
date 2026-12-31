"""Builds build/pc/screen.exe, the GPU for the VM on the PC, and reads the pictures that it saves."""
import os
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GPU = ROOT.parents[2].parent / "Tang_Nano_20K_GPU/Nano-20K-GPU"         # only read
EXE = ROOT / "build/pc/screen.exe"
SOURCE = Path(__file__).with_name("screen.cpp")


def build(mingw, env):
    """From the GPU project's sources: an old model would refuse today's records, or take yesterday's."""
    sources = [SOURCE, *(s for s in sorted((GPU / "reference/src").glob("*.cpp")) if s.stem not in ("main", "demo"))]
    if len(sources) == 1:
        return f"{GPU} is not there"
    headers = [*(GPU / "reference/include").rglob("*.hpp"), Path(__file__)]
    if EXE.exists() and EXE.stat().st_mtime >= max(s.stat().st_mtime for s in [*sources, *headers]):
        return None

    def run(*args):
        r = subprocess.run([str(mingw / "g++"), *map(str, args)], capture_output=True, text=True, env=env)
        if r.returncode:
            raise RuntimeError(r.stderr[:4000])
    with tempfile.TemporaryDirectory(dir=EXE.parent) as folder, ThreadPoolExecutor(8) as pool:
        made = [Path(folder) / f"{s.stem}.o" for s in sources]
        list(pool.map(lambda s, o: run("-std=c++17", "-O2", "-I", GPU / "reference/include", "-c", s, "-o", o), sources, made))
        run("-static", *made, "-o", Path(folder) / EXE.name)
        os.replace(Path(folder) / EXE.name, EXE)
    return None


def picture(folder, frame):
    """What was on the screen: an array of 480 x 640 x 3, red first."""
    import numpy as np
    data = (Path(folder) / f"{frame}.bmp").read_bytes()
    return np.frombuffer(data, np.uint8, offset=54).reshape(480, 640, 3)[::-1, :, ::-1].astype(int)
