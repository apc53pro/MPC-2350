import importlib.util, sys, shlex
from pathlib import Path
ROOT = Path(r"C:/Users/enzob/OneDrive/Documentos/Tang_Nano_20K_GPU/Nano-20K-GPU")
spec = importlib.util.spec_from_file_location("gpurtl", ROOT / "scripts/gpu-rtl.py"); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
build = Path(sys.argv[1]); build.mkdir(parents=True, exist_ok=True)
verilator, cflags, ldflags, sdl = m.preflight(build, headless_only=True)
cflags += ["-DNANO_GPU_BOARD_PROFILE=1"]
m.run([sys.executable, str(ROOT / "scripts/rtl-generate-rom.py"), str(build / "seed_rom.v")])
rtl = [ROOT / "rtl/uv_mult.v", build / "seed_rom.v", ROOT / "rtl/uv_pipeline.v"] + sorted((ROOT / "rtl/gpu").glob("*.sv"))
cpp = [ROOT / "reference/src" / (n + ".cpp") for n in ("setup", "renderer", "demo", "hw_protocol")]
cpp += [Path(__file__).resolve().parent / "replay_main.cpp", ROOT / "reference/rtl/sdram_model.cpp"]
cmd = verilator + ["--cc", "--exe", "--build", "-j", "4", "--trace", "--assert", "--top-module", "nano_gpu_core", "--prefix", "Vnano_gpu_core",
    "--Mdir", (build / "obj").as_posix(), "-Wno-fatal", "-CFLAGS", shlex.join(cflags), "-o", (build / "rtl-replay.exe").as_posix(),
    "-GCORE_HZ=50400000", "-GPIXEL_DIVIDER=2", "-GEXTERNAL_PIXEL_TICK=1", "-GREFRESH_INTERVAL=787", "-GHOST_DIVIDER_METADATA=0"]
cmd += [p.as_posix() for p in rtl + cpp]
m.run(cmd, build / "build.log")
print("built", build / "rtl-replay.exe")
