"""Run firmware GPU client checks and optional standalone focus handoff checks."""
import argparse
import os
from pathlib import Path
import subprocess

firmware = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--gpu", type=Path, help="Nano-20K-GPU checkout for the full suite")
parser.add_argument("--compiler", default="g++")
parser.add_argument("--handoff-only", action="store_true", help="run the focus handoff check without the GPU oracle")
args = parser.parse_args()
if not args.handoff_only and args.gpu is None:
    parser.error("--gpu is required for the full suite")

build = firmware / "build/gpu-client-tests"
build.mkdir(parents=True, exist_ok=True)
handoff_exe = build / ("gpu-handoff-tests.exe" if os.name == "nt" else "gpu-handoff-tests")
subprocess.run([args.compiler, "-static", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", str(firmware), str(firmware / "tests/gpu/gpu_handoff_test.cpp"),
                str(firmware / "nano_gpu.cpp"), str(firmware / "font.cpp"),
                "-o", str(handoff_exe)], check=True)
subprocess.run([str(handoff_exe)], check=True)
if args.handoff_only:
    raise SystemExit(0)

gpu = args.gpu.resolve()
objects = ["setup", "renderer", "hw_mult18x18", "hw_bsram", "hw_tile_pipeline",
           "hw_perspective", "hw_texture", "hw_walker2d", "hw_blit", "hw_sdram",
           "hw_host_link", "hw_scanout", "hw_protocol", "hw_system_copy", "hw_system",
           "hw_reciprocal", "hw_fragment_pipeline"]
exe = build / ("gpu-client-tests.exe" if os.name == "nt" else "gpu-client-tests")
gpio_exe = build / ("gpio-fault-tests.exe" if os.name == "nt" else "gpio-fault-tests")
native_exe = build / ("native-gpu-api-tests.exe" if os.name == "nt" else "native-gpu-api-tests")
subprocess.run([args.compiler, "-static", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", str(firmware), str(firmware / "tests/gpu/native_gpu_api_test.cpp"),
                "-o", str(native_exe)], check=True)
subprocess.run([str(native_exe)], check=True)
subprocess.run([args.compiler, "-static", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", str(firmware / "tests/gpu/mock"), "-I", str(firmware),
                str(firmware / "tests/gpu/gpio_fault_test.cpp"),
                str(firmware / "nano_gpu.cpp"), str(firmware / "font.cpp"),
                "-o", str(gpio_exe)], check=True)
subprocess.run([str(gpio_exe)], check=True)
subprocess.run([args.compiler, "-static", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", str(firmware), "-I", str(gpu / "reference/include"),
                str(firmware / "tests/gpu/nano_gpu_test.cpp"),
                str(firmware / "nano_gpu.cpp"), str(firmware / "font.cpp"),
                *(str(gpu / "build" / (obj + ".o")) for obj in objects),
                "-o", str(exe)], check=True)
subprocess.run([str(exe)], check=True)
