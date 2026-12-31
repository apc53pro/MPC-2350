# JVM milestone 5 (graphics on the PC build) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the original title screen of Minecraft 1.0, started by the game's own `main`, appears in a picture that the GPU's reference renderer drew.

**Architecture:** our own `org.lwjgl` classes in Java are thin and call C. The C side keeps OpenGL's state, turns vertices into the GPU's records and sends them through one function, `plat_gpu`. On the PC that function talks to a small helper program made from the GPU project's reference renderer; on the board (milestone 6) it will call the firmware.

**Tech Stack:** as in milestone 4, plus the reference renderer of the GPU project (C++17, built with MSYS g++ as Half-Life's `tools/picture.py` does it). Nothing to download.

**Spec:** `docs/2026-12-27-jvm-design.md`, part 7. State of the VM: `docs/milestone4-results.md`.

## What a trial showed (2026-12-27)

LWJGL was replaced by generated classes that only write down each call, and drawing on images by a crude class. The game's `run()` was started directly, without a window.

**The original title screen's code already runs in our VM**: 60 frames, with the board's memory split, and the same graphics calls as in real Java (frames in which a game tick falls also redraw ten animated textures). Three things are missing: LWJGL itself, drawing on a `BufferedImage`, and the window.

| One frame of the title screen | |
|---|---:|
| Quads (`glDrawArrays` of 4) | 407, and about 230 letters from display lists |
| Of those, the turning panorama | 384: six faces, drawn 64 times over each other in 256×256 |
| Copies from the screen into a texture | 8, each 256×256 |
| Bytecodes | about 17 million |
| Page reads (board's memory split) | about 9 |

Start until the second frame: 426 million bytecodes and 488 page reads. 18 textures, 13 of 256×256. Display lists: 28,323 names, 579 of them recorded, most for the letters.

**Estimate for the board:** 2 to 5 seconds a frame for the bytecodes, plus the drawing, which is unmeasured. Reading back 8 copies is 1 MB a frame over the link.

## Decisions

| Question | Decision | Why |
|---|---|---|
| Screen to texture | Read the pixels back and upload them | The GPU copies only onto a screen, never into a texture (`GPU_CONTROL.md`, section 8) |
| Texture's rows after such a copy | Stored top row first, and the texture is marked as upside down | Saves turning 256 rows |
| See-through | Opacity in 16 steps for each draw. A quad whose corners differ in opacity is cut into strips of one step each. | The GPU has one opacity per record |
| See-through texels | A texel whose alpha is at or below the alpha test's limit is not drawn (color key). Others count as solid; the mean of their alpha multiplies the draw's opacity while blending is on. | Same reason |
| The panorama's 64 layers | Drawn as they come. Layers whose opacity rounds to 0 of 16 are left out. | They only smooth the edges, and the blur comes after |
| Smooth texture filtering | Nearest texel | The GPU has no other |
| Fog, lamps, `glTexGen`, second texture | Their state is kept, they draw nothing yet, and the log says so once for each | The title screen has none; milestone 7 needs them |
| Sound | `AL.create` fails, and the game runs silently | Design |
| Window | The real AWT classes with a toolkit of our own, whose one window is the screen | Other programs profit as well. If more than 30 AWT natives turn out to be needed, small replacements for `Frame` and `Canvas` instead. |

## Global Constraints

- Nothing outside `programs/jvm/` changes. The GPU project's sources are read, never written; its build folder is not used.
- No firmware or FPGA change, and no app-specific FPGA image.
- No Mojang file in the repository, in `java.narm` or in anything shared. Pictures of the game made by tests stay in `build/`.
- No game method is replaced by C code, and nothing in the VM or in the LWJGL layer asks whether the program is Minecraft.
- C code keeps no real address across anything that could swap.
- `src/gl*.c` and `src/gpu.c` are also built for the board from the first task on (`tools/build_board.py` must link), with no `malloc` and no C library beyond `runtime.c`. New permanent memory: at most 350 KB, on-chip at most 10 KB.
- GPU rules of `AGENTS.md`: textures stay in graphics memory and only changed parts are uploaded; a fence before memory is replaced that the GPU may still read; everything is uploaded again after a reset or focus loss.
- Graphics memory for programs: `0x280000` to `0x7fffff`.
- Commits only when Enzo asks. The project's checkout has unrelated changes.

## Review Focus

1. A display list deleted, recorded again or called inside another one while it is being used: OpenGL's rules hold and nothing crashes.
2. More textures than fit in graphics memory: the least recently used one leaves and comes back unchanged.
3. A program that gives a buffer too small for the size it states: a Java exception, no reading beyond the buffer.
4. Quads behind the eye, crossing the near plane, far outside the screen, or with no area: correct cuts, never a record that the GPU refuses.
5. A matrix stack that overflows or underflows, or an unknown constant: `glGetError` reports it as OpenGL does, and drawing goes on.

## Files

| File | Responsibility |
|---|---|
| `overlay/org/lwjgl/**` | The 19 LWJGL classes the game uses. Argument checks in Java, the rest `native` |
| `overlay/vm/awt/*` | `ScreenToolkit`, `ScreenEnvironment`, `ImagePen` (a `Graphics2D` on an image) |
| `src/gl.c`, `src/gl.h` | OpenGL's state, matrices, vertex arrays, display lists, errors |
| `src/gl_draw.c` | Vertices to screen: transform, cut at the planes, project, strips of opacity |
| `src/gpu.c`, `src/gpu.h` | Records, tile lists, passes, graphics memory for textures, read-back |
| `src/native_gl.c` | The natives of `org.lwjgl` |
| `src/input.c`, `src/input.h` | Keys and mouse as LWJGL events |
| `src/plat.h` | `int plat_gpu(unsigned command, const uint32_t *args, unsigned words)`, `plat_input` |
| `src/plat_gpu_pc.c` | The PC's `plat_gpu`: a pipe to the helper |
| `tools/screen.cpp`, `tools/screen.py` | The helper: graphics memory, passes, copies and presents with the reference renderer; it saves shown pictures |
| `tests/gl_tests.py`, `tests/java/gl/*` | Small OpenGL programs and what their pictures must show |
| `tests/unit/test_gl.c`, `tests/unit/test_gpu.c` | The C parts alone |

---

### Task 1: The trace as a test

**Files:** Create `tests/game/trace/` (`make_stubs.py`, `Log.java`, `Title.java`), modify `tests/game_tests.py`. The trial's versions are in `build/draft/gl`.

**Interfaces:** Produces `game_tests.trace(java, folder, frames) -> list[str]`: the calls of the start and of one frame without a tick, floats rounded to four digits.

- [ ] **Step 1:** Write `game.calls` in `tests/game_tests.py`: the trace of our VM equals real Java's for the start and for the first frame after the 30th that has no `glTexSubImage2D`.
- [ ] **Step 2:** Run `python tests/run_tests.py game.calls`. Expected: FAIL, `NullPointerException` in `GraphicsEnvironment.createGE`.
- [ ] **Step 3:** The splash text and the clock differ between runs: `Title.java` gives `java.util.Random` a fixed start as `MakeWorld` does, and the log leaves out `glRotatef`'s angle of the splash. APPDATA and `user.home` point to the test's folder, and the network goes to a closed local port, so that the user's own `.minecraft` is never touched.
- [ ] **Step 4:** Leave the test failing; Task 2 makes it pass.

### Task 2: Drawing on images

**Files:** Create `overlay/vm/awt/ScreenEnvironment.java`, `overlay/vm/awt/ImagePen.java`; modify `src/start.c` (property `java.awt.graphicsenv`); test `tests/java/Images.java`.

**Interfaces:** Produces `ImagePen extends Graphics2D` with `ImagePen(BufferedImage to)`.

- [ ] **Step 1:** Write `tests/java/Images.java`: draws one 32-bit image on another at (3, 5) and partly outside, scaled 2:1, fills rectangles with solid and half see-through colors, sets a clip, copies with `getRGB` and prints a checksum after each. Drawing text prints only whether something was drawn.
- [ ] **Step 2:** Run `python tests/run_tests.py Images`. Expected: FAIL in `createGE`.
- [ ] **Step 3:** Implement `drawImage` (all six forms with an image and positions), `fillRect`, `clearRect`, `drawLine`, `drawRect`, `setClip`/`clipRect`, `translate`, `setColor`, `setComposite` for `AlphaComposite.Src` and `SrcOver`. `drawString` uses the 8×8 font of the VM's console. Every other method throws `UnsupportedOperationException` with its name.
- [ ] **Step 4:** Run `python tests/run_tests.py Images game.calls`. Expected: 2 passed.

### Task 3: The helper that is the GPU

**Files:** Create `tools/screen.cpp`, `tools/screen.py`, `src/plat_gpu_pc.c`; modify `src/plat.h`, `src/launch.c` (`-Xscreen=FOLDER`: pictures go there; without it `Display.create` works and draws nowhere).

**Interfaces:** Produces `int plat_gpu(unsigned command, const uint32_t *args, unsigned words)` with the firmware's numbers: `GPU_WRITE = 3` (address, host pointer, bytes; a pointer is two words on the PC), `GPU_PASS = 4`, `GPU_COPY = 5`, `GPU_FENCE = 6`, `GPU_PRESENT = 7`, `GPU_READ = 8`, `GPU_BACK = 0x100`; 0 or more is success. `screen.build() -> Path`, `screen.picture(folder, n) -> numpy array 480×640×3`.

- [ ] **Step 1:** Write `tests/unit/test_gpu.c` case `helper`: writes 1,000 bytes to `0x280004` and reads them back; submits a pass that clears to `0x07e0`; reads four pixels of the back screen: all `0x07e0`.
- [ ] **Step 2:** Run `python tests/run_tests.py gpu.helper`. Expected: BUILD FAILED, `plat_gpu` undefined.
- [ ] **Step 3:** `screen.cpp` reads commands from its input, answers on its output, uses `hw::decode_pass_descriptor`, `hw::decode_record` and `Renderer` as `picture.cpp` does, loads the colors of the target for a pass with LOAD, and refuses what the GPU would refuse, with a message that ends the VM.
- [ ] **Step 4:** Run the test. Expected: PASS.

### Task 4: Records and textures

**Files:** Create `src/gpu.c`, `src/gpu.h`; test `tests/unit/test_gpu.c`.

**Interfaces:** Consumes `plat_gpu`. Produces:

```c
typedef struct { float x, y, z, w_inverse, s, t; uint32_t rgb; } GpuCorner;      // pixels, depth 0 to 1, texels
typedef struct { uint32_t depth_function; bool depth_test, depth_write, keyed; uint8_t blend, opacity; int16_t clip[4]; int texture; } GpuState;
void gpu_polygon(const GpuState *s, const GpuCorner *c, uint32_t count);          // 3 to 8 corners, inside the screen
void gpu_clear(bool color, bool depth, uint32_t rgb565, float z, const int16_t clip[4]);
int  gpu_texture_new(void);  void gpu_texture_delete(int texture);
bool gpu_texture_size(int texture, uint32_t width, uint32_t height);
void gpu_texture_write(int texture, uint32_t x, uint32_t y, uint32_t width, uint32_t height, Ref rgba, uint32_t limit);  // limit: alpha at or below it is a hole
void gpu_texture_from_screen(int texture, uint32_t x, uint32_t y, uint32_t sx, uint32_t sy, uint32_t width, uint32_t height);
void gpu_read(uint32_t x, uint32_t y, uint32_t width, uint32_t height, Ref rgb);
void gpu_flush(void);  void gpu_present(void);
```

- [ ] **Step 1:** Write the cases `triangle` (corner colors, checked at three pixels), `textured` (a 4×4 texture on a 64×64 square: 16 pixels), `keyed`, `blended` (white at 8 of 16 over black: `0x8410` within one step), `depth`, `many` (5,000 squares in one frame: all visible at their places), `evict` (60 textures of 256×256, all right when drawn twice), `copied` (screen to texture and back on the screen).
- [ ] **Step 2:** Run `python tests/run_tests.py gpu.`. Expected: all but `helper` fail to build.
- [ ] **Step 3:** Implement. Records, plane words and tile lists follow `programs/hl1/src/render/records.c`. The frame's records are in blocks of 32 KB; when they or graphics memory are full, the pass is submitted and the next one loads colors and depth. The RGBA original of each texture stays in the VM's own memory, where it can be swapped out; eviction needs no read-back except for copies of the screen.
- [ ] **Step 4:** Run the tests. Expected: 9 passed. Run `python tests/board_tests.py room`. Expected: PASS after the page store gave up what `gpu.c` takes.

### Task 5: OpenGL's state, matrices and lists

**Files:** Create `src/gl.c`, `src/gl_draw.c`, `src/gl.h`; test `tests/unit/test_gl.c`.

**Interfaces:** Consumes Task 4. Produces one C function per `GL11` method of the list in `tests/game/trace/make_stubs.py`, named `gl_` and the method without `gl` (`gl_Rotatef`, `gl_DrawArrays`), with `Ref` and byte count for each buffer, and `const char *gl_problem(void)`: why the last call must throw, or NULL.

- [ ] **Step 1:** Write the cases `matrices` (order of rotate, translate, scale; `gluPerspective(70, 4/3, 0.05, 256)` of a point against numbers worked out in Python), `stack` (33 pushes: error 0x503), `arrays` (interleaved vertices of 32 bytes as the game's `Tessellator` makes them), `lists` (nested, recorded again, deleted while named in another, called with a base and an `IntBuffer`), `near_plane` (a square through the eye), `gradient` (opacity 128 to 0 downward: eight strips, brightness falls evenly), `small_buffer` (a problem, nothing drawn).
- [ ] **Step 2:** Run `python tests/run_tests.py gl.`. Expected: BUILD FAILED.
- [ ] **Step 3:** Implement. A display list is a block of native memory with the calls in order; vertex arrays are copied into it when it is recorded. Drawing cuts at the near and far plane in OpenGL's coordinates and at the screen's edges after projecting.
- [ ] **Step 4:** Run the tests. Expected: 7 passed.

### Task 6: `org.lwjgl`

**Files:** Create `overlay/org/lwjgl/**`, `src/native_gl.c`, `src/input.c`, `src/input.h`; modify `src/link.c` (`org/lwjgl/` belongs to the library, so a program's own LWJGL jar is not used); test `tests/gl_tests.py`, `tests/java/gl/*.java`.

**Interfaces:** Consumes Tasks 3 to 5. Produces `gl_tests.show(name, frame=1, keys=None) -> numpy array`, and the option `-Xkeys=FILE` with lines `FRAME key NAME down|up`, `FRAME mouse X Y`, `FRAME button N down|up`, `FRAME text LETTERS`.

- [ ] **Step 1:** Write the programs `Triangle`, `Cube` (depth and perspective), `Letters` (lists, `glCallLists`), `Glass` (blending, gradient), `Mirror` (`glCopyTexSubImage2D`), `Keys` (prints the events of a keys file) and for each what its picture must show: colors at named pixels. Also `Wrong`: the exceptions and error numbers of Review Focus 1, 3 and 5.
- [ ] **Step 2:** Run `python tests/run_tests.py gl`. Expected: FAIL, `NoClassDefFoundError: org/lwjgl/opengl/Display`.
- [ ] **Step 3:** Implement the 19 classes. `Display` is 640×480, `getCapabilities` reports OpenGL 1.1 without extensions, and buffers without enough room throw `BufferOverflowException` or `BufferUnderflowException` as LWJGL 2 does.
- [ ] **Step 4:** Run the tests. Expected: all pass. Look at every picture.

### Task 7: The window

**Files:** Create `overlay/vm/awt/ScreenToolkit.java` and its peers; modify `src/start.c` (properties `awt.toolkit`, `java.awt.headless`); test `tests/java/Window.java`.

- [ ] **Step 1:** Write `Window.java`: a `Frame` with a `Canvas` of 854×480 in a `BorderLayout`, `pack`, `setLocationRelativeTo(null)`, `setVisible(true)`, a `WindowListener`; it prints the canvas's size, `isShowing` and that closing the frame ends the program.
- [ ] **Step 2:** Run it. Expected: FAIL, `HeadlessException`.
- [ ] **Step 3:** Implement the toolkit with peers that keep position and size, never larger than 640×480. Count the AWT natives that are asked for. Above 30, rule for the replacements named under "Decisions" and write it down.
- [ ] **Step 4:** Run the test. Expected: PASS; the canvas reports the size it got.

### Task 8: The title screen

**Files:** Modify `tests/game_tests.py`; create `docs/milestone5-results.md`.

- [ ] **Step 1:** Write `game.title`: the VM runs `net.minecraft.client.Minecraft` itself with a keys file and saves frame 40. Checked: the logo's rows are not one color, each of the five buttons has its gray frame, the panorama's area has more than 200 colors, and two runs give the same picture.
- [ ] **Step 2:** Run it, look at the picture, and correct what is wrong in the layer that is wrong. A fault in the VM or in the LWJGL layer first gets a small program in `tests/java`.
- [ ] **Step 3:** Write `game.options`: a click on "Options..." and frame 60 show the options screen.
- [ ] **Step 4:** Repeat `game.title` with the board's memory split and count bytecodes, page reads, records, uploads and read-backs per frame. Estimate the board's time per frame from them.
- [ ] **Step 5:** Run all suites, one stress setting after the other. Run the board build and its tests. Write the results with the pictures' paths in `build/`, correct the design where it was wrong, and send the picture to Enzo.

## Not in this milestone

- Anything on the board's screen (milestone 6) and drawing a world: fog, light, `glTexGen`, clouds, items (milestone 7).
- Sound, a second window, menus and buttons of AWT, printing text with real fonts.
