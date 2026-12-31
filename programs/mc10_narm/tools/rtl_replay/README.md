# GPU pass timing on the RTL

Replays a GPU command trace (from `tools/play_profile/run_play.py --trace` or
`tools/gpu_frame_bench`) through the Nano-20K-GPU Verilator core at the board
profile (by default the 58.5 MHz core of the compact-records worktree, protocol 0.4) and prints every pass's render
time, the preceding upload time and, for the last N passes, raster and state
shares. The GPU repository is used read-only; the build goes to a directory
you choose.

`rtl-replay.exe trace.bin stream CPU_MS early|late frame.raw` sends the frames
overlapped, each spread over CPU_MS, and prints when each reached the screen.
`early` presents right after the frame's pass (since Build 76), `late` just
ahead of the next one's. A slow run: keep to about ten frames.

For the 67.5 MHz GPU with blending, build with `--root <Nano-20K-GPU>
--core-hz 67500000 --refresh 1046`.

From MSYS2 UCRT64 (Verilator needs its Perl):

    python build.py <build_dir>
    cd <Nano-20K-GPU> && <build_dir>/rtl-replay.exe trace.bin 1

Run it from the GPU repository root: the RTL loads its ROM tables by relative
path. `replay_main.cpp` includes `reference/rtl/main.cpp` by absolute path;
adjust it if the repository moves.
