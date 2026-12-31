# A Java 8 virtual machine for the MPC-2350: design

Status: **approved by Enzo on 2026-12-27**, together with a separate design for the open-file firmware service. Milestones 1 to 8 are built; 1 and 2 have run on the board (`milestoneN-results.md`).

Labels used below: **measured** (run or read on 2026-12-27, unless another date is given), **estimate** (not measured), **my call** (chosen by Claude, open to correction).

## Goal

Make it physically possible to run the original Minecraft Java Edition on a 32-bit microcontroller with less than 10 MB of RAM. It is for fun, and speed does not matter. The same VM must also run other Java programs.

**Decided by Enzo**

- A real JVM that executes bytecode. The board now also has a [Thumb-2 JIT](jit.md) based on the [original design](2026-12-28-jit-design.md).
- Code and data may come from anywhere, including the SD card. Program memory is swapped in and out, so a program may need far more memory than the board has.
- Java 8, not only the Java 5 that Minecraft 1.0 needs.
- Not a Minecraft-only machine: other programs must work too.

**Goals**

- Unmodified `.jar` and `.class` files run from the SD card.
- Minecraft 1.0 reaches its title screen, then a playable world, on the board.
- Console programs, threads, files, reflection and lambdas behave as on a PC.

**Non-goals**

- Speed beyond what is needed to finish within hours rather than weeks.
- Networking, Swing, JavaFX, Java 9 or later, and other people's native libraries (`.dll`, `.so`).
- Exact OpenGL output. The GPU has no texture filtering and four blend modes.

**This has failed if** (my call)

- The VM contains code that only Minecraft triggers, or the game's own methods are replaced by C code. The point is that the original classes run.
- It needs a special FPGA image.
- Any Mojang file ends up in the repository or in a program that gets shared.

## Approaches considered

| Approach | Trade-off | Result |
|---|---|---|
| Our own VM, designed around swapping | All of the VM is new code, but every memory access goes through one place from the start | **Chosen** |
| JamVM 2.0 | Small, written in C, supports the Java 8 library. From memory it holds direct pointers to objects throughout its C code, so swapping would mean changing most of it. | Rejected |
| OpenJDK's own VM without its JIT | Most compatible, but very large C++ code that expects an operating system underneath | Rejected |
| phoneME / Pico JVM | Already runs on the Raspberry Pi Pico, but stops at Java 1.4 | Rejected |

The class library is not rewritten. It is OpenJDK 8's own `rt.jar`, with the lowest layer replaced.

## What was measured

All on the PC, with 64-bit Java 8 and the real Minecraft 1.0 classes, without graphics.

**The game**

- 999 classes, 2.1 MB, class file version 49 (Java 5). Its sound library is inside the same jar.
- It calls 150 LWJGL methods in 19 classes. 62 of them are plain OpenGL 1.1 (`GL11`).
- It prepares 17×17 chunks before the player can move (`preloadWorld`, radius 128).
- It creates one 2,097,152-element `int[]` for drawing (`Tessellator`). That 8 MB array alone is larger than PSRAM.

**Work to create the world, 17×17 chunks**

| | |
|---|---:|
| Bytecodes executed in the game's own classes | 11.0 billion |
| ... that read or write an object field | 7.2 % |
| ... that read or write an array element | 1.9 % |
| ... that read or write a static variable | 0.6 % |
| ... that are `double` arithmetic | 5.0 % |
| ... that call a method | 3.6 % |

- Work inside the Java library (`HashMap`, `Random` and so on) is not counted, so the real total is higher.
- Only about one bytecode in ten touches memory that can be swapped. **This is the most important result for the design:** a software check on every access costs little overall.

**Swapping during that work**, simulated with 4 KB pages and the real addresses the game used:

| RAM for pages | Pages read back | Pages pushed out |
|---:|---:|---:|
| 2 MB | 46,510 | 59,469 |
| 4 MB | 13,269 | 26,228 |
| 6 MB | 10,495 | 23,111 |

- The simulation had no garbage collection, so many pages pushed out held only garbage. The real count should be lower.
- 20 world ticks after that, without a player, read back 2,293 pages with 4 MB: about 115 per tick. **With a player it is about fifty times more** (measured in milestone 4): the game then touches 361 chunks in every tick. This is why the page store exists (part 1).

**Memory**

- Heap after preparing 17×17 chunks: 43-48 MB. About 59 % of the larger figure is arrays of plain numbers, mostly blocks and light. About 16 MB is a queue of water updates waiting for the first ticks.
- With 3×3 chunks: 4.4 MB.
- PC Java already used 4-byte references here, so the board's heap will not be much smaller. (I said earlier that it would be. That was wrong for objects, and holds only for class data.)
- Class data: 5.7 MB.

**System functions**

- Hello world loads 413 classes and calls 60 native methods. A program that also reads a PNG and uses files and threads calls 121. The VM must also provide a further set that the library registers in bulk, 143 in total, mostly on `sun.misc.Unsafe`, `Class` and `Thread`.

**The board**

| | |
|---|---|
| SD read, 4 KB (2026-12-23) | 12.0 ms, about 9 ms of it fixed cost per call |
| SD read, 32 KB (2026-12-23) | 31.8 ms |
| Random PSRAM read (2026-12-23) | about 146 cycles |
| PSRAM for programs | 8,128 KB, shared by all programs |
| Fast SRAM for programs | 364 KB |
| Flash for programs | about 11 MB in all; keep one program at or under 7.4 MB |
| Processor | 375 MHz, single-precision float unit |

## Structure

```
 .jar / .class on SD              prepared class images (flash or SD)
          |                                  |
          +---------- class loader ----------+
                           |
   threads  <-->  interpreter  <-->  memory manager  <--> swap file on SD
                           |               |
                           |          garbage collector
                           |
                    native methods
          +----------+-----+------+-------------+
        files     console      LWJGL layer    small AWT
          |          |        |    |     |        |
          +----------+-- NARM firmware services --+
```

One ordinary NARM program, `java.narm`, in C, built with GCC the way the Half-Life port is. The same source also builds as a PC program. That build is where most testing happens.

## 1. Memory manager

Everything a Java program can reach lives in the VM's own 32-bit address space, not at real memory addresses. This space holds objects, class data, thread stacks and OpenGL lists.

- **Pages of 4 KB.** Each is in one of these states: never touched (all zeros, no storage), in SRAM, in PSRAM, in flash (read-only), or on the SD card.
- **Untouched pages cost nothing.** Most of the game's 8 MB drawing array will never exist.
- **Address lookup:** two tables of 256 recently used pages in SRAM, one for reads and one for writes, 4 KB together. A hit takes a handful of instructions. A miss goes to the full page table.
- **A page enters the write table only once it is marked changed**, so changes are tracked without extra work per write.
- **No access crosses a page:** objects up to half a page are never split across pages, and larger ones keep every field and element aligned.
- **Null checks are free:** the first 1 MB of the address space is never mapped. A null reference misses the table, and the slow path throws `NullPointerException`.

**Page store (added in milestone 4)**

- Pages pushed out are first squeezed and kept in memory, about 4.4 MB of them. Only 1.6 MB stay as they are. Block and light pages shrink to roughly a seventh, others to half.
- When the store is full, the pages that take the most room for the time they have been unused go to the swap file.
- With a player this cuts reads from the card to about a sixth. `-Xstore=` sets its size.

**Swap file**

- `/java/swap.bin`. A page gets its place in the file when it is pushed out, not before.
- Pushed-out pages are collected and written eight at a time. For reads, 32 KB in one call costs 32 ms, against 96 ms for eight calls. Measured on the board in the swap file: 13.5 ms to read a page, 38.5 ms to write eight.
- Since milestone 8 the swap file is made at the start with 256 MB and stays open, and so do the three jars or files read last (API 1.23). What a page then costs on the board has not been measured yet.
- Unchanged pages and pages from class images are dropped without writing.
- The maximum heap is a setting: 128 MB by default (my call), and up to about 3 GB in principle, limited by the address space and by FAT32's 4 GB file size.
- The file is thrown away at every start.

**Rule for C code:** it never keeps a real address across anything that could swap. It either copies data in and out, or locks a page for a short time. A debug build moves every page after each native call, so a mistake shows up at once.

## 2. Objects and garbage collection

**Layout:** an 8-byte header (class, and flags with the hash or lock number). Arrays add a 4-byte length. References are 4 bytes.

**New objects** go into a 128 KB area in fast SRAM. When it is full, the survivors move to the old area and the rest vanishes. Most objects should die there without ever touching PSRAM or the card.

**The old area** never moves objects.

- Each page holds objects of one size. A table in RAM says which size, so freeing objects does not need the page itself.
- Pages of plain-number arrays are kept apart from pages with references. The collector never reads the former, which spares it more than half of Minecraft's heap.
- Large arrays get whole pages of their own.
- A page with no live objects is dropped without any SD traffic.

**Marking in page order:** the collector handles all known references into pages that are in RAM before it fetches another. Following them in the order they are found would jump all over the card.

**Finding references on the stacks:** the VM works out which local variables hold references by analyzing the method at the point where it stopped, and remembers the answer. This is how OpenJDK's interpreter does it.

Weak, soft and phantom references and finalizers are supported, because the class library depends on them.

## 3. Class loading and images

- The loader reads ordinary `.class` files and jars on the board. Nothing has to be converted first.
- It rewrites bytecode once, at load time, into an internal form with the operand types already decided.
- **Prepared images:** the same loader, built for the PC, can load a jar and save the result as a file. The board maps it straight from flash or SD, so those classes need no parsing and no RAM until used. An image always sits at the same VM address, so nothing needs adjusting.
- Class data that changes at run time (static variables, links to classes outside the image) is kept apart from the read-only part.

| What | Where |
|---|---|
| VM code, about 300 KB (estimate) | flash, hot parts in SRAM |
| Classes needed by every program | image in flash, inside `java.narm` |
| Rest of the Java library | image or jar on SD |
| Your programs | jars on SD, optionally as images |

The Minecraft classes can also be baked into a private build of the program, kept out of git like `hl1.narm`.

**Bytecode checking:** the VM trusts class files (my call). A malicious file could at worst crash the VM, since the firmware's memory protection confines it.

## 4. Interpreter

- One C function that jumps directly from one instruction to the next, running from SRAM.
- Local variables and the operand stack are real memory in SRAM where possible. The page of the running method is locked, so these accesses need no lookup. They are the bulk of the work.
- Older stack pages can be swapped like anything else, so deep recursion works.
- Method lookup through interfaces goes through a small cache in SRAM.
- `float` uses the processor's float unit. `double` uses GCC's software routines. `Math` and `StrictMath` functions use fdlibm, so results match the PC bit for bit where Java demands it.
- All bytecodes are supported, including the old `jsr`/`ret`. Minecraft does not use them, but old jars might.
- **Lambdas** (`invokedynamic`): on its first run a call site makes a small class, as desktop Java does, but in C and without the library's method handles. Later runs are a plain static call.
- **Method handles and every other use of `invokedynamic`** (milestone 8): the library's own Java code does the work, as on desktop Java. It writes small classes at run time, and the VM links them (`src/handles.c`, `overlay/java/lang/invoke/VmLink.java`). JavaScript (Nashorn) runs on it. A call through a handle costs about 9.5 plain calls.

**Speed, measured on the board (2026-12-27):** 12 to 15 million bytecodes per second for plain arithmetic and object fields, about 4 million where every round makes a call, 2 to 5 million for `double`. Preparing Minecraft's world should then take 30 to 45 minutes of computing (estimate, without work inside the library and with data in fast memory), plus about 10 minutes of swapping with today's file calls (counted in milestone 4 with the times per call from milestone 2; my first estimate of 4 to 7 minutes was wrong). Details: `milestone2-results.md`, `milestone4-results.md`.

## 5. Threads

- All Java threads live inside the one NARM program. The interpreter switches between them after a number of jumps and calls, and whenever one waits, sleeps or blocks on a lock.
- **C code never calls Java.** A native method that needs Java code to run, such as `newInstance` or a class initializer, hands the interpreter a method to run and a place to continue. Threads therefore need no C stacks of their own, and switching works anywhere.
- While a page is being fetched, every Java thread waits.

**Clock:** Minecraft runs at most ten game ticks per drawn frame to catch up (read from its `Timer`), so a very slow machine would play in jumps. Settings let Java's clock run slower than real time, so that the world advances smoothly (see "Minecraft's clock" below). They are off by default.

## 6. Class library and native methods

- OpenJDK 8's `rt.jar` from a **Linux** build, for `/` in paths and simpler file classes. My measurements used the Windows build, so the list of native methods will change slightly. Downloading it needs Enzo's go-ahead. Until milestone 3 the installed Windows build is used, with three replacement classes.
- Native methods are written against the firmware's services: files, time, console, keyboard, mouse.
- A small set of replacement classes covers what makes no sense here:
  - `ImageIO` stays the original (it turned out to work as it is).
  - The one window is the whole screen. `Frame`, `Canvas`, `Panel` and `TextArea` are AWT's own classes with a small toolkit of ours below them, and nothing of them is painted. There are no other AWT widgets.
  - Network calls fail at once with the normal Java exceptions.
- Missing native methods throw `UnsatisfiedLinkError` with the method's name, so gaps are easy to find.
- The board has no file dates in its file service and no known clock battery. Java's clock continues from the last time stored on the card.

## 7. LWJGL layer

Our own `org.lwjgl` classes with the same names and methods as LWJGL 2, backed by C. They are used in place of the LWJGL jar.

| Part | How |
|---|---|
| Matrices, vertex arrays, display lists | Done by the CPU. Lists live in swappable memory. |
| Drawing | Clip, project and write GPU records, as the Half-Life renderer does |
| Textures | RGB565 in GPU memory. Fully transparent texels use the color key. |
| Blending | Common `glBlendFunc` pairs map to the GPU's opacity, additive and darken modes. Opacity has 16 steps and is per draw, not per texel. A quad whose corners differ in opacity is cut into strips, or, without a texture, darkened and then added to, which has no steps. |
| World light | The game multiplies every surface by a second, 16×16 light texture. The GPU draws one texture at a time, so the CPU looks the light up at each corner and passes it as the corner's color. |
| Fog, lamps on items and creatures | Computed per corner. Fog uses the GPU's added color. That is one color and one strength per corner, so lamps and fog are not exact inside a large polygon. |
| Occlusion queries, buffer objects | Reported as unsupported. The game checks for both and then does without (read from its classes). |
| Keyboard, mouse | Firmware events, translated to LWJGL's codes |
| The mouse's arrow | The firmware draws none for programs, so the VM puts it on each picture and keeps what lies under it (`src/board/pointer.c`) |
| Another program had the screen, or the GPU failed | Everything counts as lost: a picture that was begun is dropped, textures are sent again, and the next two pictures start black. `Display.isDirty` says that it is time to draw again. After a failure the GPU is reset first; three in a row end the program. |
| Sound (`AL10`) | The firmware's eight voices, one 16 KB ring each. The loudest sources get them; the others run on by the clock, unheard. A voice plays only up to the last sample written, so when the VM is busy there is silence and never a repeated piece. Distance and direction are computed by the VM. No Doppler effect and no sound input. (`src/sound.c`, `src/native_al.c`) |

**Minecraft's clock:** the game counts no time when more than a second passes between two pictures, so nothing moves and no click counts. Three settings help, for any program:

- `-Xclock=N`: while the program computes, its clock runs N times slower. Waiting (`sleep`, `wait`, `park`) takes as long as the program asked. The game runs with 1000, so it hardly notices how long its work takes.
- `-Xpicture=MS`: each finished picture moves the program's clock on by MS milliseconds. The game runs with 50, one tick a picture.
- `-Xlatch`: with Scroll Lock on, a key or button stays down until it is pressed again. Nobody has to hold W for minutes.

The program's clock starts at the real one and falls behind it, so the dates in saved worlds are early.

**Worlds:** loading a settled world needs 67 MB of heap and a fresh one 78 MB (measured), so the game runs with `-Xmx=96M`. A fresh world has more than 100,000 blocks waiting for an update, and the game searches all of them for each chunk that it saves. On the board that would take hours. `tools/make_world.py` lets the game make a world on the PC and play it until this has settled.

**Known difficulty:** the title screen draws its panorama, copies the picture back into a texture and blurs it (`glCopyTexSubImage2D`). The GPU does not draw into textures, so this needs a readback over the link: eight copies, 1 MB each way for one frame. It works on the PC (milestone 5).

`mc10_narm` already solved many of the same picture problems. Its code is Tiny-C and tied to its own data, so it serves as a reference for how things should look, not as shared code.

## Memory budget

Estimates.

| Fast SRAM | KB |
|---|---:|
| New objects | 128 |
| Stack pages | 64 |
| Interpreter and other hot code | 48 |
| OpenGL vertex work | 32 |
| Lookup tables and caches | 24 |
| **Total of 364** | **296** |

| PSRAM | KB |
|---|---:|
| Page and object tables, for a 48 MB heap | 500 |
| OpenGL's state and tables (its lists, textures' originals and tile entries are swapped) | about 40 |
| Sound rings (buffers themselves are swapped) | 128 |
| VM variables, file and swap buffers | 200 |
| **Pages: 1,600 as they are, 4,480 squeezed, and tables** | **6,500** |
| Kept free of 8,128 | 322 |

Minecraft must be started from the terminal: FILEMGR stays in memory and takes 727 KB. Smaller programs can use a build with fewer pages.

## How it is used

- `java.narm` lists the jars in `/java` and starts the chosen one, or reads its command line from `/java/run.txt`.
- Output appears in an 80×30 console until the program opens a window.
- A Java crash prints the usual stack trace.
- A failed SD access or a full card stops the VM with a clear message, since a program cannot continue without its memory.

## Firmware

**No change is required.** One addition helps a lot, and exists since API 1.23: files stay open between calls (`OPEN_FILE_DESIGN.md` at the firmware's root). Without it every read reopens the file, which is about 9 of the 12 ms for a 4 KB page. With older firmware the VM works as before. No FPGA change.

## Testing

- **Against real Java:** small programs run on both the PC build of the VM and Java 8, and their output must be identical. They cover every bytecode, numbers at their limits, exceptions, threads, strings, collections and reflection.
- **Under stress:** the same programs with only 16 pages of RAM, and with a garbage collection at every allocation.
- **Minecraft's world:** the VM generates chunks from a fixed seed, and every block must match what real Java generates.
- **OpenGL layer:** frames drawn through the GPU's reference renderer and looked at, as for Half-Life.
- **On the ARM emulator** before each board run.

## Milestones

| | Done when |
|---|---|
| 1. VM on the PC | Hello world and the bytecode tests match real Java, also with 16 pages of RAM |
| 2. VM on the board | Hello world runs, and bytecode and swap speed are measured |
| 3. Real programs | Threads, files, jars, reflection and lambdas work; `javac` compiles a program on the board |
| 4. Minecraft's world | Chunks generated by the VM match the PC's exactly |
| 5. LWJGL on the PC build | The original title screen appears in a picture from the GPU's reference renderer |
| 6. **Title screen on the board** | The original classes draw it on HDMI |
| 7. **In a world on the board** | Walk, break a block, save, and load again |
| 8. Completion | Sound and method handles |

**Possible later:** since all program memory can be written to the card, the whole running game could be saved at power-off and continued the next day. Not part of this design.

## Risks

| Risk | Answer |
|---|---|
| The library's startup needs more than expected | Milestone 1 finds out on the PC, before anything touches the board |
| Swapping while playing is far heavier than while generating | It is: 6,400 page reads per tick. The page store brings them down to about 1,100. See `milestone4-results.md`. |
| Drawing a frame takes minutes | Acceptable by the goal. Shortest view distance first. |
| GPU memory (about 5.5 MB for programs) runs out | Textures go back to swappable memory and are uploaded again when needed |
| Card wear from swapping | Use a spare card. The VM reports how much it has written. |

## Licenses

OpenJDK's library is GPL version 2 with the Classpath exception, so shared builds must offer its source. The VM and LWJGL layer are our own code. Minecraft comes only from the user's own copy.

## Left to the builder

Exact table sizes, the list of object sizes, opcode numbering, the image file's format, and which classes go in flash.
