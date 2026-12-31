# JVM milestone 3 (real programs) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** ordinary Java 8 programs run on the MPC-2350, and `javac` compiles a program there that then runs there.

**Architecture:** one C layer, `files.c`, gives Java open files on top of the firmware's path-based calls. OpenJDK's own Linux library classes sit on it unchanged. The VM gets its own unzip code, a real class loader for programs, and lambdas. The board gets keyboard input and a command prompt.

**Tech Stack:** as in milestone 2 (C11, Arm GCC through `build_narm.py`, Unicorn through `narm_emu.py`, Python 3.14), plus the library of Zulu 8 for Linux.

**Spec:** `docs/2026-12-27-jvm-design.md`. State of the VM: `docs/milestone1-results.md`, `docs/milestone2-results.md`.

## Two things Enzo decides

1. **A download, before Task 1:** `zulu8.96.0.205-ca-jre8.0.504-linux_x64.tar.gz` from `cdn.azul.com`, 42 MB. It is the Linux twin of the installed Windows Java, the same version. The design planned this. The Windows library expects Windows paths and system calls, so without it, folders, `java.nio.file` and sockets would each need classes of our own.
2. **Lambdas move from milestone 8 to here** (Task 7). `java.time`, serialization and image reading in Java's own library use them, and so do most Java 8 programs. Without Task 7 the rest of the plan still works, `javac` included.

## What a trial showed

On 2026-12-27 a throwaway copy of the VM outside the project got crude file access and ran on the PC, with the board's 1,600 pages and a 32 MB heap. **Nothing of this ran on the board.**

**`javac` works already.** Its output for four source files was identical to real Java's, byte for byte.

| | Hello (1 line) | `Board.java` (140 lines) | `Library` + `T` (44 lines) |
|---|---:|---:|---:|
| Bytecodes | 53 million | 76 million | 121 million |
| Swap: pages read | 2,227 | 3,640 | 7,694 |
| Swap: write calls | 396 | 490 | 709 |
| Reads from class jars | 4,047 (14.6 MB) | 4,341 | 4,538 |
| Reads and writes of files | 237 | 276 | 409 |

- Reading classes is the largest cost: about four reads for each of the roughly 1,000 classes that are not in flash. Task 4 brings that to one or two.
- **Estimate for the board** at milestone 2's measured speeds, after Task 4: about 2 minutes for Hello, 3 to 4 for `Library`.
- `javac` keeps 765 classes (3.2 MB) from `tools.jar`. They stay on the card.

**Of 41 ordinary library features, 16 work** (list and programs: `docs/milestone3-features.txt`). The others fail for few reasons:

| Reason | Features | Task |
|---|---|---|
| Files, folders, `java.nio.file`, channels | 5 | 2, 3 |
| Compressed jars and zip | 3 | 4 |
| Programs have no class loader, so no resources | 7 | 5 |
| `sin`, `pow` and so on | 1 | 6 |
| `invokedynamic` | 4 | 7 |
| Random numbers, sockets, processes, stack traces of all threads | 4 | 8 |

(Management beans are left out; image reading is tried again after Task 7.) Thread pools, timers, fork/join, proxies, annotations, XML and logging already work.

**The firmware's file service has gaps** (read from `file_io_runtime.cpp`). `files.c` closes them:

| Missing | Answer |
|---|---|
| Open files: each call opens by path, 13 ms and more | four shared 4 KB buffers |
| Is it a folder? | size 0, and reading 2 bytes gives `". "` (SdFat reads folders as data). `/` always is |
| Shortening a file | to 0: create again. Otherwise copy to a second file and rename |
| Writing beyond the end | fill with zeros first |
| Renaming over an existing file | remove that one first |
| Dates, free space | a fixed date; 0 |
| Listing: entry *n* walks past the *n* before it | accepted. 109 entries are about 6,000 steps; Task 10 measures it |

## Global Constraints

- All paths are relative to `MPC-2350_Firmware/programs/jvm/` unless they start with `/` (the card) or `programs/`.
- No firmware and no FPGA change. The open-file service is not used.
- Nothing outside `programs/jvm/` changes. `build_narm.py` and `narm_emu.py` are imported as they are.
- All existing tests keep passing: 94 on the PC, 93 in each stress setting and `--aligned`, 69 on the emulator.
- Flash block under 7.4 MB, PSRAM data with the C stack under 7,000 KB, on-chip at most 256 KB. About 34 KB of PSRAM are free now, and the file buffers and tables need about 25. If that is too tight, `FRAMES` goes from 1,600 to 1,590. Larger tables go into the VM's own pages.
- No `malloc` and no C library in the board build. On-chip variables cannot be `static`.
- C code keeps no real address across anything that could swap. Native methods never call Java; they return `NAT_CALL` or `NAT_WAIT`.
- Files from Azul, and `java.narm`, which contains OpenJDK classes, stay in the git-ignored `build/`.
- Each test command finishes in about a minute, with independent tests in parallel.
- Commit steps apply only if Enzo has asked for commits. Then name the paths explicitly.

**Choices made in this plan** (my calls)

- **Lambda classes are generated as class files in memory** and read by the VM's normal loader. The design said "without generating a class". This way needs no second kind of object, and the interpreter gets no new instruction.
- **`tools.jar` and `ct.sym` come from the installed Windows JDK.** They are plain Java and the same version.
- **Error numbers are Linux's**, because the library compares them.
- **The current folder on the board is `/java`.**
- **Not in this milestone:** prepared class images, memory-mapped files, file dates, real networking, method handles outside lambdas, serializing a lambda itself, management beans, starting a second program without restarting `java.narm`.

## Review Focus

1. **A program writes a file and ends without closing it, by `System.exit`, or by an uncaught exception:** everything written is on the card, as on a PC (Task 2).
2. **The card is full or pulled while a program writes:** the program gets an `IOException` with the reason. It does not see success (Task 2).
3. **The same file is open twice, or under two spellings (`A.txt`, `a.txt`):** a read sees what was just written (Task 2).
4. **A damaged or cut-off jar:** a Java exception or one clear message. No crash, no hang (Task 4).
5. **A program waits for a typed line while another thread computes, and the user switches programs or presses F4:** the thread goes on, the typed text is kept, and F4 ends it (Task 9).

## Files

| File | Responsibility |
|---|---|
| `src/files.h`, `files.c` (new) | open files, buffers, errors; the same on PC and board |
| `src/plat.h`, `plat_pc.c`, `board/plat_board.c` | path calls, keyboard, clock |
| `src/native_io.c` | `java.io` natives |
| `src/native_nio.c` (new) | `sun.nio.fs` and `sun.nio.ch` natives |
| `src/inflate.h`, `inflate.c`, `deflate.c` (new) | unzip and zip |
| `src/native_zip.c` (new) | `java.util.zip` natives |
| `src/jar.c` | index with sizes and positions, compressed entries, manifest |
| `src/fdlibm.c` (new) | `StrictMath` |
| `src/lambda.c` (new) | `invokedynamic` |
| `src/native_net.c` (new) | networking and processes that fail properly |
| `overlay/sun/misc/Launcher.java` | the program's class loader. The other three overlay classes go away |
| `src/board/console.c`, `main_board.c` | typing, prompt, `@` files |
| `tools/library.py` (new) | finds, checks and unpacks the library |
| `tests/feature_tests.py` (new), `tests/java/*.java`, `tests/board_tests.py` | tests |

---

### Task 1: The Linux library

**Files:** Create `tools/library.py`. Modify `tools/build_pc.py`, `tools/build_board.py`, `src/main.c`, `src/native_lang.c`, `tests/java_tests.py`. Delete `overlay/java/io/BoardFileSystem.java`, `overlay/java/io/DefaultFileSystem.java`, `overlay/sun/misc/OSEnvironment.java`.

**Needs Enzo's yes** for the download named above.

**Interfaces — Produces:** `library.HOME` (`build/library/jre`), `library.LIB` (`HOME/lib`), `library.ensure()`. `build_pc.RT` points into it. On the PC, `java.home` is `library.HOME`.

- [ ] **Step 1:** Download to `build/library/`, and compare the SHA-256 with the one in Azul's metadata (`https://api.azul.com/metadata/v1/zulu/packages/?java_version=8.0.504&os=linux&arch=x64`). `library.ensure()` unpacks `lib/` with Python's `tarfile` and `filter="data"`, and refuses another checksum. It never downloads by itself: without the file it stops and says what to fetch.
- [ ] **Step 2:** Test `library.names` in `tests/java_tests.py`: the Linux `rt.jar` holds `java/io/UnixFileSystem.class` and `sun/nio/fs/UnixNativeDispatcher.class`. Run `python tests/run_tests.py library`. Expected before Step 1's code: FAIL (no library).
- [ ] **Step 3:** Switch the build. The PC's root folder `/` is the root of the current drive, which Windows' own calls accept. `user.dir` is the current folder without its drive letter, with `/`.
- [ ] **Step 4:** `java.io.UnixFileSystem` natives `initIDs` and `getBooleanAttributes0` (returns 0 until Task 2).
- [ ] **Step 5:** Run `bash build/suite.sh` in its parts. Expected: 95/94/69. New class names in `tools/boot_classes.txt` through `build_board.py --classes`.
- [ ] **Step 6: Commit** `jvm: the Linux class library`.

### Task 2: Files

**Files:** Create `src/files.h`, `src/files.c`, `tests/unit/test_files.c`, `tests/java/Files1.java`, `tests/java/FilesEnd.java`. Modify `src/plat.h`, `src/plat_pc.c`, `src/board/plat_board.c`, `src/native_io.c`, `src/start.c`, `tools/board_emu.py`, `tests/board_tests.py`.

**Interfaces — Produces:**

```c
// plat.h. int results: 0 or a Linux error number. Paths are absolute, under 256 bytes.
typedef enum { PATH_NONE, PATH_FILE, PATH_FOLDER } PathKind;
int      plat_path(const char *path, PathKind *kind, uint32_t *size);      // PATH_NONE is no error
int32_t  plat_read_at(const char *path, uint32_t at, void *to, uint32_t bytes);          // bytes read, or minus the error
int32_t  plat_write_at(const char *path, uint32_t at, const void *from, uint32_t bytes); // at: at most the size
int      plat_create(const char *path);                                    // empty, also if it exists
int      plat_remove(const char *path);
int      plat_make_folder(const char *path);
int      plat_remove_folder(const char *path);
int      plat_rename(const char *from, const char *to);
void     plat_random(void *to, uint32_t bytes);                             // not for secrets
int32_t  plat_entry(const char *folder, uint32_t index, char *name, uint32_t size);      // 1; 0 after the last; minus the error

// files.h. fd results: 3 and up, or minus the error. 0 to 2 stay the console's.
enum { FO_WRITE = 1, FO_READ_WRITE = 2, FO_CREATE = 0100, FO_NEW = 0200, FO_EMPTY = 01000, FO_APPEND = 02000 };   // Linux's O_ values
int      file_open(const char *path, uint32_t flags);
int32_t  file_read(int fd, void *to, uint32_t bytes);
int32_t  file_write(int fd, const void *from, uint32_t bytes);
int32_t  file_read_at(int fd, uint32_t at, void *to, uint32_t bytes);      // the position stays
int32_t  file_write_at(int fd, uint32_t at, const void *from, uint32_t bytes);
int      file_seek(int fd, uint32_t at);
uint32_t file_position(int fd);
uint32_t file_size(int fd);
int      file_resize(int fd, uint32_t size);
int      file_sync(int fd);
int      file_close(int fd);
int      file_remove(const char *path);                                    // files and empty folders
int      file_rename(const char *from, const char *to);
void     files_end(void);                                                  // writes what is left; called by vm_exit
const char *file_error(int error);                                         // Linux's texts, "No such file or directory" and so on
```

Rules for `files.c`:

- At most 32 open files; then error 24.
- Four 4 KB buffers in PSRAM, shared, least recently used first. A buffer belongs to a path, not to an fd, so two openings of a file see the same bytes. Paths compare without regard to the case of `a`-`z`.
- Whole 4 KB blocks go straight to the caller's memory after the buffers of that path are written out.
- `file_close` and `file_sync` write that file's changed buffers and return the error. A write error found when another file needs the buffer is kept, and returned by the owner's next write, sync or close.
- `/dev/random` and `/dev/urandom` are files that give `plat_random` bytes. `/java/boot.jar` is the jar in flash, read-only. The swap file and `out.txt` give error 16 (busy).
- Over 2 GB or beyond: error 27.

- [ ] **Step 1: `tests/unit/test_files.c`,** on the PC's `plat_` calls in a temporary folder, with counters around `plat_read_at` and `plat_write_at`:
  - 10,000 one-byte reads of a 10,000-byte file make 3 platform reads; 10,000 one-byte writes make at most 3 writes;
  - written through one fd, read through a second one opened as `A.TXT` for `a.txt`: the new bytes;
  - `file_seek(fd, 9000)` on an empty file, one byte written: size 9,001, zeros before it;
  - `file_resize` from 10,000 to 5,000 and to 12,000: contents kept, zeros after;
  - `plat_write_at` made to fail with 28: the byte-wise writer gets `-28` at the latest from `file_close`;
  - `plat_random` twice gives different bytes;
  - rename onto an existing file replaces it; `file_remove` of a full folder gives 39; the 33rd open gives `-24`;
  - 200,000 random operations on 6 files against a plain memory model: equal after each `file_sync`.
- [ ] **Step 2:** Run `python tests/run_tests.py unit.files`. Expected: FAIL, `files.h` is missing.
- [ ] **Step 3:** Implement `files.c` and the PC's calls. Expected: PASS.
- [ ] **Step 4: `tests/java/Files1.java`:** `FileOutputStream` (new, append), `FileInputStream` (`available`, `skip`), `RandomAccessFile` (every method, `setLength` both ways), `File` (`exists`, `isDirectory`, `length`, `list` sorted, `mkdirs`, `renameTo`, `delete`, `createNewFile` twice, `createTempFile`), `FileReader`, `PrintWriter`, `Properties.store` and `load`, and the messages of opening a missing file and a folder. It prints no absolute path and replaces `\` by `/`. **`FilesEnd.java`:** writes 5,000 bytes in single bytes to `end.txt` without closing, then by its argument returns, calls `System.exit(3)`, or throws; the test compares the file.
- [ ] **Step 5:** Natives in `native_io.c` for `FileInputStream`, `FileOutputStream`, `RandomAccessFile`, `FileDescriptor`, `UnixFileSystem`. `getLastModifiedTime` gives 2000-01-01 for what exists; `setLastModifiedTime` and permissions report success without effect; `getSpace` 0. Expected: both programs equal real Java, also with `-Xframes=16 -Xnursery=2` and `-Xshake`.
- [ ] **Step 6: The board.** `plat_board.c` as the table above says. `board_emu.py` gets the firmware's `EXISTS`, `MKDIR`, `RMDIR`, `RENAME` and `DIR_ENTRY` with the firmware's results, folders that read as `". "`, and `full=N` (bytes until the card is full).
- [ ] **Step 7: Board tests** `files.same` (`Files1` equals the PC), `files.end` (three ways), `files.full` (`java.io.IOException: No space left on device`, status 1), `files.pulled` (`IOException`, no hang). Expected: PASS.
- [ ] **Step 8: Commit** `jvm: files`.

### Task 3: `java.nio.file` and channels

**Files:** Create `src/native_nio.c`, `tests/java/Files2.java`. Modify `tests/board_tests.py`.

**Interfaces — Consumes:** `files.h`. **Produces:** `void native_nio_start(void)`.

- [ ] **Step 1:** List the native methods of `sun/nio/fs/Unix*`, `sun/nio/fs/Linux*`, `sun/nio/ch/{IOUtil,FileDispatcherImpl,FileChannelImpl,NativeThread}` with `javap -p` from the Linux `rt.jar`. The list goes at the top of `native_nio.c`, each with "done", "refuses" or "nothing".
- [ ] **Step 2: `Files2.java`:** `Files.write`, `readAllLines`, `newBufferedReader`, `copy` (with and without `REPLACE_EXISTING`), `move`, `delete` of a missing file, `createDirectories`, `walkFileTree` (sorted), `newDirectoryStream` with a pattern, `size`, `isDirectory`, `isSameFile`, `toRealPath` compared with itself; `FileChannel` read, write, position, `truncate`, `transferTo`, scattering read; exception class names for a missing file and a full folder. Expected: FAIL, `UnsatisfiedLinkError`.
- [ ] **Step 3:** Implement. `stat` fills the mode from `UnixConstants`' values; links, owners and permissions refuse with error 95; `UnixNativeDispatcher.init` returns no extra abilities; `map0` throws `IOException`; `transferTo0` returns "unsupported", so that the library copies itself. Expected: PASS, also under stress and in the emulator (`nio.same`).
- [ ] **Step 4: Commit** `jvm: java.nio.file`.

### Task 4: Zip, and faster jars

**Files:** Create `src/inflate.h`, `src/inflate.c`, `src/deflate.c`, `src/native_zip.c`, `tests/unit/test_zip.c`, `tests/java/Zips.java`. Modify `src/jar.c`, `src/jar.h`, `tests/error_tests.py`.

**Interfaces — Produces:**

```c
typedef enum { INF_MORE_IN, INF_MORE_OUT, INF_DONE, INF_BAD } InflateResult;
// The state and its 32 KB window lie in the VM's memory at `state` (INFLATE_BYTES), so that they can be swapped.
void inflate_start(Ref state, bool wrapped);                               // wrapped: with zlib's header and checksum
InflateResult inflate_run(Ref state, const uint8_t **in, uint32_t *in_left, Ref to, uint32_t *to_left);
bool inflate_all(PlatFile *, uint64_t at, uint32_t packed, Ref to, uint32_t bytes);      // a whole jar entry
uint32_t crc32_of(uint32_t crc, Ref bytes, uint32_t count);
uint32_t adler32_of(uint32_t adler, Ref bytes, uint32_t count);

typedef struct { uint32_t at, packed, bytes, crc; uint16_t method, name_length; } JarEntry;
int  jar_open(const char *path);                                           // the VM's own copy if it already reads this jar
bool jar_find(int jar, const char *name, JarEntry *);
bool jar_entry(int jar, uint32_t index, char *name, uint32_t size, JarEntry *);
bool jar_attribute(int jar, const char *name, char *to, uint32_t size);    // from the manifest's main part, continued lines joined
```

- [ ] **Step 1: `test_zip.c`:** `inflate_run` against Python's `zlib` at levels 0, 1, 6, 9 for empty, 1 byte, zeros, text and random data up to 200 KB, fed in pieces of 1, 7 and 4,096 bytes; 2,000 damaged inputs (one byte changed or cut off): never a crash or a write outside, checked with `-fsanitize=address` if MinGW has it, else with guard pages; `deflate` output read back by `zlib`.
- [ ] **Step 2:** Implement `inflate.c`. `deflate.c` finds matches with a hash table and uses the fixed codes only (my call): its files are larger than real Java's, and every unzip reads them.
- [ ] **Step 3: The jar index.** One pass over the directory: the table is sized from the directory's length, not from a count. An index entry holds the hash, the position in the file, both sizes and the method, so finding a class does not read the directory again. A class of up to 7 KB comes with its local header in one read. Test `jar.reads` in `error_tests.py`: `-Xstats` prints `[stats] jars: N reads`, and `Hello` with nothing in flash needs at most 2 reads for each class plus the directory's.
- [ ] **Step 4:** Compressed classes, and `jce.jar` in the library path. Test: a program from a compressed jar, `errors.jar_cut` (the last 1,000 bytes missing) and `errors.jar_damaged` (a byte changed in a class): one message each, status 1 or 2.
- [ ] **Step 5: `Zips.java`:** `ZipFile` (entries in order, sizes, CRC, comment, missing entry), `JarFile` manifest, `ZipInputStream`, `ZipOutputStream` stored and compressed read back, `GZIPInputStream`, `GZIPOutputStream`, `Inflater` and `Deflater` used directly with small buffers, `CRC32`, `Adler32`, and the exception for a damaged file. Compare contents, not compressed bytes or sizes. Then `native_zip.c`. Expected: PASS, under stress and in the emulator (`zip.same`).
- [ ] **Step 6: Commit** `jvm: zip and compressed jars`.

### Task 5: Class loaders, resources, `-jar`

**Files:** Modify `overlay/sun/misc/Launcher.java`, `src/link.c`, `src/native_lang.c`, `src/native_reflect.c`, `src/launch.c`, `src/jar.c`. Create `tests/java/Loaders.java`, `tests/java/jar/` (sources of a small jar).

**Interfaces — Consumes:** `jar_open`, `jar_attribute`. **Produces:** loader number 1 is always the program's loader (`Launcher.AppLoader`); `launch_parse` accepts `-jar FILE`.

Rules:

- The VM finds and defines the program's classes itself, as today, with loader 1. No Java code runs for that. `AppLoader.loadClass` ends in the same C function.
- `getResource`, `ServiceLoader` and `ResourceBundle` use the library's own `URLClassPath` over the `-cp` list; for the library's own resources over `sun.boot.class.path`, which starts with `/java/boot.jar` on the board. Both are created when first needed.
- `getPackage()` works for both kinds; a library package has no version texts.
- `getProtectionDomain().getCodeSource().getLocation()` gives the jar or folder of the class.
- `-jar`: `Main-Class` and `Class-Path` from the manifest. Without `Main-Class`: `no main manifest attribute, in X.jar`, as Java says.
- Jar names are recognized in any case, which closes milestone 2's `.JAR` gap.

- [ ] **Step 1: `Loaders.java`:** `getClassLoader()` not null and equal to the context and system loader; its parent chain ends; `getResource`, `getResourceAsStream`, `getResources` from folder and jar; `ServiceLoader` with a file in `META-INF/services`; `ResourceBundle` with two locales; `URLClassLoader` over a jar, twice, giving two different classes; `Class.forName` with a loader; a subclass of `ClassLoader` that overrides `findClass`; packages; code source ends with the right name; `Normalizer` (its data lies in the library). Expected: FAIL.
- [ ] **Step 2:** Implement. Expected: PASS in all settings.
- [ ] **Step 3:** `-jar` tests in `error_tests.py`: runs with arguments and a `Class-Path`; no main attribute; missing file (`Error: Unable to access jarfile X.jar`).
- [ ] **Step 4:** Emulator tests `loaders.same` and `loaders.jar`. `Hello`'s bytecodes may grow by at most 20 % over the 76,597 of milestone 1.
- [ ] **Step 5: Commit** `jvm: class loader, resources, -jar`.

### Task 6: Mathematics

**Files:** Create `src/fdlibm.c`, `tests/java/Maths.java`. Modify `src/native_lang.c`.

- [ ] **Step 1: `Maths.java`:** for each `StrictMath` function (`sin cos tan asin acos atan atan2 exp expm1 log log10 log1p pow sqrt cbrt hypot sinh cosh tanh IEEEremainder`): NaN, infinities, both zeros, the smallest and largest numbers, multiples of π/2, large angles up to 1e300, and 20,000 pseudo-random bit patterns. It prints a 64-bit sum of the results' bits per function, with every NaN counted as the same. Expected: FAIL.
- [ ] **Step 2:** Translate `java/lang/FdLibm.java` from the installed `C:/Program Files/Zulu/zulu-25/lib/src.zip` to C. It is OpenJDK's Java version of the same fdlibm that Java 8 uses. Keep its license header. `Math.x` and `StrictMath.x` use the same function.
- [ ] **Step 3:** Expected: equal sums, also `--aligned` and in the emulator (`java.Maths`), which checks the board's `double` routines too. `Math.sin` on a PC can differ from ours in the last bit, because desktop Java uses the processor; Java allows that.
- [ ] **Step 4: Commit** `jvm: StrictMath`.

### Task 7: Lambdas

**Files:** Create `src/lambda.c`, `src/lambda.h`, `tests/java/Lambdas.java`, `tests/java/Streams.java`. Modify `src/resolve.c`, `src/interp.c`, `src/classfile.c`, the milestone table and section 4 of the design.

**Interfaces — Produces:**

```c
// The static method that a call site runs from then on; it takes the captured values and returns the object.
// False: something was thrown, or a frame was pushed; then the instruction is repeated.
bool lambda_site(Thread *, Ref cls, uint32_t cp_index, Ref *factory);
```

The trial counted 488 call sites in `rt.jar` and `tools.jar`. All use `LambdaMetafactory.metafactory` or `altMetafactory`, with method kinds 5 to 9. So:

- On its first run, a site makes a class file in the VM's memory: `Outer$$Lambda$N`, final and synthetic, with the interface, `altMetafactory`'s marker interfaces, one final field for each captured value, a constructor, the static method `make`, the interface's method and its bridges.
- The method loads the captured fields, then its arguments cast, boxed, unboxed or widened as `LambdaMetafactory`'s documentation says, calls the target by its kind (5 virtual, 6 static, 7 special, 8 `new`, 9 interface), and converts the result.
- Without captured values `make` returns one object, made once.
- The class goes through `class_prepare` and `class_link` with the loader of the outer class, and is not entered under its name. The VM checks no access when linking, so private `lambda$main$0` methods need nothing special.
- The site then becomes a call of `make`, through the interpreter's existing static call.
- Any other bootstrap method: `InternalError: this use of invokedynamic is not supported yet: Class.method`.

- [ ] **Step 1: `Lambdas.java`:** no captures (the same object twice), captures of every primitive type and a reference, `this`, method references of all five kinds, constructor and array constructor references, boxing, unboxing and widening in arguments and results, `void` from a value, generic interfaces with bridges, an intersection cast (`(Runnable & java.io.Serializable)`), default methods on the result, a lambda in an interface, in a static initializer, recursion, exceptions with their stack trace's method names, 1,000 calls of one site. **`Streams.java`:** `map`, `filter`, `sorted`, `collect(groupingBy)`, `IntStream`, `flatMap`, `reduce`, `Optional`, `Comparator.comparing().thenComparing()`, `CompletableFuture`, `java.time`, serializing an `ArrayList`. Expected: FAIL, `invokedynamic is not supported yet`.
- [ ] **Step 2:** Implement. Expected: PASS in all settings, `-Xgc-always` above all.
- [ ] **Step 3:** Emulator tests `java.Lambdas`, `java.Streams`.
- [ ] **Step 4: Commit** `jvm: lambdas`.

### Task 8: The rest, and the feature list as tests

**Files:** Create `src/native_net.c`, `tests/feature_tests.py`. Modify `src/native_thread.c`, `tests/run_tests.py`, `tests/board_tests.py`.

- [ ] **Step 1: `feature_tests.py`** makes a program and work folder for each line of `docs/milestone3-features.txt`, as its header says, and compares output and status with real Java. All must pass except `Mgmt` and `PngRead`. Expected now: FAIL for `Exec`, `SecRand`, `Socket`, `Stacks`.
- [ ] **Step 2:** Implement:
  - whatever `SecureRandom` still lacks over `/dev/random`. On the board `plat_random` (Task 2) is a hash over the microsecond counter and the times of card reads, and the README says that it is not for secrets;
  - `Thread.dumpThreads`;
  - host names give `UnknownHostException`; a socket gives `SocketException: Network is unreachable`; `exec` gives `IOException: Cannot run program "nothing": error=2, No such file or directory`. For `Socket` and `Exec` only the exception's class is compared.
- [ ] **Step 3:** Try `PngRead`. If only empty `initIDs` methods are missing, add them. Otherwise leave it to milestone 5, which has a small PNG reader of its own, and say so in the results.
- [ ] **Step 4:** Run the list on the emulator too (`python tests/board_tests.py feature`). `--classes` takes these programs into account. Flash block still under 7.4 MB.
- [ ] **Step 5: Commit** `jvm: feature tests`.

### Task 9: Keyboard, prompt, clock

**Files:** Modify `src/board/console.c`, `console.h`, `plat_board.c`, `main_board.c`, `src/native_io.c`, `src/plat.h`, `tools/board_emu.py`, `tests/board_tests.py`.

**Interfaces — Produces:**

```c
// plat.h
int32_t plat_in(void *to, uint32_t bytes);      // -1: nothing typed yet; 0: the end
// console.h
int32_t console_line(char *to, uint32_t size);  // -1 until Enter; -2: the end was typed
```

- Typing: letters appear at the cursor; Backspace deletes; Enter ends the line; Ctrl+D on an empty line is the end of input. Typed lines go into `out.txt` as well. Lines hold up to 500 letters.
- `System.in.read` waits with `NAT_WAIT` and looks again every 20 ms, so other threads run on. `available()` tells the truth.
- **Start:** with `/java/run.txt`, as today. Without it the screen lists the `.jar` files in `/java` and asks `java `. The answer is a command line, for example `-jar game.jar` or `Hello`.
- **`@name`** before the main class stands for the first line of `/java/name.txt`. The card gets `javac.txt`: `-cp lib/tools.jar com.sun.tools.javac.Main -d classes`. So `@javac src/Hello.java` compiles.
- The default class path is `classes`, seen from `/java`.
- **Clock:** `/java/clock.txt` holds the milliseconds since 1970. It is written at the end and every ten minutes, and read at the start. A missing, damaged or older one than the build gives the build date.

- [ ] **Step 1: Board tests:** `in.lines` (`Scanner` sums typed numbers, with a Backspace), `in.threads` (a second thread counts on during the wait), `in.end` (Ctrl+D), `in.focus` (half a line typed, focus lost and back: the text is there and the line complete), `in.close` (F4 during the wait: ends within 250 ms, log closed), `prompt.run`, `prompt.at`, `prompt.list`, `prompt.wrong` (`@nothing`: a message naming `/java/nothing.txt`), `clock.goes_on` (two starts: the second is later), `clock.damaged`. `board_emu.py` gets `typed={time: "text"}`. Expected: FAIL.
- [ ] **Step 2:** Implement. Expected: PASS, and all 69 old board tests.
- [ ] **Step 3: Commit** `jvm: keyboard and prompt`.

### Task 10: `javac`, and the card

**Files:** Create `tests/javac_tests.py`, `tests/java/Real.java`. Modify `tools/build_board.py`, `tools/board_report.py`, `tests/board_tests.py`.

- [ ] **Step 1: `javac_tests.py`:** our VM's `javac` compiles every file in `tests/java`, in groups run in parallel, with 1,600 pages and a 32 MB heap. Every class file equals real `javac`'s, byte for byte. A program with two errors gives the same messages and status 1. Then `Hello`, compiled so, runs.
- [ ] **Step 2: Emulator test `javac.hello`:** `@javac src/Hello.java`, then a second start with `Hello` on the same files prints `hello from the board`. Time limit five minutes in the background if it needs more than one; `[stats]` recorded.
- [ ] **Step 3: `Real.java`** for the board, each part timed and checked: writes, reads back, appends, renames and deletes a 100 KB file byte by byte and in blocks; lists `/java/classes`; reads a compressed jar; four threads that add up under a lock; a stream; reflection; `sin`. It ends with `all right` or the parts that were wrong.
- [ ] **Step 4: The card.** `build_board.py --card` writes `build/board/card/java/`: `java.narm`, `classes/`, `src/Hello.java`, `javac.txt`, `real.txt` (`-Xstats Real`), `README.txt`. With `--library` it also copies `lib/` there from `build/library` and from the installed JDK (`tools.jar`, `ct.sym`); about 110 MB (estimate), only into the git-ignored folder. No `run.txt`, so the prompt appears.
- [ ] **Step 5:** `ct.sym` must be found: `java.home` is `/java`, and `javac` looks in `lib/ct.sym` below it, or beside a folder named `jre`. The emulator test proves it.
- [ ] **Step 6:** `board_report.py` also reads `Real`'s log and `javac`'s `[stats]`. Test on the emulator's logs.
- [ ] **Step 7:** The whole suite in its parts, then `docs/milestone3-results.md` up to the board's numbers.
- [ ] **Step 8: Commit** `jvm: javac and the card for milestone 3`.

### Task 11: The board run

**Needs Enzo.**

- [ ] **Step 1: Hand over** the folder and these steps:
  1. Delete `/java` on the card, then copy `build/board/card/java` to its root.
  2. Start `/java/java.narm`, type `@real`, wait for the end, press Escape, keep `/java/out.txt`.
  3. Start it again, type `@javac src/Hello.java`, keep `out.txt` again.
  4. Start it again and type `Hello`.
  5. Send both files, and what step 4 showed.
- [ ] **Step 2:** If something fails, superpowers:systematic-debugging: reproduce it in the emulator before changing code.
- [ ] **Step 3:** Put the measured times into `docs/milestone3-results.md`, with the estimates that were wrong. Update the design: section 6 (the library in use now), "How it is used" (the prompt), and lambdas in the milestone table.
- [ ] **Step 4: Commit** `jvm: milestone 3 results`.

**Milestone 3 is done when** `Real` says `all right` on the MPC-2350, and `Hello`, compiled there by `javac`, runs there.

**What the numbers decide:** whether `javac`'s time justifies an index file for the library jars or the open-file service, and whether the listing time needs a firmware change.
