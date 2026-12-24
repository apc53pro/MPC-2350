"""Compare NARMCC instruction families with GCC Cortex-M33 -O2 output.

GCC is a development oracle only.  NARMCC remains self-contained and does not
invoke GCC when compiling user programs.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent
EXAMPLES = ROOT / "examples" if (ROOT / "examples" / "narmcc_language_test.tc").exists() else ROOT


def run(command: list[str]) -> str:
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True)
    if result.returncode:
        raise SystemExit(
            f"command failed ({result.returncode}): {' '.join(command)}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout


def require_mnemonics(name: str, assembly: str, mnemonics: list[str]) -> None:
    missing = [mnemonic for mnemonic in mnemonics if mnemonic not in assembly]
    if missing:
        raise AssertionError(f"{name} is missing expected instruction families: {', '.join(missing)}")


def require_any(name: str, assembly: str, alternatives: list[str]) -> None:
    if not any(mnemonic in assembly for mnemonic in alternatives):
        raise AssertionError(f"{name} is missing every alternative: {', '.join(alternatives)}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gcc", default=shutil.which("arm-none-eabi-gcc"))
    parser.add_argument("--objdump", default=shutil.which("arm-none-eabi-objdump"))
    parser.add_argument("--narmcc", type=Path, default=ROOT / "narmcc.exe")
    args = parser.parse_args()
    if not args.gcc or not args.objdump:
        raise SystemExit("pass --gcc and --objdump, or put the Arm GNU tools on PATH")

    with tempfile.TemporaryDirectory(prefix="narmcc-gcc-oracle-") as temp_text:
        temp = Path(temp_text)
        gcc_object = temp / "gcc-reference.o"
        run([
            args.gcc,
            "-mcpu=cortex-m33",
            "-mthumb",
            "-mfpu=fpv5-sp-d16",
            "-mfloat-abi=softfp",
            "-O2",
            "-c",
            str(ROOT / "narmcc_gcc_reference.c"),
            "-o",
            str(gcc_object),
        ])
        gcc_assembly = run([args.objdump, "-d", str(gcc_object)])
        require_mnemonics(
            "GCC reference",
            gcc_assembly,
            [
                "ldrsb", "ldrb", "ldrsh", "ldrh", "strb", "strh",
                "sdiv", "udiv", "mls", "lsl", "lsr", "cmp",
                "bfi", "sbfx",
                "vdiv.f32", "vcvt.f32.s32",
            ],
        )
        require_any("GCC unsigned bit-field extract", gcc_assembly, ["ubfx", "and.w"])
        require_any("GCC floating multiply/add", gcc_assembly, ["vfma.f32", "vmla.f32", "vmul.f32"])

        narm_image = temp / "language.narm"
        narm_text = temp / "language.text.bin"
        run([
            str(args.narmcc.resolve()),
            str(EXAMPLES / "narmcc_language_test.tc"),
            "-I",
            str(ROOT),
            "-o",
            str(narm_image),
            "--text-out",
            str(narm_text),
        ])
        narm_assembly = run([
            args.objdump,
            "-D",
            "-b",
            "binary",
            "-marm",
            "-Mforce-thumb",
            str(narm_text),
        ])
        require_mnemonics(
            "NARMCC output",
            narm_assembly,
            [
                "ldrsb", "ldrb", "ldrh", "strb", "strh",
                "sdiv", "udiv", "mls", "lsl", "lsr", "cmp",
                "bfi", "ubfx", "sbfx",
                "vadd.f32", "vmul.f32", "vcvt.f32.s32",
            ],
        )

    print("narmcc_gcc_oracle: GCC and NARMCC use the expected Cortex-M33 instruction families")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
