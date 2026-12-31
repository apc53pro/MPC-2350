# A JIT compiler for the MPC-2350's JVM: design

This is the original proposal and the measurements of the trial in `build/draft/jit/`. See [the implemented compiler](jit.md) for the current firmware service, return handling, tests and measurements.

Labels: **measured**, **counted** (machine instructions in the board emulator, which knows no memory delays), **estimate**, **my call**.

## In short

- **It works.** A small trial compiler makes loops with integers, `long`, fields and calls run with 4.5 to 12.6 times fewer machine instructions, with the same results as real Java.
- **It needs a small firmware change.** Today the processor's memory protection forbids a program to execute code that it wrote itself.
- **For Minecraft the gain is about 10 to 30%, not several times** (estimate). Most of its time goes into unpacking pages and reading the card, which a JIT does not touch. Computing itself becomes about 3 times faster, so programs that mostly compute gain that much. Making a new world is one of them.
- **There is a cheaper first step.** The interpreter is slower than it has to be: one line makes simple loops 20 to 29% shorter.

## Goal

Programs that compute run several times faster, and nothing else changes: same results, same memory limits, any program. This replaces the decision "No JIT compiler" of the main design.

**Not a goal:** the last bit of speed, compiling Java programs on the PC, or special treatment of Minecraft.

**This has failed if** a program gives another result with the JIT than without it, or if a program that ran before no longer fits in memory.

## What was measured

### Where the interpreter's time goes

The board's times are from milestone 2, at 375 MHz. The instructions were counted in the emulator.

| Loop | Instructions per round | Cycles on the board | With one line changed |
|---|---:|---:|---:|
| `int` arithmetic, 17 bytecodes | 298 | 435 | 213 |
| `long` arithmetic, 18 | 364 | 536 | 274 |
| Object fields and an array, 21 | 465 | 656 | 360 |
| Static call, 12 | 899 | 1,178 | 834 |
| `float`, 11 | 202 | 356 | 147 |
| `double` multiply and add, 11 | 644 | 870 | 593 |

**17 instructions for a simple bytecode are too many.** GCC merges all jumps from one bytecode to the next into a single place and adds work there. Its manual recommends `-fno-gcse` for this kind of program. That is the one line. Each jump still loads the address of its table from slow memory, so more can be gained. A call with its return costs about 750 instructions.

### What the trial compiler reaches

About 330 lines, 15 KB of flash. Counted against the already improved interpreter:

| Loop | Interpreter | Compiled | Fewer by |
|---|---:|---:|---:|
| Empty loop | 92 | 15 | 6.1 times |
| `int` arithmetic | 227 | 24 | 9.6 |
| `long` arithmetic | 289 | 31 | 9.3 |
| Fields and an array | 375 | 84 | 4.5 |
| Static call | 754 | 63 | 12.1 |
| Static call with some arithmetic | 900 | 72 | 12.6 |
| Sorting an array | 775 | 227 | 3.4 |
| `float` | 162 | 29 | 5.6 |
| `double` | 608 | 460 | 1.3 |
| Bytes and chars | 603 | 968 | **0.6: slower** |

- All twelve test loops give real Java's results, including an index out of bounds and a null pointer in the middle of a compiled loop.
- **`double` hardly gains**, because nearly all of its time is the arithmetic itself. The processor's `double` unit is reserved for the firmware.
- **The slower case is a lesson.** The trial cannot convert `int` to `byte`, so it went back to the interpreter in every round. The real compiler must handle every common instruction, and call a C function in place for the rest.
- Compiled code takes about 15 bytes per bytecode.

### Where Minecraft's instructions are

Counted on the PC with the original game.

| | To the title | Loading a world | 45 pictures in it |
|---|---:|---:|---:|
| Bytecodes | 703 M | 1,219 M | 743 M |
| Methods that ran | 6,307 | 3,728 | 1,577 |
| Methods with 80% of the work | 18 | 26 | 46 |
| Their size when compiled (estimate) | 31 KB | 44 KB | 75 KB |
| Methods with 90% | 35 | 52 | 87 |
| Their size when compiled (estimate) | 54 KB | 75 KB | 140 KB |
| Calls | 2.7% | 2.6% | 4.3% |
| Object and static fields | 9.0% | 12.5% | 12.0% |
| Array elements | 7.4% | 6.0% | 2.8% |
| `double` in any form | 0.0% | 0.6% | 0.9% |

("Loading" here starts at the title and includes the menus, so it is more than milestone 7's 514 M.)

This is good news: **a small store for compiled code is enough**, and the instructions that matter are those that gain most.

### What that means for the whole game (estimate)

Computing from the numbers above, 7.5 million bytecodes a second today and three times that compiled. Card times from milestone 2, open files from the firmware's design (4 ms a page). Unpacking a page takes 0.3 to 1 ms: a guess, never measured on the board.

| | Computing | Card | Unpacking | Today | With open files | And the JIT |
|---|---:|---:|---:|---:|---:|---:|
| To the title | 94 s | 72 s | 86 to 288 s | 4.2 to 7.6 minutes | 3.7 to 7.1 | 2.7 to 6.0 |
| Loading the world | 69 s | 4.4 minutes | 66 to 220 s | 6.6 to 9.2 minutes | 4.4 to 7.0 | 3.6 to 6.2 |
| A picture in the world | 2.1 s | 9.6 s | 2.3 to 7.8 s | 14 to 20 s | 8 to 14 | 7 to 12 |
| Computing a new world (11 billion) | 30 to 45 minutes | about 10 minutes | not counted | | | 10 to 15 minutes of computing |

The VM's own C code, such as drawing and collecting garbage, is not in this table. **The board's log will replace these guesses:** milestone 7's program prints how long unpacking and card reads took.

## Approaches

| | Speed of computing | Cost | |
|---|---|---|---|
| **A. A better interpreter only** | about 1.3 to 2 times (first part counted, rest estimate) | small, no firmware change | Do it in any case, first |
| **B. Compile whole methods, one bytecode after the other,** with values kept in registers inside a block | about 3 times on average | about 1,500 lines (estimate), one firmware service | **Recommended** |
| C. Compile hot paths across methods (traces) | perhaps better than B in loops | harder to get right; the same path is often compiled twice, and memory is short | Rejected |
| D. Translate programs on the PC | like B | No firmware change, since code in flash may run. But each program would need a PC step and its own file in flash, and Minecraft's would contain Mojang's code. | Rejected |

B is what the trial does. A stays useful with B, because the interpreter still runs everything that is not hot.

## How B works

### The rule that keeps it simple

**At every jump target, call and exit, everything is in the frame exactly as the interpreter would have it.** Registers hold values only in between. So compiled code can stop at any bytecode and the interpreter goes on from there. Exceptions, first-time linking, page faults in the middle of something, thread switches and garbage collection stay where they are today, in one place.

It costs some speed: loop variables are written to memory once a round. Keeping them in registers across a loop can come later.

### Where compiled code lives

- **96 KB of on-chip memory** (my call). The firmware gives a program up to 364 KB, and the VM uses 236. The pages and the store lose nothing, but 32 KB remain for other programs.
- One block, filled from the start. When it is full, all of it is thrown away and hot methods are compiled again. No moving, no gaps. If that happens too often, the log says so.
- If on-chip memory is not available, the VM runs without the JIT.

### The firmware service

Program memory is either writable or executable, never both (`native_mpu.h`), and even the firmware does not write to executable memory while a program has it. I want to keep that protection. So:

`NARM_CODE_WRITE(to, from, bytes)`: the firmware checks that `to` lies in the calling program's own on-chip code and `from` in memory it may read. Then it takes the program's memory regions away for a moment, copies, empties the instruction pipeline, and puts the regions back.

- The 96 KB are an ordinary part of the program's on-chip code, reserved when it is built. No new kind of memory and no change to the loader.
- A program can only change its own code, so it can harm only itself.
- API minor version 24. Without it, the VM uses only the interpreter.
- One more service call per compiled method. Its time is to be measured, but it happens rarely.

### When a method is compiled

- A counter for each method and each backward jump, in a small table. After about 200 rounds (tried) or calls, the whole method is compiled.
- Only from the interpreter, so no compiled code is running while its memory changes.
- A method that is too long (more than 3,000 units, my call) stays interpreted.
- Instructions that were never run are not linked yet. They become exits. If such an exit is taken often, the method is compiled again.

### Inside compiled code

- **Memory:** the table of recent pages is looked up in line, 8 instructions for each access. If the page isn't there, a C function fetches it, and the method goes on. No real address is kept over anything that may swap. The page of the frame stays locked, as today.
- **Null pointers:** no page below 1 MB exists, so the page lookup finds them by itself.
- **Array bounds:** checked, with an exit that lets the interpreter throw.
- **References:** storing one calls the VM's `heap_store`, as every store must. Since registers are written back before each C call, the collector finds and moves everything as today.
- **Calls:** static and direct calls build the callee's frame in line and jump. Virtual calls look the method up in the class. Interface calls compare the object's class with the last one seen, then use the existing table. A callee that is not compiled is left to the interpreter.
- **Returns:** the frame's unused `STEP` word holds the return address, or 0 if the interpreter made the call. When compiled code is thrown away, these words are cleared in all threads.
- **Threads:** the same counter as in the interpreter. Every 1,000 jumps and calls, compiled code goes back so that others get their turn.
- **`synchronized` methods, exception handlers, `jsr`:** interpreted at first. Handlers go on in compiled code at the next loop or call.

### Settings

`-Xjit=0` switches it off, `-Xjit=N` compiles after N rounds. `-Xstats` says how many methods and bytes were compiled, how often the block was emptied, and which exits were taken most.

## How it is tested

The PC cannot run the board's code, so the emulator does.

1. **Every existing Java test on the board emulator with `-Xjit=1`,** so that everything is compiled at once. Also with 24 pages, with moving pages and with a collection at every step.
2. **Random programs:** a generator writes thousands of small methods with every arithmetic, conversion, field, array and jump instruction. Real Java, the interpreter and the JIT must agree. This finds what nobody thinks of.
3. **Exits everywhere:** a test setting that leaves compiled code at every possible exit in turn.
4. **A dry run on the PC** that compiles Minecraft's hot methods without running them: which instructions are missing, and how large the code is.
5. The world, the title and `game.save` as in milestone 7, with the same pictures and worlds as without the JIT.

## Order of work

| Step | Done when | Firmware |
|---|---|---|
| 0. Better interpreter: the one line, the jump table in fast memory, shorter calls | All suites pass; instructions counted before and after | no |
| 1. The firmware service, and a small test program on the board | The board runs code that a program wrote, and shows the real speed of the trial's loops | **yes** |
| 2. The compiler for arithmetic, fields, arrays, jumps, conversions | Tests 1 to 4 pass | |
| 3. Calls and returns | The same | |
| 4. Minecraft and `javac` | Same results; the log's times before and after | |

**After step 1 there is a real decision.** If the board's log shows that unpacking pages takes most of the time, making that faster helps Minecraft more than steps 2 to 4.

## Risks

- **Counted instructions are not time.** On the board an interpreter instruction takes 1.3 to 2.4 cycles. Compiled code reads memory more often per instruction, so the gain in time may be smaller than the table says. Step 1 shows it.
- **Wrong code is hard to find.** A bug shows up far away from its cause. Hence tests 2 and 3, and `-Xjit=0`.
- **Pictures in the world** need the most compiled code. If 96 KB are too few, it is thrown away again and again. The dry run tells before anything runs.
- **Music** would still be too slow, probably: it needs about 50 million bytecodes a second, and I expect 20 to 40.

## Decisions for Enzo

1. **The firmware service.** Without it there is no JIT. I recommend the narrow service above and not memory that is writable and executable at once.
2. **96 KB of on-chip memory** for compiled code while Java runs.
3. **The order.** I recommend milestone 8 first, because open files help Minecraft more than the JIT does, with step 0 of this design added to it. Then your board run, whose log shows where the time really goes. Then steps 1 to 4.
