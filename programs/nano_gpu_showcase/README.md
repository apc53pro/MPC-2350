# Orbital Forge

Orbital Forge is a 640 × 480 HDMI demo for the MPC-2350 and Tang Nano 20K GPU.
The three chapters advance automatically every 16 seconds. The program
generates its art at launch and needs only one file on the SD card.

## Run

Copy `orbital_forge.narm` to the MPC-2350 SD card and launch it from File
Manager in foreground mode. Use the current NARM GPU SDK firmware (API 1.19,
GPU interface 1.1, including PRESENT_BEGIN and PRESENT_END) and the Nano GPU
image with GPU vertex setup, SKIP, depth DISCARD, and overlapped PRESENT.

| Key | Action |
| --- | --- |
| Left / Right | Previous / next chapter |
| Space | Pause or resume |
| R | Restart at Interceptor |
| Esc | Exit to the system |

## What runs on the GPU

| Chapter | Visible work |
| --- | --- |
| Interceptor | A banking spacecraft uses compact 64-byte GPU-setup triangles, face culling, D24 occlusion, and a Gouraud canopy and exhaust. A resident RGB565 sprite supplies the ringed planet. |
| Reactor | A rotating crystal combines perspective-correct texture replacement, flat modulation, and Gouraud modulation. The panels exercise independent clamp and repeat modes. A keyed energy layer reveals the surfaces beneath it. |
| Vector Gate | The tunnel uses hardware lines and rectangles. The scene scissor clips the outer rings and moving keyed RGB565 sprites at the viewport edge. |

The RP2350 transforms geometry and bins records. The GPU rasterizes the
scene, samples VRAM, and drives scanout. The NARM SDK pipelines frame uploads
and PRESENT, using SKIP on warmed color buffers and discarding depth at the
end of each frame. Text, textures, and sprites stay at stable VRAM addresses.
The app reacquires them on a display-focus change that can transfer ownership
of the heap.

Before showing the first frame, the program checks GPU capabilities and
status. An offscreen probe exercises color LOAD, depth-only writes, D24
STORE/LOAD/DISCARD, the LESS/LEQUAL/ALWAYS comparisons, clipped heap-to-back
copies, front-to-back copies, and overlapping copies within the back buffer.
It fences the work and compares readback against expected values.

## Build

Use the GPU-enabled NARMCC and the current firmware SDK. From the firmware
root in PowerShell:

```powershell
./programs/nano_gpu_showcase/build.ps1
```

Pass `-Compiler C:/path/to/narmcc.exe` for a compiler outside the adjacent
`Compiler_For_NARM` checkout. The script writes `orbital_forge.narm` beside
the source.

If the program returns to the system before the show starts, the NARM exit
status identifies the failing stage. Code 19 is an asset upload failure and
20 is a frame submission or presentation failure. Codes 31–42 identify
the offscreen checks named in `showcase_probe.tch`.

## Verification

The compiled Thumb program ran through the full chapter loop in emulation.
Nine frames from that binary replayed through the source-matched GPU RTL
at the board core and pixel clock profile. All 11 probe readbacks matched,
and the RTL replay recorded zero faults and zero scanout underflows. The
capture also confirmed zero asset uploads after warming the cache until
focus changed. Physical-board timing and frame rate still need a board run.
