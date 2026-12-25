# Nano GPU services for NARM

Firmware API 1.22 exposes Nano GPU interface 2.0 at `0x0500` with capability
bit 6. It speaks GPU protocol 0.4, whose draw records take 12 to 104 bytes.
Programs built for interface 1.x send records this GPU rejects, so they no
longer load: rebuild them. NARMCC records the firmware and capability requirements automatically.
Include `narm.tch` with the updated compiler for the [GPU declarations](sdk/narm_gpu.tch).

`narm_gpu_submit(command, args, arg_words)` takes a four-byte-aligned array of
32-bit native arguments. Encode a program pointer as `(unsigned)pointer` in an
argument word. The runtime checks the argument array and each byte buffer
against the program's data or stack allocation. Calls require an active,
focused process with the GPU capability.

| NARMCC built-in | Arguments in order | On success |
| --- | --- | --- |
| `narm_gpu_get_caps` | output pointer | Writes 64 capability bytes. |
| `narm_gpu_get_status` | output pointer | Writes an ordered, coherent 64-byte core status snapshot. |
| `narm_gpu_write_heap` | GPU address, source pointer, byte count | Queues 1–956 bytes of decoded upload data. The GPU stores them when every earlier pass has finished. |
| `narm_gpu_write_heap_during_pass` | GPU address, source pointer, byte count | The same, but the GPU stores them at once, even while a pass draws. The program promises that no submitted, unfinished pass reads those bytes. |
| `narm_gpu_submit_pass` | GPU address of 32-byte pass descriptor | Queues a pass and its tile lists. |
| `narm_gpu_copy_rect` | pointer to `NarmGpuCopy` | Queues a framebuffer or heap image copy to the writable back buffer. The firmware clips it to the source and the screen (the GPU no longer clips) and sends nothing when no pixel remains. |
| `narm_gpu_fence` | caller token | Waits for earlier commands and their SDRAM writes. |
| `narm_gpu_present` | writable back buffer ID, caller token | Waits for the swap at vertical blank. |
| `narm_gpu_read_memory` | GPU address, byte count, output pointer | Reads 1–512 bytes after earlier commands. |
| `narm_gpu_back_target` | none | Returns the writable physical color buffer ID, 0 or 1. |
| `narm_gpu_encode_pass` | output pointer, target, flags, clear RGB565, clear D24, GPU table address | Encodes a 32-byte descriptor in CPU memory. |
| `narm_gpu_encode_tile` | output pointer, GPU list address, reference count | Encodes an 8-byte tile entry in CPU memory. Use 0, 0 for an empty tile. |
| `narm_gpu_link_status` | output pointer | Reads the 64-byte sideband bank, including link flags and fault codes, even after a packet fault. |
| `narm_gpu_abort` | none | Quiesces the link and resumes with a new epoch while preserving scanout. |
| `narm_gpu_reset` | none | Hard-resets GPU state and restores firmware terminal assets. |
| `narm_gpu_frame_ready` | none | Returns 1 when earlier commands and any async swap have completed, or 0 while busy. |
| `narm_gpu_try_present` | writable back buffer ID, caller token | Returns 1 when queued or 0 while busy. Completion is asynchronous. |

Two commands have no named built-in; call them with `narm_gpu_submit()`.
`NARM_GPU_PRESENT_BEGIN` (`0x0109`, arguments: writable back buffer ID and
caller token) sends PRESENT without reading its reply. Until the reply is
read, both `WRITE_HEAP` commands and `SUBMIT_PASS` go out at once, and any other command
reads the reply first. `NARM_GPU_PRESENT_END` (`0x010A`, no arguments) reads
the reply, waiting for the swap; it does nothing when none is open. The draw
SDK uses them in `gpu_draw_submit_frame()`.

Other successful calls return 0. Errors are `-1` unknown command, `-2` invalid
arguments, `-3` missing capability, `-4` lack of display focus or pending
asynchronous presentation, and `-5` GPU
offline or transport/protocol failure. A queued pass can fault later while
the GPU reads its records. Use a fence to establish that those operations
completed, and stop submitting if the fence reports a device failure.

Allocate app graphics data in `0x280000..0x7fffff`. Firmware reserves the
lower GPU heap for the terminal font and UI. Readback can inspect valid
GPU SDRAM ranges, including color and depth attachments. The graphics heap
and display attachments are shared among trusted foreground programs. On
focus regain, query the current back target and restore any graphics data and
attachment contents your program needs.

The N20K-SYS-0.4 driver generates packet headers, sequence numbers and upload
encoding, and checks reply headers, epochs, status and tokens. Use
[GPU_CONTROL.md](https://github.com/apc53pro/Nano-20K-GPU/blob/main/GPU_DOCUMENTATION/GPU_CONTROL.md)
for capability and status layouts, passes, draw records, tile lists,
textures, and copy arguments. The firmware builders serialize pass and tile
entries. Draw records are little-endian words the program writes itself, with
the macros in `sdk/narm_gpu.tch`.
The program prepares geometry in screen space, bins each record into ordered
tile lists and uploads its batches. A tile-list entry is
`NARM_GPU_REFERENCE(address, words)`: it carries the record's length, so
records have no fixed size and pack one after the other.

| Record | Words | Bytes |
| --- | ---: | ---: |
| Rectangle, line | 3 | 12 |
| Sprite | 5 | 20 |
| Flat triangle, without / with depth | 4 / 7 | 16 / 28 |
| Two flat triangles in one strip, without / with depth | 5 / 9 | 20 / 36 |
| Textured triangle with depth | 17 | 68 |
| Two textured triangles in one strip, with depth | 18 | 72 |

A scissor adds 2 words, a color key or an unusual pitch 1, corner colors one
per corner, and blending or added color 1; 26 words is the longest.

The effects word (`NARM_GPU_EFFECTS(added, opacity, blend)`) follows the
points when the second point has `NARM_GPU_POINT_EFFECTS`. It needs a GPU
image whose capability feature mask has `NARM_GPU_FEATURE_EFFECTS` (bit 9);
an older image faults the pass on it.

**Uploading while the GPU draws.** Keep two copies of the per-frame area
(pass, table, lists, records) and fill them in turn. The one the GPU is not
reading takes `narm_gpu_write_heap_during_pass()` uploads for the next frame,
so sending and drawing overlap. Use the ordinary upload for memory that a
submitted pass may still read, such as changed texture rows.

Use CLEAR to initialize a back buffer or LOAD to retain valid
contents. Passes that never test depth should clear and DISCARD it (load
flags bit2): the GPU then moves no depth through SDRAM, and a LOAD-color pass
skips every tile without draws. Depth LOAD after a DISCARD requires a pass
that clears and stores depth first.
Load flags bit3 (SKIP) leaves every tile without references untouched, even
in a CLEAR pass, and requires valid target color.

`sdk/narm_gpu_draw.tch` uses these flags itself. It tracks, per color buffer,
the tiles that may differ from the clear color; after the first full clear of
each buffer, a cleared frame is a SKIP pass over only the tiles drawn now or
drawn there before (stale tiles get an empty-rectangle marker record). A frame
split into several passes stores depth only between passes that need it, and
the last pass discards it. Once a pass has stored depth, every later pass of
the frame but the last stores it again, even without depth-tested records:
discarding loaded depth would make the next pass's depth LOAD fault the GPU
(`tests/gpu/check_draw_sdk_depth_passes.py` checks this). Flushes no longer fence: the GPU executes commands
in order. For the software model's asynchronous loop below, build a frame, call
`gpu_draw_submit()`, then call `gpu_draw_try_present()` on later iterations
until it returns 1, and call `gpu_draw_ready()` until it returns 1 before the
next frame's GPU work. Make no other GPU call while a presentation is pending.
Call `gpu_draw_invalidate_assets()` on `NARM_EVENT_FOCUS_GAINED`.
Keep active heap resources immutable until execution completes. After abort,
reupload interrupted resources and clear invalid attachments before use.
After hard reset, rebuild all application resources.

## Required GPU asset residency

**Cache textures, fonts, glyphs, sprites, icons and image tiles in GPU VRAM.
Never upload an unchanged asset again just because a new frame or pass starts.**
Use a stable GPU address and keep residency separate from frame records and tile
lists. When text, cursor position, or camera state changes, update the draw
records and reuse the asset addresses. Stream missing image tiles on demand and
upload only dirty ranges of genuinely dynamic images.

Upload when an asset is new, its pixel data changes, or its VRAM copy is
invalid. App allocations share a heap, so invalidate them when another app
may have overwritten it or a hard reset cleared the session. After abort,
invalidate any interrupted writes. Wait for the previous users to finish
before reclaiming an allocation. Check a warmed frame trace for zero
`WRITE_HEAP` bytes to unchanged asset ranges.

## Keep the NARM frame loop running

Keep processing input and preparing the next frame while the GPU renders.
On the Tang Nano 20K board, finish swaps with blocking
`narm_gpu_present(target, token)`. MMBasic submits its pass first, then
finishes the swap at a later service point.

`sdk/narm_gpu_draw.tch` provides this pattern for 3D programs.
`demo_3d_engine9` is the reference:

```c
while (running) {
    update_scene();
    draw_frame();                     // gpu_draw_clear() and draws, CPU only
    if (!gpu_draw_prepare_frame()     // binning and tile tables, CPU only
        || !gpu_draw_submit_frame())  // present the previous frame, then send
        handle_fault();               // this frame's uploads and pass; no wait
}
```

Drawing stages records in CPU memory, and `gpu_draw_prepare_frame()` bins
them without sending anything to the GPU, so both overlap the previous
frame's rendering. It prepares a clearing frame early. An incremental frame
copies tiles into a buffer still on screen, so it is prepared after the
present. The display runs one frame behind the simulation.

`gpu_draw_submit_frame()` presents the frame it submitted last time with
`NARM_GPU_PRESENT_BEGIN`: the PRESENT goes out without waiting for its reply,
followed at once by this frame's uploads and pass. An FPGA image with
overlapped PRESENT runs those uploads while it waits for vertical blank and
starts the pass at the swap, so the uploads cost no render time. The SDK
alternates between two frame banks and marks these uploads, so they also run
while the previous pass still draws. The reply is read by the next SDK call
that needs one, or by `gpu_draw_present_end()` (both block until the swap).
Calling `gpu_draw_present_submitted()` before
`gpu_draw_submit_frame()`, the earlier loop, still works without overlap.

A pass flushed mid-frame (a full record buffer), or a call to
`gpu_draw_present()`, presents the pending frame first.
`gpu_draw_invalidate_assets()` drops it.
`programs/demo_3d_engine9/tests/frame_pipeline_test.c` checks these rules
against a mock GPU, including the overlapped present and its fallback.

`gpu_draw_vertex_triangle()` drops zero-area triangles, and back faces when
`cull` is set, before binning. The GPU would drop them anyway, but each one
would still cost an upload and a record fetch and setup in every tile its
bounds touch.

Binning keeps a triangle that spans several tiles only in the tiles the GPU's
own tile test can pass: every edge, at the tile window's pixel center where
it is largest, is not negative. A bounding box holds many tiles a triangle
never touches (a diagonal sliver's is the whole screen), and each such
reference would cost the GPU a list entry, a record fetch and the start of
setup before it rejects it. In DRIVE LAB frames this removes 16–19% of the
triangle references and leaves every frame pixel-identical, for about 100k
more Thumb instructions of binning per frame. A triangle within one tile
keeps its tile. `tests/gpu/check_draw_sdk_binning.py` checks that no
reference is wasted and no covered tile is missed.

Triangles of a fan, drawn one after the other as `(a, b, c)` and `(a, c, d)`
in the same state, share one strip record when their outline is convex: a
quad costs 20 bytes instead of 32 (36 instead of 56 with depth) and half the
references. The pixels do not change. Draw quads that way.

The SDK tests replay their commands through the GPU oracle, which must speak
the firmware's protocol 0.4: pass `--gpu` a Nano-20K-GPU checkout of that
version with its oracle built.

## Draw SDK calls

`sdk/narm_gpu_draw.tch` covers every drawing feature of the GPU. Draw calls
only stage records in CPU memory; they reach the GPU at a flush, a copy or a
present. Coordinates are screen pixels (0..639, 0..479) unless noted; colors
are `0xBBGGRR`; a `key` is the RGB565 value drawn as transparent, or
`GPU_DRAW_NO_KEY`. The calls that return `int` return 1 when something was
queued.

| Call | Draws |
| --- | --- |
| `gpu_draw_clear(rgb)` | Starts a frame cleared to `rgb`. |
| `gpu_draw_rect(x0, y0, x1, y1, rgb)` | A flat rectangle; inclusive corners. |
| `gpu_draw_line(x0, y0, x1, y1, rgb)` | A flat line, clipped to the screen. |
| `gpu_draw_mask(x, y, w, h, mask, scale, rgb)` | A 1-bit mask such as a glyph, in one color, at an integer scale; cached in VRAM. |
| `gpu_draw_vertex_triangle(...)` | A flat triangle the GPU sets up: Q4 vertices, D24×256 depths, optional culling. |
| `gpu_draw_triangle(...)` | In `narm_gpu_triangle.tch`: flat, or Gouraud with depth, on whole-pixel vertices. |
| `gpu_draw_triangle_ex(a, b, c, flags, shade, rgb, texture, addressing, key)` | Any triangle: flat, Gouraud, or textured (replace, × `rgb`, × vertex colors), with perspective, clamp/repeat, color key, depth and culling. Subpixel vertices may lie off screen; the SDK clips them. |
| `gpu_draw_sprite(image, x, y, key)` | An image at 1:1. |
| `gpu_draw_sprite_part(image, sx, sy, w, h, x, y, key)` | Part of an image (a sprite sheet cell) at 1:1. |
| `gpu_draw_sprite_ex(image, cx, cy, angle, scale_x, scale_y, key, rgb)` | An image scaled (negative scales flip), rotated clockwise by `angle` radians about its center at `(cx, cy)`, tinted by `rgb` (`0xFFFFFF` = none). |
| `gpu_draw_sprite_transform(image, sx, sy, w, h, cx, cy, angle, scale_x, scale_y, key, rgb)` | The same for part of an image. |
| `gpu_draw_blit(image, sx, sy, w, h, x, y)` | A raw copy of image pixels, without key or depth. |
| `gpu_draw_copy_screen(sx, sy, w, h, x, y)` | A copy from the frame on screen into the new one, for scrolling. |

`gpu_draw_triangle_ex()` takes three `struct GpuDrawVertex`: `x`, `y` in Q4
(pixels × 16, pixel centers at 16x+8), `z` as D24 code × 256, `rgb` for the
Gouraud modes, `u`, `v` in texels and the perspective weight `q` = 1/w
(1.0 for 2D). `flags` combine `NARM_GPU_COLOR_WRITE`, `NARM_GPU_DEPTH_TEST`,
`NARM_GPU_DEPTH_WRITE`, `NARM_GPU_COLOR_KEY` (textured shades only) and
`GPU_DRAW_CULL` (drop counterclockwise triangles). Within one triangle the
weights may differ by up to 64 times. The GPU sets up untextured triangles
from their corners; for textured ones the SDK sends the texture planes.

Transformed sprites are two textured triangles, in one 60-byte strip when
their corners snap to a parallelogram on screen and in two records otherwise.
The GPU walks their bounding boxes per tile.
Sampling is nearest-texel; there is no filtering. A transformed part of a
sprite sheet can show its neighbors' edge texels, so leave one texel of
border around each cell. The identity transform matches `gpu_draw_sprite()`
exactly.

Drawing state applies to every later call, across frames, until changed:

| Call | Effect |
| --- | --- |
| `gpu_draw_set_clip(x, y, w, h)`, `gpu_draw_reset_clip()` | Draws and copies change only that rectangle. Records are also binned only to its tiles. |
| `gpu_draw_set_depth_function(f)` | `NARM_GPU_DEPTH_LESS` (the default), `_LEQUAL` (for coplanar overlays) or `_ALWAYS`, for every depth-tested draw. |
| `gpu_draw_set_blend(mode, opacity)` | How draws mix with the pixels already drawn: `NARM_GPU_BLEND_REPLACE` (solid, the default), `_OPACITY`, `_ADDITIVE` or `_DARKEN`. `opacity` is 0..16. |
| `gpu_draw_set_added_color(rgb)` | The color textured triangles with vertex colors add, by each vertex's amount. 0 (the default) adds nothing. |
| `gpu_draw_set_2d_depth(flags, depth)` | Depth test and/or write, with one D24 depth, for rectangles, lines, masks and sprites. `flags` 0 (the default) turns it off. |

**Blending** works for every draw but copies: rectangles, lines, masks,
sprites and triangles, with or without key and depth. Per RGB565 channel:

| Mode | Result | For |
| --- | --- | --- |
| `NARM_GPU_BLEND_OPACITY` | new × opacity/16 + old × (1 − opacity/16) | water, glass, fades, smoke |
| `NARM_GPU_BLEND_ADDITIVE` | old + new × opacity/16, up to full | glows, fire, lights |
| `NARM_GPU_BLEND_DARKEN` | old × new; opacity is ignored | shadows, tinted glass |

```c
draw_world();                                      // solid things first
gpu_draw_set_blend(NARM_GPU_BLEND_OPACITY, 9);     // then back to front,
gpu_draw_triangle_ex(&a, &b, &c, NARM_GPU_COLOR_WRITE | NARM_GPU_DEPTH_TEST,
                     NARM_GPU_SHADE_TEXTURE_REPLACE, 0, &water, 0, 0); // no depth write
gpu_draw_set_blend(NARM_GPU_BLEND_REPLACE, 0);     // solid again
```

Turn it off when done: like the other state, it stays for later frames. In an
incremental frame (without `gpu_draw_clear()`) a blended draw mixes with what
the last frame left there, so redraw what is below it first. A blended draw
costs 4 bytes more than a solid one.

**Added color and fog.** For `NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE`, bits
31:24 of a vertex `rgb` are how much of the added color it gets, 0..255:
texture × vertex color + added color × amount/255, up to full, then blending.
Texture × vertex color alone can only darken. For distance fog, set the fog
color once and give each vertex `gpu_draw_fog(rgb, fog)`, with `fog` from 0
(none) to 255 (only fog):

```c
gpu_draw_set_added_color(0xC0B0A0u);
a.rgb = gpu_draw_fog(light_a, fog_a);              // the same for b and c
gpu_draw_triangle_ex(&a, &b, &c, flags, NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE,
                     0, &wall, 0, 0);
```

Other draws ignore the amounts. An untextured triangle needs none: put the
final color in its vertices.

**Images.** `struct GpuDrawImage` is an RGB565 image resident in VRAM, used
by sprites, textures and blits:

- `gpu_draw_image_create(&image, pixels, w, h)` (each 1..1024) allocates a
  stable VRAM address. The program keeps `pixels` (`w*h` values, row by
  row) in memory. Nothing uploads yet.
- The first draw uploads it. Later frames upload nothing.
- `gpu_draw_image_changed(&image, y, rows)` marks changed rows; only those
  upload, on the next use.
- `gpu_draw_invalidate_assets()` (on `NARM_EVENT_FOCUS_GAINED`) makes every
  image upload again on its next use, at the same address.
- `gpu_draw_free_images()` waits for the GPU to finish with them and
  releases all images, for example between levels.

The SDK pads each image to a power-of-two texture and repeats its last row
and column into the padding, so scaled and rotated sprites sample the edge
just past it. `NARM_GPU_U_REPEAT` and `_V_REPEAT` need a power-of-two size on
their axis. Images live in `GD_IMAGE_BASE..GD_IMAGE_END`, by default
`0x3F0000..0x7FFF00` (after a full 1024-entry mask cache). A program that
puts its own data in the heap defines these two before including the SDK, so
the ranges do not overlap.

**Copies.** A copy is a separate GPU command. `gpu_draw_blit()` and
`gpu_draw_copy_screen()` therefore first submit the draws staged so far as a
pass: those stay below the copy, and later draws go on top. Use them for a few
large images per frame; draw many small images as sprites, which share one
pass.

The texture planes use exact integer cross products and binary32 arithmetic,
with exact 64-bit gradients for slivers. Define `GD_EXACT_SETUP` for the
exact gradients always.

`programs/neon_drive/neon_drive.tc` (built as `programs/neon_drive.narm`) is a
synthwave demo that uses every one of these calls in a single scene; its
header comment maps each element to the call it shows.
`programs/neon_drive/check_neon_drive.py` renders its frames through the
oracle. It also checks that after the first frame only the plasma texture's
changed rows upload again.

`programs/gpu_effects/gpu_effects.tc` (built as `programs/gpu_effects.narm`) shows
blending, added color and fog in a flooded hall, with a key to switch each one
off. It also draws a strip of test colors, reads it back from GPU memory and
reports PASS or the first wrong patch, so it checks the effects on the board.
`programs/gpu_effects/check_gpu_effects.py` renders it on the PC.

`tests/gpu/check_draw_sdk.py` checks all of these calls. It runs a NARM
program under Unicorn and replays its GPU commands through the firmware
client and the Nano GPU oracle. It then compares 139,950 pixels across 8
frames with images it computes independently, and checks each frame's image
uploads:

```bash
PYTHONPATH=build/mmbasic-gpu/python python tests/gpu/check_draw_sdk.py --gpu ../../Tang_Nano_20K_GPU/Nano-20K-GPU
```

`tests/gpu/check_draw_sdk_effects.py`, run the same way, checks blending,
added color and fog. The clocked GPU model does not implement them, so it
decodes the records with the GPU's own decoder and draws them with its
reference renderer, then compares every pixel with the formulas. Its `--gpu`
checkout must support the effects word.

The async sequence below is exercised by the software model. The board
still reports intermittent failures with this sequence.

1. Update input, simulation and CPU-side frame preparation each iteration.
2. Call `narm_gpu_frame_ready()`. On 0, continue the application loop. On a
   negative return, stop GPU submissions and handle the fault. On 1, the
   previous work has retired and any pending swap has been acknowledged.
3. Get the current back target before submitting render work. Retain the
   target and frame state until it is ready to present. While that work is
   running, keep updating input and simulation.
4. Call `narm_gpu_try_present(target, token)` for the completed frame. On 1,
   remember that it is queued. Poll `narm_gpu_frame_ready()` on a later
   iteration before getting the next back target. On 0, retain the completed
   frame and retry on a later iteration.

Each readiness poll samples sideband state and drains a completed swap
reply if present. It does not wait for a draw or for vertical blank. Large
uploads can still wait for host FIFO space. For latency-sensitive streaming,
schedule one packet per ready poll and use up to
`NARM_GPU_FRAME_UPLOAD_BYTES` (216) per upload so even its worst-case encoding
fits the empty RX FIFO.

[narm_gpu_smoke.tc](tests/gpu/narm_gpu_smoke.tc) exercises the raw packet commands.
It displays a blue screen with a red square for three seconds before returning
to the terminal. Apply the [NARMCC source patch](sdk/narmcc-gpu.patch) once
to a clean pre-GPU copy of `Compiler_For_NARM`. These commands start in the
firmware directory and use the MSYS2 UCRT64 C++ compiler:

```powershell
$env:PATH = 'C:/msys64/ucrt64/bin;' + $env:PATH
$compilerPatch = (Resolve-Path sdk/narmcc-gpu.patch).Path
Push-Location ../Compiler_For_NARM
git apply --check --ignore-space-change $compilerPatch
if ($LASTEXITCODE -ne 0) { throw "Compiler patch check failed" }
git apply --ignore-space-change $compilerPatch
if ($LASTEXITCODE -ne 0) { throw "Compiler patch failed" }
.\build_narmcc.ps1
Pop-Location
Copy-Item sdk/narm_gpu.tch ../Compiler_For_NARM/narm_gpu.tch
& ../Compiler_For_NARM/narmcc.exe tests/gpu/narm_gpu_smoke.tc `
  -I ../Compiler_For_NARM -I sdk -o build/narm_gpu_smoke.narm
```

Run the resulting image as a foreground NARM task. Exit status 0 confirms the
expected command results and readback. The firmware terminal redraws its own
contents after the task exits.
