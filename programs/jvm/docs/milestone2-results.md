# Milestone 2 results: the VM on the MPC-2350

Run on the board by Enzo on 2026-12-27: `java.narm` with `-Xstats -cp /java/classes Board`, and the three library jars on the card. It ended with status 0, `numbers ok` and `memory ok`. **Milestone 2 is done.**

Labels: **measured** (on the board), **emulator**, **estimate**.

## Same behavior as in the emulator

Apart from the times, the board's log is identical to the emulator's, line for line. That includes the counts: 2,483 pages read back, 2,544 pages written in 318 calls, 13 collections of new objects, no full collection. The sums over `int`, `long`, `float` and `double` arithmetic equal real Java's.

## Speed (measured)

One round of each loop. The bytecodes per round are counted on the PC; `python tools/board_report.py out.txt` makes this table.

| Loop | Bytecodes | µs a round | Million bytecodes a second |
|---|---:|---:|---:|
| empty | 5 | 0.66 | 7.6 |
| `int` arithmetic | 17 | 1.16 | 14.7 |
| `long` arithmetic | 18 | 1.43 | 12.6 |
| object fields | 21 | 1.75 | 12.0 |
| static call | 12 | 3.14 | 3.8 |
| interface call | 19 | 4.44 | 4.3 |
| `double` multiply and add | 11 | 2.32 | 4.8 |
| `double` divide and add | 11 | 4.51 | 2.4 |
| `float` multiply and add | 11 | 0.95 | 11.6 |
| new array of 4 | 11 | 2.14 | 5.2 |

Worked out from these (estimate): a call with its return costs about 2.2 µs, a `double` addition or multiplication about 0.75 µs, a `double` division about 2.9 µs.

## Card (measured)

| | |
|---|---:|
| Swap: read one 4 KB page | 13.5 ms |
| Swap: write eight pages in one call | 38.5 ms |
| Fill 8 MB of arrays (more than fits) | 6.6 s |
| Read all 8 MB back in order | 37.0 s |
| 500 random blocks of the 8 MB, most still in memory | 1.9 s |
| First class from `rt.jar` | 13.3 s |
| Second class from `rt.jar` | 0.28 s |

The first class is slow because the VM reads the jar's whole directory first: 1.8 MB with 19,607 entries, twice (once to count, once to build the index), in 464 reads of 8 KB. That is about 28 ms per read. The directory lies 58 MB into the file, and today's file calls follow the file's cluster chain from the start each time (cause read from the source, not measured separately). Reading it once would save about half. Programs whose library classes are all in flash never pay this.

## Start-up and the whole run (measured)

Java starts in 1.4 s, from the VM's start until `main`. The whole test took 67.6 s, of which 45.8 s was swapping and 13.3 s the first class from `rt.jar`.

## Memory

| | |
|---|---:|
| Code in flash | 155 KB |
| `java.narm`, with 674 library classes | 2.64 MB |
| On-chip memory | 221 KB (limit 256) |
| PSRAM, with 6,820 KB of pages | 6.9 MB |
| C stack used in this run | 6 KB of 24 (emulator) |

## What this means for Minecraft

Making the world of 17×17 chunks takes 11.0 billion bytecodes in the game's own classes (milestone 1 design, measured on the PC).

| | Estimate |
|---|---:|
| Interpreting, from the mix of calls, `double` and other bytecodes | 30 to 45 minutes |
| Swapping with today's file calls | 4 to 7 minutes |
| Swapping with the open-file service | about 2 minutes |

- Not included: work inside the Java library, and slower memory. These loops fit in on-chip memory; Minecraft's data will not, so the real time will be longer.
- **Calls are the largest single cost,** about 15 of those minutes although only 3.6 % of the bytecodes are calls.
- **The open-file service saves minutes, not hours,** on world generation. Playing may swap more; milestone 4 measures that.

## Estimates that were wrong

| Estimate | Measured |
|---|---|
| 3 to 10 million bytecodes per second | 2.4 to 14.7; the middle was right |
| 12.0 ms per 4 KB read | 13.5 ms in the swap file |
| Write times unknown | 38.5 ms for 32 KB, close to a 32 KB read (31.8 ms) |
| "About 10 s" for `rt.jar`'s directory | 13 s |
