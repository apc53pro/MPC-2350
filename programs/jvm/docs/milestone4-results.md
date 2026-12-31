# Milestone 4: Minecraft's own world in the VM

2026-12-27. Checked on the PC and in the ARM emulator. **Not yet run on the board.**

## Result

Minecraft 1.0's own classes, unchanged, from the user's jar, make the same world in this VM as in real Java 8. Every block, light value, animal, height and tile entity is compared.

| What | Compared with real Java 8 |
|---|---|
| 17×17 chunks, the size the game prepares at its start | the same |
| 40 and 100 world ticks after that, with a player and animals | the same (see "Dice" below) |
| Saving to region files and loading again, 3×3 chunks | the same, and the files are as small: 32,729 bytes of chunks against 32,785 |
| One chunk and those it needs, `java.narm` in the ARM emulator with the board's memory | the same |
| 3×3 chunks in the emulator | the same |

**Dice:** two runs of real Java do not agree with each other once time passes: the game rolls some dice without a fixed start value, and Java 8 orders some hash tables by object addresses. For runs with ticks, `MakeWorld` renames three library classes in the game's lists of constants (`Random`, `HashMap`, `HashSet`), in both Java and the VM. Generation without ticks uses the classes as they are.

## What had to be added

- **A page store** (`src/store.c`, `src/squeeze.c`): pages that are pushed out are squeezed and stay in memory. Setting `-Xstore=`; on the board 1,600 KB of plain pages and 4,480 KB of squeezed ones. Any program profits, not only Minecraft.
- **Zipping like zlib's** (`src/deflate.c`): it used fixed codes, and saved chunks were 1.8 times too large. Sizes now match real Java's at levels 1, 6 and 9.
- **Swap file:** it is packed again only when it is mostly holes. That saves write calls.
- **The largest heap is 64 MB** on the board (it was 32).

A bug on the way: the list of code lengths in a squeezed page could be longer than its buffer. It showed as damaged class files. `squeeze.gaps` tests that case.

## Swapping

Counted with 17×17 chunks. The minutes are estimates: 13.5 ms per page read and 38.5 ms per write call, as measured on the board in milestone 2.

| | Without the store (1,558 pages) | With it (400 pages + 4,480 KB) |
|---|---:|---:|
| Making the chunks: page reads | 84,962 | 36,105 |
| Making the chunks: write calls | 16,024 | 1,988 |
| ... time at the card on the board | 29 min | about 9.5 min |
| One tick with a player: page reads | about 6,400 | about 1,130 |
| One tick with a player: write calls | not separated | about 80 |
| ... time at the card on the board | 86 s for the reads alone | about 18 s |

- A tick reads so much because the game touches 361 chunks around the player in each one.
- **Computing:** 12.3 billion bytecodes for the chunks, about 21 million per tick. At the measured 4 to 12 million per second that is 17 to 51 minutes, and 2 to 5 seconds per tick.
- **Not measured:** what squeezing costs on the board. A tick squeezes about 2,600 pages and unpacks about 10,400. On the PC the chunks took 42 s without the store and 44 to 62 s with it, depending on what else ran.
- The open-file service (`OPEN_FILE_DESIGN.md`) would shorten each read by about 9 ms, so it would help here more than anything else. It is still only a design.

## Tests

| Run | Passed | Failed |
|---|---:|---:|
| Normal | 193 | 0 |
| 24 pages, 2 for new objects, 128 KB store | 191 | 0 |
| 100 pages, 1 MB store | 191 | 0 |
| 64 pages, 256 KB store, pages moved all the time | 191 | 0 |
| The same, and a collection at every step | 190 | 0 |
| Stops at misaligned accesses | 192 | 0 |
| Compiler tests (`javac_tests.py`) | 33 | 0 |
| Board emulator | 149 | 0 |

- `FullKeep` with a collection at every step first ran out of its 150 s. It needs 290 s with the store and passes with a longer limit.
- In the board run `stats` failed first, because the test expected a line that is missing without the store. The test was corrected and repeated, not the whole suite.
- The tests that need the game are skipped, with a message, if its jar is missing. The jar is read from `%APPDATA%/.minecraft` and never copied into this folder.

## Memory

PSRAM with the C stack: 6,999 KB of 7,000. On-chip memory: 236 KB of 256. Code in flash: 253 KB.

## The run on the board

The card folder has a new command, `@world`: it makes 3×3 chunks, 355 million bytecodes and about 530 page reads, so one to two minutes plus squeezing. It needs the user's `1.0.jar` as `/java/mc.jar`. Its `out.txt` can be compared with `build/pc/game/expected-1-0-False`.
