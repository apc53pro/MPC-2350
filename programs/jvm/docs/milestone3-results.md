# Milestone 3 results: real programs

State on 2026-12-27: everything is built and passes on the PC and in the emulator. **It has not run on the real board yet.** Milestone 3 is done when `Real` says `all right` there and a program compiled there runs.

Labels: **measured** (on the board), **emulator**, **PC**, **estimate**.

## What works now

- **The class library is the one for Linux.** Files, folders, `java.nio.file`, channels and mapped files (read-only; private maps are copies).
- **Jars:** stored and compressed, `-jar`, `Class-Path`, resources, class loaders of the program's own. Reading, writing, gzip and checksums from Java.
- **Lambdas and method references,** and what is built on them: streams, `CompletableFuture`, `java.time`. A call site makes its small class once; later runs are a plain static call. Serializable lambdas work too.
- **Mathematics** equal to real Java's in 760,000 random calls of 19 functions, bit for bit (PC).
- **All 41 ordinary library features** of `milestone3-features.txt`, on the PC and in the emulator. Before this milestone 16 of them worked.
- **Open files as on Linux:** a program may delete, replace or rename a file that is still open. Up to 288 files and 168 jars can be open; forgotten ones are closed by the collector.
- **Keyboard:** `System.in`, line editing, Ctrl+D. Other threads run on while a program waits.
- **Prompt:** without `/java/run.txt` the VM asks what to run. `@name` stands for the first line of `/java/name.txt`.
- **`javac`** runs in the VM. It compiles every program in `tests/java` (32) to the same bytes as real Java's, and gives the same error messages (PC). In the emulator it compiles a program with a lambda, which then runs.

## What does not work

- No network: a socket gives `Network is unreachable`, a host name other than `localhost` is unknown. No other programs can be started.
- `invokedynamic` other than lambdas, and `java.lang.invoke` as a library, stop with a clear message.
- Letters outside ASCII cannot be typed, because the firmware's keyboard gives none.
- The clock loses the time while the computer is off. `/java/clock.txt` can be corrected by hand.
- Random numbers are not fit for secrets.
- The free space on the card is not known; Java always hears 1 GB. A full card gives an `IOException` when it is written to.
- `Inflater.setDictionary` does not notice a wrong dictionary, there is no `WatchService`, and the system class loader's `getParent()` is null.
- After the card has been pulled, files stay unreachable until the VM is started again.

## `javac` on the board (estimate)

Counts from the emulator for `@javac src/Hello.java`, and the times per call measured in milestone 2:

| | Count | Each | Together |
|---|---:|---:|---:|
| Swap: pages read | 3,948 | 13.5 ms | 53 s |
| Swap: write calls | 583 | 38.5 ms | 22 s |
| Reads of `tools.jar`, `ct.sym`, `rt.jar` and others | about 1,700 | 14 to 28 ms | 24 to 48 s |
| Bytecodes | about 53 million | 4 to 12 million a second | 5 to 13 s |
| **All** | | | **about 2 minutes** |

The board run replaces this table with measured times.

## Memory (from the build)

| | |
|---|---:|
| Code in flash | 248 KB |
| `java.narm`, with 1,675 library classes | 6.2 MB (limit 7.4) |
| On-chip memory | 221 KB (limit 256) |
| PSRAM with the C stack | 6,999 KB (limit 7,000), of which 6,232 KB are pages |

Classes for XML, pictures, AWT and management are not in flash. Programs that use them read them from `rt.jar`, and the first such class costs the reading of the jar's directory, 13 s in milestone 2.

