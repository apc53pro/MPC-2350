# FILEMGR 640

FILEMGR is the native NARM file manager for the MPC-2350. It runs at 640Ã—480 on the Nano GPU.
It is built around the mouse, and every action also has a keyboard shortcut.
It browses the internal flash drive and the SD card, runs NARM programs, plays
WAV audio and shows PNG, JPEG, BMP, PPM and PGM images. It can also show a
file's bytes. It needs firmware API 1.18 and a GPU-enabled NARMCC to rebuild.

## Screen

- **Toolbar**: Up, Refresh, New folder, New file, Rename and Delete. Buttons
  highlight under the pointer, and the status bar explains each one with its
  shortcut. Buttons that can't act right now are greyed out.
- **Path bar**: a Flash / SD card switch followed by the current folder as
  clickable segments, for example `SD card > Music > Albums`. Click a segment
  to go there. Long paths keep their last folders and show `...` for the rest.
- **File list**: folders first, then files, sorted by name regardless of case.
  Each row has an icon by type (folder, program, audio, image, text, other)
  and a size. Rows highlight under the pointer. A scrollbar appears when the
  folder has more than 15 items.
- **Details panel**: a large icon, the type, the full name (wrapped), the size
  and action buttons for the selection (Open / Run / Play / View, Show bytes,
  Rename, Delete).
- **Player bar**: play/pause and stop buttons, the track name, its state and a
  seek bar you can click or drag. Time shows as `2:32 / 3:20`.
- **Status bar**: hints for the control under the pointer, results such as
  `Folder created`, errors in red, and the item count.

Names show in their real upper and lower case, in the firmware terminal font.

## Mouse

| Action | Result |
| --- | --- |
| Click a row | Select it |
| Double-click a row | Open a folder, run a program, play a WAV, view an image, otherwise show its bytes |
| Right-click a row | Menu: Open/Run/Play/View, Show bytes, Rename, Delete, New folder, New file, Refresh |
| Right-click empty space | Menu: New folder, New file, Refresh, Up one folder, switch drive |
| Wheel over the list | Scroll three rows (the selection stays) |
| Drag the scrollbar / click its track | Scroll / move one page |
| Click or drag the seek bar | Seek; dragging previews the position and seeks on release |
| Mouse Back button | Close a dialog, viewer or inspector; otherwise go up one folder |
| Image viewer | Drag to pan, wheel to zoom; toolbar `-` `+` `Fit` `1:1` |
| Inspector | Wheel or Previous/Next turn 128-byte pages |

Buttons act when released over the same button. A click outside an open menu
only closes it. Delete always asks for confirmation in a dialog. New folder and
New file open a dialog with a unique default name ("New folder", "New file.txt",
"New file 2.txt", ...); it is selected, so typing replaces it. Afterwards the
list selects the created, renamed or parent-of item, or the neighbour of a
deleted one. Focus loss, mouse disconnects and event-queue RESYNC cancel any
press, drag or menu.

## Edit, clipboard and folder delete

- **Edit** (details panel, right-click menu) opens the file in an editor with a
  **Text | Hex** switch and **Save** (Ctrl+S). Files up to 256 KB load whole
  and both views edit the same bytes. Text: click to place the cursor, type,
  Enter (keeps indentation and CR LF style), Backspace/Delete, arrows,
  Home/End, Page Up/Down, wheel scrolls. Hex: click a byte, type hex digits,
  or press Tab to type characters in the text column. Larger files open
  read-only in Hex. Saving writes `<name>~` and then replaces the original.
  Leaving with unsaved changes asks Save / Don't save / Cancel.
- **Cut, Copy, Paste** (toolbar, details panel, menu, Ctrl+X/C/V) work on one
  file or folder. A cut on the same drive is a single rename. Copies and moves
  between drives run as a background job with progress and Cancel. Name
  clashes become `name (2).ext`; a folder can't be pasted inside itself.
- **Delete** on a folder removes everything inside it after confirmation.
## Keyboard

| Keys | Action |
| --- | --- |
| Up/Down or W/S, Page Up/Page Down | Move the selection |
| Enter | Open the selection; in dialogs, confirm |
| Backspace or Esc | Up one folder; close a menu, dialog, viewer or inspector |
| Tab or T | Switch Flash / SD card |
| R | Refresh |
| F / D | New file / new folder |
| E or F2 | Rename |
| Delete or X | Delete (confirm with Enter or Delete, cancel with Esc) |
| Space / P | Pause or resume / stop the track |
| Left/Right, Home/End | Seek 10 seconds, to the start, to the end |
| Image viewer: arrows or WASD, I/K or +/-, Enter | Pan, zoom, fit |
| Alt+F2 / Alt+F3 / Alt+F4 | Firmware app switch / run mode / close |

## Speed

- **Folders load once.** FILEMGR reads the whole folder into memory, up to
  1024 entries, and keeps it sorted as entries arrive. Scrolling, hovering and
  selecting never touch storage. The firmware's `narm_dir_entry()` walks the
  directory from its start on every call, so the scan is spread over main-loop
  iterations with a 4 ms budget, and the list fills in while it loads. File
  sizes are read only for visible rows and the selection.
- **Text and icons stay in VRAM.** Each distinct string (text, color and
  spacing) is composed once into a 16-pixel-high RGB565 strip and drawn as a
  single keyed sprite. The old renderer sent one record per glyph. There are
  128 short (128 px) and 96 long (512 px) label slots, evicted least recently
  used. Sixteen icons are uploaded once at 16Ã—16 and 32Ã—32. A new frame uploads
  only strings it has never shown, or that were evicted, and everything again
  after FILEMGR regains focus.
- **Only what changes is repainted.** Hover and selection repaint single list
  rows; scrolling repaints the list; the player repaints only its bar. Full
  repaints happen when the view itself changes. While an image decodes, its
  progress repaints at most about 15 times per second.
- **Renames are instant.** Files and folders are renamed with one
  `narm_file_rename` call on either drive, instead of copying the file 32 bytes
  per loop iteration.

Measured by `tools/check_ui.py` (emulated Thumb instructions per interaction,
same scripted folder, before and after this redesign):

| Interaction | Before | After |
| --- | --- | --- |
| Click to select a row | 1.36 M instr, 62 KB uploaded | 0.30 M, 21 KB |
| Down key | 1.43 M, 64 KB | 0.31 M, 21 KB |
| One wheel step | 24.2 M, 1.2 MB (six full repaints while rows reloaded) | 0.62 M, 41 KB |
| Full repaint, nothing new to upload | 4.8 M, 240 KB | 0.70 M, 52 KB |

On the board, PSRAM-resident NARM code has measured about 3 CPU cycles per
instruction, so a selection change drops from about 11 ms to about 2.4 ms of
CPU. These are emulator counts, not board timings.

## Files and building

- `filemgr640.tc`: folder listing, file operations, input, image decoding,
  program launch, audio and the main loop.
- `filemgr_ui.tch`: layout, widgets, region and row repaint, all views,
  dialogs and the context menu.
- `filemgr_mouse.tch`: hover, clicks, double click, drags, wheel and menu,
  through the NARM mouse v1.0 API.
- `filemgr_graphics.tch`: colors, shapes, the VRAM label cache and icons.
- `filemgr_state.tch`: layout constants and shared UI state.
- `filemgr_font.tch`, `filemgr_icons.tch`: generated by `make_assets.py` from
  the firmware font (`../../font.cpp`) and the icon pixel art in that script.
  Run `python make_assets.py` after changing either.
- `filemgr_codecs.tch`: PNG and JPEG decoders.
- `narm.tch`: matching public runtime declarations/constants.
- `tools/`: the UI harness and checks (see below).

From this directory on Windows, run `./build_filemgr.ps1`. It uses the project's
`Compiler_For_NARM/narmcc.exe` and writes `../../data/filemgr.narm`. To use another
compiler or output location, pass `-Compiler` and `-Output`.

Equivalent command, including on Debian with a locally built NARMCC:

```sh
narmcc filemgr640.tc -I . -I ../../sdk -O3 --default-mode background --name "FILEMGR 640" --stack-bytes 16384 --heap-bytes 16384 -o filemgr.narm
```

Upload the updated firmware and enter `USB_STORAGE ON`. Copy the checkout's
`data/filemgr.narm` to `filemgr.narm` at the root of the `RP2350FS` drive.
The firmware's `FILEMGR` command opens `/filemgr.narm`.
Safely eject the drive and run
`USB_STORAGE OFF` before launching it.

## UI harness and checks

`tools/harness.py` runs the real FILEMGR main loop under Unicorn. It mocks the
firmware services, keyboard, mouse, a virtual flash/SD tree with real BMP and
PNG files, and audio. It records the GPU command stream and counts
instructions per presented frame. `tools/replay_frames.cpp` replays that stream
through the firmware NanoGpu client and the Nano GPU oracle, so an invalid
record fails, and writes every presented frame. `tools/frames_to_png.py`
converts the frames to PNG.

`tools/check_ui.py` runs a scripted session and asserts that icons upload once
and that hovering, selecting and scrolling back upload no text. With
`--replay`, every frame must pass the oracle; with `--png`, frames are saved.
Build instructions are in its docstring. Unicorn must be on `PYTHONPATH`
(`MPC-2350_Firmware/build/mmbasic-gpu/python`).

The older C++ host tests and Unicorn tests in `tests/filemgr` target the
pre-GPU VGA4 renderer and no longer build. Their image and codec checks are
need porting to the GPU UI.

## Launch and playback behavior

Launching a program uses `narm_spawn_program`, not the old destructive
`narm_run_program` chain-exec service. FILEMGR keeps its directory and selection
while the child receives focus. Closing a focused child restores FILEMGR if it is
still alive. Alt+F2 also allows manual switching among running applications.
Launch failures keep FILEMGR open and report an error.

FILEMGR defaults to background mode so its music can continue while another app
has focus. It does no screen drawing or keyboard processing while unfocused.
Selecting foreground-only mode with Alt+F3 uses the existing runtime policy:
execution and audio pause while FILEMGR is unfocused. An explicit pause is
preserved across focus changes.

WAV playback uses one voice of FILEMGR's own voice table (audio interface 2.0),
so it never touches another application's sound. The SDK streamer
(`sdk/narm_audio.tch`) reads the file from SD or internal flash in 4096-frame
chunks into a 0.37 s ring that the voice loops over. FILEMGR refills it on
every pass of its main loop. Supported files are uncompressed PCM WAVs: 8, 16,
24 or 32-bit integer, mono or stereo. Compressed audio is not decoded.

- **Pause** fades the voice out and holds its position.
- **Seeking** restarts the stream at the chosen frame. Seeking a stopped track
  selects a new restart position without beginning playback.
- **Progress** comes from the frames the voice has played, not from elapsed
  wall time, clamped to the track boundaries. The DAC output trails it by
  about 20–25 ms.

Existing filesystem operations and BMP/PPM/PGM image decoding are retained.
PNG and JPEG decode into the same packed image cache. GIF is recognized but
remains unsupported; the UI states that limitation.
Image row caches and text masks are small application buffers, not a private
full-screen framebuffer.


## Bounded image streaming

Image decoding and display share four retained 4 KiB blocks (16 KiB total).
This working set does not grow with the image dimensions. The temporary cache
on the selected storage contains row-aligned packed four-bit palette indices,
with a 512-byte header followed by `ceil(width/2) * height` bytes. For example,
a 640x480 image uses 150 KiB plus the header on storage, rather than in RAM.

Pan and zoom invalidate transform-dependent display rows while retaining source
blocks. Sequential rendering consumes neighboring pixels and rows from each
block before fetching another. The app converts each decoded row to RGB565
and uploads it to a preview image. One GPU copy draws the preview region.
Storage failures latch
until the viewer is reopened, avoiding one failed retry per pixel.

The implementation uses the filename-based file API and a 16-color preview palette.


## PNG and JPEG

`.png`, `.jpg`, and `.jpeg` (case-insensitive) open in the image viewer. Detection
uses the actual file signature, not the extension. Initial decoding creates the
same packed 4-bit cache, so subsequent fit, pan and zoom use the retained block
cache and merged-row renderer. No firmware or compiler update is required.

PNG supports grayscale, RGB, indexed color, grayscale+alpha and RGBA; standard
1/2/4/8/16-bit sample depths where defined by PNG; all five row filters; stored,
fixed and dynamic DEFLATE; split IDAT chunks; and Adam7 interlacing. Alpha and
tRNS transparency are composited onto white before palette conversion. PNG CRC
and zlib Adler-32 are checked. The default image of APNG is shown as a still.
Color-management metadata (gamma/ICC) is not applied. A decoded PNG scanline
must fit the fixed 16 KiB row buffer (up to 4096 pixels for RGBA8, 2048 for RGBA16).
Oversized scanlines report an unsupported variant rather than allocating more
memory. The DEFLATE history window is a fixed 32 KiB.

JPEG supports 8-bit sequential and progressive Huffman DCT coding, grayscale,
YCbCr/RGB, CMYK and Adobe YCCK; common and extended sampling ratios; restart
markers; separate-component scans; and 8/16-bit quantization tables. Chroma is
upsampled by nearest-neighbor replication. EXIF orientation and ICC transforms
are not applied. Arithmetic-coded, lossless and 12-bit-sample JPEG variants are
reported as unsupported. The fixed display palette remains 16 colors.

JPEG quantized coefficients are stored in `.fm_jpeg.tmp` in the image directory,
using 128 bytes per padded 8x8 component block. For a 640x480 4:2:0 image this is
900 KiB of temporary storage in addition to the 150 KiB packed image cache.
Only a bounded 16 KiB write-back cache and 16 decoded 8x8 blocks are kept in RAM.
The coefficient file is removed after conversion, cancellation or a handled
error. PNG and JPEG service work in bounded steps so Backspace/Escape can cancel
preparation. Corrupt data, checksum failures, unsupported variants and storage
failures are reported in the preparation panel.

The compiled app uses about 460 KiB of static data (folder listing, VRAM label
bookkeeping and decoder state), independent of image dimensions, plus its 16 KiB
stack and 16 KiB heap reservations. The image itself and JPEG coefficients stay on storage. Initial
decoding speed depends on compressed data and SD performance; tests verify file
I/O and pixels, not physical board timing.

Format references: [PNG specification](https://www.w3.org/TR/png-3/),
[DEFLATE RFC 1951](https://www.rfc-editor.org/rfc/rfc1951), and
[JPEG ITU-T T.81](https://www.w3.org/Graphics/JPEG/itu-t81.pdf).
