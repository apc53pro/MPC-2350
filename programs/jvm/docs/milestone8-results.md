# Milestone 8: open files, sound, method handles, and a faster interpreter

2026-12-28. Checked on the PC and in the board emulator. **Nothing of it has run on the real board**, and neither has anything of milestones 3 to 7.

## Result

- **Sound:** the unchanged Minecraft 1.0 starts its sound system and is heard. In the test the player walks and digs on grass: the footsteps come out 99.5% equal to ffmpeg's decoding of the game's own files, and standing still is silent.
- **Method handles** work like real Java 8's, down to the stack traces. **Java 8's own JavaScript engine (Nashorn) runs** on the VM.
- **Files stay open** (firmware API 1.23): the swap file, and the three jars or files read last.
- **The interpreter needs about 40% fewer processor instructions**, counted in the emulator:

| Per round of the benchmark | Before | After |
|---|---:|---:|
| `int` arithmetic | 298 | 179 |
| `long` arithmetic | 364 | 238 |
| Object fields | 465 | 318 |
| `float` arithmetic | 202 | 125 |
| Calling a static method | 899 | 517 |
| Calling through an interface | 1,104 | 666 |

These are instructions, not times. Waiting for memory comes on top, so the gain on the board will be smaller.

## What was built

- **Swap file:** 256 MB are reserved at the start, in one piece if the card has it (else 128 MB, else it grows as before). A random mark in it shows whether a card that was pulled and put back is the same one. With another card the VM stops and says so, before writing anything.
- **Sound** (`src/sound.c`, `src/native_al.c`): OpenAL's 64 sources and 4,096 buffers live in swappable memory. The eight loudest sources get a ring of 16 KB and one of the firmware's voices each. The others run on by the clock, unheard.
- **No stuck sounds:** a voice plays only up to the last sample written. When the VM is busy for long, there is silence, and then the sound goes on where it would be.
- **Method handles** (`src/handles.c`, `overlay/java/lang/invoke/VmLink.java`): the library's own Java code does the work; the VM links its call sites and accepts the small classes it writes. Bootstrap methods of a program's own work too.
- **Direct memory** up to 256 MB. The game's sound library reserves 160 MB, of which it uses little.

## What sound costs

Game in the world, 45 pictures, counted on the PC with the board's memory:

| | Sound off | Sound on |
|---|---:|---:|
| Bytecodes | 2,967 M | 3,024 M |
| Page reads | 60,500 | 70,200 |
| Write calls | 4,700 | 5,100 |
| Pages unpacked | 1.06 M | 1.09 M |

- A sound that is heard for the first time has to be decoded: 19 to 25 million bytecodes, so it comes **some seconds late**. After that it comes at once.
- **Music stutters.** It needs 50 million bytecodes per second of music. It is switched off in `options.txt`; `music:1.0` switches it on.
- `sound:0.0` switches everything off and saves the page reads.

## Enzo's board run

1. **`file_bench.narm`** (in `programs/`, about one or two minutes). It shows whether open files are as fast as hoped. It needs no other step.
2. **Card:** keep at least 300 MB free. Copy `build/board/card/java` to the root of the card. Delete an old `/java` first, but keep your own files from it, such as `mc.jar` and `.minecraft`. Start `/java/java.narm` and type `@real`; in a second run `@screen`. About a minute each. Both are still open from milestones 3 to 7.
3. **Game files:** your `1.0.jar` as `/java/mc.jar`. Copy the folder `newsound` from `.minecraft/resources` on the PC to `/java/.minecraft/resources/newsound`, and `build/world/New World` to `/java/.minecraft/saves/`.
4. **`@minecraft`.** Wait for the title, which may take many minutes. Click a button and wait for its sound. Then "Singleplayer", the world, "Play Selected World"; a few steps (Scroll Lock on, W), and digging. Leave with "Save and quit to title", "Quit Game".
5. **Keep `/java/out.txt` after each run** (the next start writes a new one), and note what you saw and heard. `python tools/board_report.py out.txt` sums it up.

## Only the board can show

- Every time in this document, above all what a page costs through an open file.
- Whether sounds are clean while the card is busy. Both share the memory bus, and the emulator has no such effects.
- How loud it is, and whether left and right are the right way round.
- How long reserving 256 MB takes on a full card with many holes.

## Different from a PC

- New sounds come late, and music stutters.
- At most eight sounds are heard together.
- No Doppler effect, no sound input, no `EFX`, no MIDI, no `javax.sound`.
- Four exception texts of method handles have other words than Java 8's.
- A Java program's own writes still open and close their file each time.

## Tests

| Run | Passed | Failed |
|---|---:|---:|
| Normal | 274 | 0 |
| 24 pages, 2 for new objects, 128 KB store | 265 | 0 |
| 100 pages, 1 MB store | 265 | 0 |
| 64 pages, 256 KB store, pages moved all the time | 265 | 0 |
| The same, and a collection at every step | 264 | 0 |
| Stops at misaligned accesses | 273 | 0 |
| Compiler tests (`javac_tests.py`) | 42 | 0 |
| Board emulator | 189 | 0 |

All are on the final code. In the runs with a small store, the JavaScript test keeps the normal store; with the small one it runs into its time limit. `al.Tones` listens in real time and can fail if the PC is busy with something else.

The board's long tests found a fault that the review did not: **with sound, the game ran out of memory while loading a world.** Its sound library reserves 32 buffers of 5 MB, and each of them cost a page table of 4 KB. Tables are smaller now (`mem.native_sparse`, `game.save`, `game.full`).

## The review

One fresh reviewer checked everything against the plan, with programs of their own; 63 cases of method handles matched real Java except for the four texts above. Six findings are fixed, each with a test that failed before:

| Defect | Test |
|---|---|
| A sound lost its rest if it ran dry while its next piece was read from the card | `sound.stall.reading` |
| Taking buffers back from a looping queue crashed the VM | `sound.loop.queue`, `al.Queue` |
| **Memory was silently damaged** if the card was pulled between a write to the swap file and its confirmation, and put back | `swap.sync` |
| After `AL.destroy` and `AL.create`, up to 0.15 s of old sound was heard | `sound.again` |
| The position in a looping sound or in a queue was wrong | `sound.loop.queue` |
| After an exchange of the card, a program's file, the log or the clock could be written to the wrong card | `swap.other` |

## Memory

PSRAM with the C stack: 6,999 KB of 7,000. Flash: 6.0 MB of 7.4, of it 373 KB of code. On-chip: 239 KB of 364; the JIT design wants 96 of the rest.

After loading, walking, digging and saving, 66 KB of the VM's fixed memory are left. If the game's 96 MB of objects were ever full and scattered, up to 62 KB more would be needed, so it is close. `-Xstats` shows what is left at the end of a run.
