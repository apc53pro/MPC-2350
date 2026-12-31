"""Finished pictures of what the program sends, blending included, through the GPU project's reference renderer."""
import os
import struct
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

from bench import GPU, MSYS, OBJECTS, ROOT

EXE = ROOT / "data/build/picture.exe"
SOURCES = [Path(__file__).with_name("picture.cpp"), *(GPU / f"reference/src/{n}.cpp" for n in OBJECTS)]


def build():
    """Built from the GPU project's sources, whose own build folder is not touched."""
    if not EXE.exists() or EXE.stat().st_mtime < max(s.stat().st_mtime for s in SOURCES):
        EXE.parent.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, PATH=f"{MSYS}{os.pathsep}{os.environ['PATH']}")
        run = lambda *args: subprocess.run([str(MSYS / "g++"), *map(str, args)], check=True, env=env)
        with tempfile.TemporaryDirectory(dir=EXE.parent) as folder, ThreadPoolExecutor(6) as pool:      # tests run side by side
            made = [Path(folder) / f"{s.stem}.o" for s in SOURCES]
            list(pool.map(lambda s, o: run("-std=c++17", "-O2", "-I", GPU / "reference/include", "-c", s, "-o", o), SOURCES, made))
            run("-static", *made, "-o", Path(folder) / EXE.name)
            try:
                os.replace(Path(folder) / EXE.name, EXE)
            except PermissionError:             # another one is running it
                pass
    return EXE


def draw_files(names):
    """names: files of graphics memory and then the address of a pass. Returns [RGB565 array of 480 x 640]."""
    exe = build()
    with tempfile.TemporaryDirectory() as folder:
        def one(i):
            result = subprocess.run([str(exe), f"{folder}/p{i}-", str(names[i])], capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(f"the GPU refuses the pass: {result.stderr}")
            return np.fromfile(f"{folder}/p{i}-0.565", "<u2").reshape(480, 640)
        with ThreadPoolExecutor(4) as pool:
            return list(pool.map(one, range(len(names))))


def draw(shots):
    """shots: [(graphics memory, address of a pass)]"""
    with tempfile.TemporaryDirectory() as folder:
        names = [Path(folder) / f"{i}.dump" for i in range(len(shots))]
        for name, (vram, address) in zip(names, shots):
            name.write_bytes(bytes(vram) + struct.pack("<I", address))
        return draw_files(names)


def rgb(picture):
    """Its red, green and blue, 0 to 255."""
    c = picture.astype(int)
    return np.stack([(c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31], -1)


class Shots:
    """Mixed into an Emu: `looks` are the frames whose pictures `pictures()` returns, as {frame: array}."""
    looks = ()

    def _do_gpu(self, command, pointer, words):
        before = self.frame
        result = super()._do_gpu(command, pointer, words)
        if command == 4:
            self.last_pass = struct.unpack("<I", self.commands[-1][1])[0], bytes(self.vram) if self.frame + 1 in self.looks or self.frame in self.looks else None
        if self.frame != before and self.frame in self.looks:
            self.__dict__.setdefault("shots", {})[self.frame] = self.last_pass
        return result

    def pictures(self):
        shots = self.__dict__.get("shots", {})
        return dict(zip(shots, draw([(vram, at) for at, vram in shots.values()])))
