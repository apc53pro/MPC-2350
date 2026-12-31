# Milestone 1 results: the VM on the PC

Measured on 2026-12-27 on the PC, with the class library of the installed Zulu 8 (Windows). Nothing has run on the board yet.

## Tests

`python tests/run_tests.py` compares output, error output and exit status with real Java 8.

| Setting | Passed |
|---|---|
| normal (1,600 pages of RAM) | 78 of 78 |
| `-Xframes=16 -Xnursery=2` (64 KB of pages) | 77 of 77 |
| `-Xgc-always` (a collection at every allocation) | 77 of 77 |
| `-Xshake` (pages move after every native call) | 77 of 77 |
| `-Xshake -Xgc-always` | 77 of 77 |

The 78th is the coverage check, which runs only in the normal setting: all tests together execute all 201 bytecodes of Java 8 other than `invokedynamic`. `Garbage` and `FullKeep` run with smaller counts under `-Xgc-always` and `-Xshake`, and `FullKeep` also with 16 pages (its full size gives the right answer there too, but takes 48 s). Most Java programs run twice, with and without the library's startup.

## Hello world

- 76,597 bytecodes, from the first class to the end of the program
- 1.2 MB of class data, about 157 KB of live objects after a full collection (measured with a second program that collects first)
- Page traffic (4 KB pages):

| Pages of RAM | Reads | Writes | Write calls |
|---|---|---|---|
| 1,600 (6.4 MB) | 0 | 0 | 0 |
| 256 (1 MB) | 795 | 760 | 95 |
| 64 (256 KB) | 20,241 | 14,144 | 2,435 |
| 16 (64 KB) | 47,818 | 26,432 | 7,055 |

These count only the swap file. Reading classes from `rt.jar` comes on top, and so do the VM's own tables, which are not in these pages. The time a bytecode takes on the board is not known yet, so there is no startup time either.

## Not there yet

Each of these stops with an error that names what is missing, except where noted.

- Files from Java: `File.exists()` says no for every path; opening one fails. `DecimalFormat`, `MessageFormat`, `Scanner` and date formats need two data files of the library, so they fail too.
- `invokedynamic`, so no lambdas. `ObjectInputStream` uses one and does not start.
- `Math.sin` and similar. `StrictMath.log` and `sqrt` are there because the library needs them.
- `getClassLoader()` returns null for the program's classes, and `getResource` finds nothing.
- Compressed jars. The library's `jce.jar` is one, so there is no `javax.crypto`.

## Differences from Java

- No bytecode verifier, by design: a damaged class that still parses can stop or crash the VM.
- No access checks when classes are linked. Reflection does check.
- An exception's catch type that was never loaded is compared by name.
- A method frame over one page (about 1,000 slots) throws `InternalError: frame too large`.
- If all threads wait for each other, the VM ends with a message. Java would hang.
- Interned strings are never collected.
- At most 511 threads, 255 class loaders and, for interfaces with default methods, 64 superinterfaces considered at initialization.
- Line numbers in stack traces can be wrong in methods whose internal form exceeds 65,535 units.
- Failures of the launcher (no main class, no `main`) are worded slightly differently.
- Old objects never move, so a heap with many holes can refuse a large array that Java would still fit. The program gets an `OutOfMemoryError` it can catch.
- `OutOfMemoryError` can come before objects waiting for `finalize()` have been given back.
- Clones of objects with `finalize()` are not finalized.
- `getPackage()` returns null for every class.
- Reading `System.in` stops all Java threads until input arrives.
- `-Xframes=1048576`, the largest value accepted, crashes the VM.

## Review

One fresh reviewer read all the code and ran about 35 programs against real Java. Two critical and seven important defects were found and fixed, each with a test that failed first: `Invoke`, `Refs`, `Defaults`, `FullKeep`, `Causes`, `errors.changed` and `errors.swap_left`. Undoing any of the five fixes that share `Invoke`, `Refs` and `FullKeep` makes its test fail again.
