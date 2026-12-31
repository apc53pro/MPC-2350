# Milestone 5: Minecraft's title screen

2026-12-27. Checked on the PC. **Nothing of it has run on the board**, and the board has no screen output for Java yet (milestone 6).

## Result

Minecraft 1.0's own `main`, unchanged, from the user's jar, opens its window and draws its title screen. A click on "Options..." opens the options, and "Done" goes back.

The picture comes from the reference renderer of the GPU project, so it is what the board's GPU would draw from the same records. The VM ran with the board's memory split (400 pages, 4,448 KB of squeezed pages, 64 MB heap).

To see it (needs the user's `1.0.jar`): `python tests/run_tests.py game.title game.options`. The pictures are never stored in the project.

## What was built

- **LWJGL** (`overlay/org/lwjgl/`, `src/native_gl.c`): the part of OpenGL 1.1 that the game uses, and some that other programs use (display lists, vertex arrays, `glBegin`, `glPushAttrib`); `Display`, `Keyboard`, `Mouse`, `GLU`, `BufferUtils`. Sound and extensions are reported as missing, as LWJGL reports them.
- **OpenGL's state and drawing** (`src/gl.c`, `src/gl_draw.c`) and **the GPU's records, passes and textures** (`src/gpu.c`).
- **AWT**: a toolkit whose one window is the screen (`overlay/vm/awt/`). `Frame`, `Canvas`, `Panel` and `TextArea` have a place on it but are not painted. The original AWT classes needed two small native functions of ours.
- **Drawing on images** (`Graphics2D` on a `BufferedImage`), as far as the game and `tests/java/Images.java` use it.
- **Input** (`src/input.c`). On the PC a file says what the player does (`-Xkeys=FILE`).
- **Pictures** on the PC: `-Xscreen=FOLDER,FRAME,...`.

## One frame of the title screen

Counted from frame 20 to 40 with the board's memory split. The clock kept running, so several game ticks fall into each frame, as they will on the board.

| | Each frame |
|---|---:|
| Bytecodes | 8 to 10 million |
| Page reads from the card | 5 |
| Write calls to the card | 0.5 |
| Squeezed pages brought back | 57 |
| Polygons | about 450 |
| Passes of the GPU | 9 |
| Sent to the GPU | 1.1 MB |
| Read back from the GPU | 1.0 MB |

- **The 1 MB each way** is the blur behind the menu: eight times the game copies a part of the screen into a texture. The GPU cannot draw into textures, so the picture comes back over the link and goes up again.
- **Estimate for the board:** 0.7 to 2.5 s for the bytecodes, about 0.1 s for the card. The time for the link and the drawing is not measured.
- **Until the title appears:** 820 to 850 million bytecodes, 3,759 page reads and 835 write calls (counted at frame 20). That is an estimated 2.5 to 5 minutes on the board, without the cost of squeezing.

## What looks different from a PC

- Textures are drawn with the nearest texel, so the blurred landscape shows its pixels.
- The Mojang logo at the start is cut off on the right. The game draws it for a window 854 wide before it asks for the real size.
- Opacity has 16 steps, and one value for a whole polygon: the mean alpha of the texture around it, in 16×16 cells a texture. Gradients without a texture are smooth all the same.
- A window larger than 640×480 is drawn smaller. `glReadPixels` then sees the smaller picture.
- `glPolygonMode`, `glPolygonOffset`, stencil, clip planes and dashed lines do nothing. The log says so once.
- There can be 511 textures.
- Fog, lamps and the second texture draw nothing yet. The log says so once when a program uses them (milestone 7).

## Tests

All on the final code, after the review's fixes.

| Run | Passed | Failed |
|---|---:|---:|
| Normal | 227 | 0 |
| 24 pages, 2 for new objects, 128 KB store | 222 | 0 |
| 100 pages, 1 MB store | 222 | 0 |
| 64 pages, 256 KB store, pages moved all the time | 222 | 0 |
| The same, and a collection at every step | 221 | 0 |
| Stops at misaligned accesses | 226 | 0 |
| Compiler tests (`javac_tests.py`) | 34 | 0 |
| Board emulator | 151 | 0 |

The runs under stress leave out the tests that play the game, and `FullKeep` runs with smaller counts there. The emulator run has no drawing: it checks that a window has its place and that a program is told about the missing screen.

## The review

One fresh reviewer checked everything and found eight defects that matter. All are fixed:

| Defect | Test |
|---|---|
| A coordinate that is no number ended the VM | `gl.strange` |
| Lists inside lists could overflow the board's C stack | None that failed before: on the PC the stack is large. The code no longer calls itself. |
| One opacity for a whole texture, wrong for atlases | `gl.Atlas` |
| That opacity was not updated when a part of the texture changed | `gl.Atlas` |
| Mouse movement pushed clicks out of the queue | `gl.Clicks` |
| Copying a part of the screen into a texture made its other texels solid | `gl.Atlas` |
| Common OpenGL calls were missing or ignored without a word | `gl.Extras` |
| A window larger than the screen lost its top and right | `gl.Large` |

`gl.strange`, `gl.Atlas`, `gl.Clicks` and `gl.Large` were run against the old code afterwards and fail there. `gl.Extras` could not be, since it calls methods that did not exist.

Not fixed, all small:

- An RGB texture made from RGBA pixels keeps their alpha.
- After `Display.destroy` and a new `create`, the close request, the held mouse and lists made without `glGenLists` are still there.
- `Graphics2D` draws solid colors plainly under the rare composite rules (`DST_OUT` and the like).
- Negative values for `glPixelStorei` are not refused.
- With all 511 textures in use, the log does not name the limit.

## Memory

PSRAM with the C stack: 6,999 KB of 7,000. The store of squeezed pages gave up 32 KB for the drawing code (now 4,448 KB). Flash block: 308 KB of code. On the board, `Display.create` fails with "There is no screen to draw on" until milestone 6.
