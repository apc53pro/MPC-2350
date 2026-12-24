"""Regression tests for NARMCC's optimizing backend (-O1..-O3).

Runs every program in ir_tests/ and benchmarks/ at -O0..-O3, with and
without --preemptive, in Unicorn and requires the same main() result as
arm-none-eabi-gcc -O1 -fwrapv.  Optionally follows with a differential fuzz
run (narmcc_fuzz.py).  Requires unicorn and the Arm GNU toolchain.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import narmcc_gcc_benchmark as bench  # noqa: E402


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "narmcc.exe")
    parser.add_argument("--arm-bin", type=Path, default=bench.DEFAULT_ARM)
    parser.add_argument("--fuzz", type=int, default=0, help="Also run N random differential programs")
    args = parser.parse_args()
    objdump = bench.tool(args.arm_bin, "objdump")
    programs = sorted((ROOT / "ir_tests").glob("*.c")) + sorted((ROOT / "benchmarks").glob("*.c"))
    failures = 0
    with tempfile.TemporaryDirectory(prefix="narmcc-ir-tests-") as temp:
        work = Path(temp)
        for program in programs:
            expected = bench.run_gcc(args.arm_bin, program, ["-O1", "-fwrapv"], work, objdump, count=False)[0]
            results = []
            for flags in ([], ["--preemptive"]):
                bench.NARMCC_FLAGS[:] = flags
                for level in range(4):
                    try:
                        got = bench.run_narmcc(args.compiler.resolve(), program, level, work, objdump, count=False)[0]
                        ok = got == expected
                    except Exception as error:  # compile or execution failure
                        ok, got = False, str(error).strip().splitlines()[-1][:80]
                    results.append("ok" if ok else f"{'P' if flags else ''}O{level}:{got}")
                    failures += not ok
            bad = [r for r in results if r != "ok"]
            print(f"{program.parent.name}/{program.name:16s} {'PASS' if not bad else 'FAIL ' + ' '.join(map(str, bad))}")
    bench.NARMCC_FLAGS[:] = []
    if args.fuzz:
        for flags in ("", "--preemptive"):
            result = subprocess.run([sys.executable, str(ROOT / "narmcc_fuzz.py"), "--compiler", str(args.compiler),
                                     "--count", str(args.fuzz), "--levels", "1,2,3", f"--narmcc-flags={flags}"],
                                    capture_output=True, text=True)
            print(f"fuzz {flags or '(cooperative)'}: {result.stdout.strip().splitlines()[-1]}")
            failures += result.returncode != 0
    print("NARMCC optimizing backend:", "PASS" if not failures else f"{failures} FAILURES")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
