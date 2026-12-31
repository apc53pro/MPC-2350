"""Host check of the open SD files. Usage: python tests/files/run_tests.py

Needs g++ and the SdFat that comes with the installed Arduino-Pico core
(set SDFAT to its src folder to use another one).
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parents[1]
BUILD = FIRMWARE / 'build' / 'open-files'


def main():
    gpp = shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
    os.environ['PATH'] = str(Path(gpp).parent) + os.pathsep + os.environ['PATH']
    core = Path(os.environ.get('LOCALAPPDATA', '')) / 'Arduino15/packages/rp2040/hardware/rp2040'
    sdfat = os.environ.get('SDFAT') or sorted(core.glob('*/libraries/SdFat/src'))[-1]
    sdfat = Path(sdfat)
    BUILD.mkdir(parents=True, exist_ok=True)
    # Copied beside the stubs, so that #include "globals.h" finds the stub.
    for name in ('file_io_handles', 'file_io_runtime', 'SDmgr'):
        for ext in ('.h', '.cpp'):
            shutil.copy(FIRMWARE / (name + ext), BUILD)
    shutil.copytree(HERE / 'stubs', BUILD, dirs_exist_ok=True)
    flags = ['-std=gnu++17', '-O1', '-w', '-DENABLE_ARDUINO_FEATURES=0', '-DENABLE_ARDUINO_SERIAL=0',
             '-DENABLE_ARDUINO_STRING=0', '-DUSE_BLOCK_DEVICE_INTERFACE=1', '-DSDFAT_FILE_TYPE=3',
             '-include', 'host.h', '-I', str(BUILD), '-I', str(sdfat)]
    sources = [p for d in ('common', 'FatLib', 'ExFatLib', 'FsLib') for p in (sdfat / d).glob('*.cpp')]
    sources += [BUILD / 'file_io_handles.cpp', BUILD / 'file_io_runtime.cpp', BUILD / 'SDmgr.cpp',
                HERE / 'open_file_test.cpp']

    def compile_one(source):
        out = BUILD / (source.stem + '.o')
        return out, subprocess.run([gpp, *flags, '-c', str(source), '-o', str(out)], capture_output=True, text=True)

    with ThreadPoolExecutor(8) as pool:
        results = list(pool.map(compile_one, sources))
    for out, run in results:
        if run.returncode:
            sys.exit(run.stderr[:4000])
    exe = BUILD / 'open_file_test.exe'
    subprocess.run([gpp, *[str(out) for out, _ in results], '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)


if __name__ == '__main__':
    main()
