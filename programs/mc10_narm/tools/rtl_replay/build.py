"""Build the RTL replay.  python build.py BUILD_DIR [--root GPU_CHECKOUT] [--core-hz HZ] [--refresh N]

The defaults are the GPU with compact records (2026-12-24): the 58.5 MHz core of
branch claude/compact-records (worktree build/architecture-development/compact-records,
protocol 0.4). Run the resulting rtl-replay.exe from the same GPU checkout's root."""
import argparse, importlib.util, sys, shlex
from pathlib import Path
ap = argparse.ArgumentParser(); ap.add_argument('build')
# Defaults: the GPU with compact records (58.5 MHz core, protocol 0.4).
ap.add_argument('--root', default=r"C:/Users/enzob/OneDrive/Documentos/Tang_Nano_20K_GPU/Nano-20K-GPU/build/architecture-development/compact-records")
ap.add_argument('--core-hz', type=int, default=58500000); ap.add_argument('--refresh', type=int, default=906)
args = ap.parse_args()
ROOT = Path(args.root)
spec = importlib.util.spec_from_file_location("gpurtl", ROOT / "scripts/gpu-rtl.py"); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
build = Path(args.build); build.mkdir(parents=True, exist_ok=True)
verilator, cflags, ldflags, sdl = m.preflight(build, headless_only=True)
cflags += ["-DNANO_GPU_BOARD_PROFILE=1", f"-DREPLAY_CORE_KHZ={args.core_hz / 1000}", "-I" + ROOT.as_posix()]
m.run([sys.executable, str(ROOT / "scripts/rtl-generate-rom.py"), str(build / "seed_rom.v")])
rtl = [ROOT / "rtl/uv_mult.v", build / "seed_rom.v", ROOT / "rtl/uv_pipeline.v"] + sorted((ROOT / "rtl/gpu").glob("*.sv"))
cpp = [ROOT / "reference/src" / (n + ".cpp") for n in ("setup", "renderer", "demo", "hw_protocol")]
cpp += [Path(__file__).resolve().parent / "replay_main.cpp", ROOT / "reference/rtl/sdram_model.cpp"]
cmd = verilator + ["--cc", "--exe", "--build", "-j", "4", "--trace", "--assert", "--top-module", "nano_gpu_core", "--prefix", "Vnano_gpu_core",
    "--Mdir", (build / "obj").as_posix(), "-Wno-fatal", "-CFLAGS", shlex.join(cflags), "-o", (build / "rtl-replay.exe").as_posix(),
    f"-GCORE_HZ={args.core_hz}", "-GPIXEL_DIVIDER=2", "-GEXTERNAL_PIXEL_TICK=1", f"-GREFRESH_INTERVAL={args.refresh}", "-GHOST_DIVIDER_METADATA=0"]
cmd += [p.as_posix() for p in rtl + cpp]
m.run(cmd, build / "build.log")
print("built", build / "rtl-replay.exe")
