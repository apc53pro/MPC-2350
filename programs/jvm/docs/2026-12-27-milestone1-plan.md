# JVM milestone 1 (the VM on the PC) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** a Java 8 VM that runs on the PC and prints the same output as real Java 8 for hello world and a bytecode test suite, also with only 16 pages (64 KB) of RAM for pages.

**Architecture:** portable C11. All Java-visible memory (objects, class data, stacks) lives in a 32-bit address space of 4 KB pages behind one memory manager, which swaps to a file. An interpreter with its own threads runs on top. OpenJDK 8's `rt.jar` is the class library, with a few replacement classes.

**Tech Stack:** C11 with GCC (`/c/msys64/mingw64/bin/gcc`, 16.2), Python 3.14 for building and testing, Zulu 8 (`C:\Program Files\Zulu\zulu-8`) as the reference Java and the source of `rt.jar`.

**Spec:** `programs/jvm/docs/2026-12-27-jvm-design.md`

## Global Constraints

- All paths below are relative to `MPC-2350_Firmware/programs/jvm/`.
- Page size 4 KB. The first 1 MB of the address space is never mapped. References are 4 bytes.
- No game-specific code. No Mojang files in the repository.
- `rt.jar` is read from the Zulu folder and never copied into the repository.
- C code never calls Java. C code never keeps a real address across anything that can swap, unless the page is locked.
- The same sources must later build for the RP2350: no `malloc` outside `plat_pc.c`, no threads of the operating system, no `long double`, no code that assumes 64-bit pointers.
- Compile with `-std=gnu11 -Wall -Wextra -Werror -O2`. The interpreter may use GCC's computed `goto`.
- The full test run takes about a minute or less, with independent tests running in parallel.
- Commit steps apply only if Enzo has asked for commits. Then name the paths explicitly, because the repository holds other unfinished work.

**Choices made in this plan** (my calls)

- **The installed Windows `rt.jar` is used for now,** with three replacement classes. The design names a Linux build. Its advantage is `java.nio.file`, which milestone 3 needs, so the download is decided there.
- **The program's class is loaded by the boot loader** from `-cp`. Java's own `Launcher` needs files, jars and `java.nio`, so it comes in milestone 3.
- **Not in this milestone:** prepared images, compressed jars, `invokedynamic`, `Math.sin` and similar, file access from Java, class unloading. Each throws an error that names what is missing.
- **A method frame must fit in one page.** The largest in `java.lang`, `java.util` and `java.io` needs 48 slots (measured). A larger one throws `InternalError: frame too large`.

## Review Focus

1. **Endless recursion:** the program gets a `StackOverflowError`, can catch it, and carries on (Task 6).
2. **The heap is full:** `OutOfMemoryError` is thrown, can be caught, and memory freed afterwards is usable again (Task 5).
3. **A reference held only by C code while the collector runs:** the object survives and the C code sees its new place (Task 7).
4. **The swap file cannot be created or written:** one clear message and exit status 2, not a crash (Task 1).
5. **A missing, damaged or too new class file, or no `main`:** the same kind of error as Java, with the class name (Task 7).

## Files

| File | Responsibility |
|---|---|
| `src/vm.h` | settings, common types, `vm_fatal` |
| `src/plat.h`, `src/plat_pc.c` | everything asked of the machine: files, time, output, one block of RAM |
| `src/mem.h`, `src/mem.c` | pages, lookup, eviction, swap file |
| `src/jar.c`, `src/jar.h` | finds classes in folders and uncompressed jars |
| `src/classfile.c`, `src/symbol.c` | reads `.class` files into the address space; interned names |
| `src/class.h`, `src/link.c` | class records, lookup, field layout, method tables |
| `src/rewrite.c` | bytecode to internal form, `jsr` copies |
| `src/heap.h`, `src/heap.c`, `src/gc.c`, `src/refmap.c` | objects, collection, references on stacks |
| `src/thread.h`, `src/thread.c` | Java stacks, frames, switching, locks |
| `src/interp.c`, `src/throw.c` | the interpreter; exceptions and stack traces |
| `src/native.h`, `src/native_*.c` | native methods, by package |
| `src/main.c` | command line |
| `overlay/` | replacement Java classes |
| `tools/build_pc.py` | builds `build/pc/java.exe` and compiles `overlay/` |
| `tests/run_tests.py`, `tests/unit/`, `tests/java/`, `tests/gen/` | tests |

---

### Task 1: Pages, swapping and the test runner

**Files:** Create `src/vm.h`, `src/plat.h`, `src/plat_pc.c`, `src/mem.h`, `src/mem.c`, `tools/build_pc.py`, `tests/run_tests.py`, `tests/unit/test_mem.c`, `.gitignore` (`build/`).

**Interfaces — Produces:**

```c
typedef uint32_t Ref;                       // an address in the VM's space; 0 is null
typedef struct {
    uint32_t frames;                        // pages of RAM, at least 16
    uint32_t nursery_pages;                 // part of them, for new objects
    uint32_t heap_max;                      // bytes
    const char *swap_path;
    bool gc_always, shake;                  // stress: collect at every allocation; move pages after native calls
} VmConfig;
_Noreturn void vm_fatal(const char *format, ...);          // message on stderr, exit status 2

enum { PAGE = 4096, NULL_END = 0x00100000,
       CLASS_AT = 0x01000000, STACK_AT = 0x10000000, NATIVE_AT = 0x20000000, HEAP_AT = 0x40000000 };
void  mem_start(const VmConfig *);
void *mem_host(Ref at, bool write);         // valid until the next mem_ call; NULL below NULL_END
void *mem_lock(Ref at, bool write);         // the page stays put until mem_unlock; may be nested
void  mem_unlock(Ref at);
void  mem_read(Ref from, void *to, uint32_t bytes);        // may cross pages, as may the next three
void  mem_write(Ref to, const void *from, uint32_t bytes);
void  mem_copy(Ref to, Ref from, uint32_t bytes);          // handles overlap
void  mem_clear(Ref at, uint32_t bytes);
void  mem_drop(Ref at, uint32_t pages);     // contents gone: zeros again, no I/O
void  mem_pin_fast(Ref at, uint32_t pages); // always in RAM (nursery)
bool  mem_resident(Ref at);
void  mem_shake(void);                      // moves every unlocked page that is in RAM
typedef struct { uint64_t reads, writes, write_calls, misses; uint32_t resident; } MemStats;
MemStats mem_stats(void);
```

`mem_host` is an inline lookup in two direct-mapped tables of 256 entries (read and write). A page enters the write table only after it is marked changed. Replacement is a clock over the unlocked frames.

- [ ] **Step 1: Write `tests/unit/test_mem.c`** with 16 frames and these checks:

```c
test_untouched_is_zero:   *(uint32_t*)mem_host(HEAP_AT + 9*PAGE, false) == 0; mem_stats().writes == 0
test_null:                mem_host(0x10, false) == NULL; mem_host(NULL_END - 4, true) == NULL
test_swaps:               write i*7+1 to the first word of 200 pages; all 200 read back equal; stats.reads > 0
test_clean_not_written:   after test_swaps' reads, read all 200 again: stats.writes unchanged
test_batched:             stats.writes == 8 * stats.write_calls while filling 200 pages (last batch aside)
test_lock:                pointer from mem_lock keeps its contents and address while 200 other pages are written
test_all_locked:          locking 17 pages ends with status 2 and "every page is locked" (run as a child process)
test_drop:                mem_drop of 100 changed pages, then writing 100 others: dropped pages cause no writes, and read as zero
test_cross_page:          mem_write/mem_read/mem_copy of 10,000 bytes at an offset of 4,090, also overlapping both ways
test_shake:               contents equal and at least one address different after mem_shake()
test_swap_unwritable:     swap_path in a missing folder: status 2, message contains the path (child process)
```

- [ ] **Step 2: Write `tools/build_pc.py` and `tests/run_tests.py`.** `python tests/run_tests.py [name ...]` builds, runs the matching tests in parallel, prints one line per test, and exits 1 on any failure.
- [ ] **Step 3: Run** `python tests/run_tests.py mem`. Expected: build failure, `mem_start` undefined.
- [ ] **Step 4: Implement** `plat_pc.c` and `mem.c`. Changed pages leave in batches of eight adjacent places in the file. A page gets a new place at every eviction, and its old place is free again.
- [ ] **Step 5: Run** `python tests/run_tests.py mem`. Expected: 11 passed.
- [ ] **Step 6: Commit** `jvm: paged memory with a swap file`.

### Task 2: Reading classes

**Files:** Create `src/jar.h`, `src/jar.c`, `src/symbol.c`, `src/classfile.c`, `src/class.h`, `tests/unit/test_class.c`.

**Interfaces — Consumes:** Task 1. **Produces:**

```c
Ref  sym(const char *utf8);                               // one Ref per distinct name
Ref  sym_from(Ref bytes, uint32_t length);
void path_add(const char *folder_or_jar);                 // searched in the order added
bool path_find(Ref name, Ref *bytes, uint32_t *length);   // into NATIVE_AT memory; caller frees with native_free
Ref  native_alloc(uint32_t bytes); void native_free(Ref);
typedef enum { DEFINE_OK, DEFINE_FORMAT, DEFINE_VERSION, DEFINE_NAME } DefineResult;
DefineResult class_parse(Ref bytes, uint32_t length, Ref expected_name, Ref loader, Ref *out);
```

`class.h` declares the class, field and method records as offsets, read through `CLASS_GET(c, field)` and `METHOD_GET(m, field)`. Records keep line numbers and drop local variable tables.

- [ ] **Step 1: Write `test_class.c`**, run with 16 frames:

```c
test_symbols:        sym("java/lang/Object") twice gives the same Ref; 5,000 distinct names stay distinct
test_jar_index:      path_find of java/lang/Object, java/lang/String and sun/misc/Unsafe in rt.jar; missing/Name returns false
test_parse_string:   java/lang/String: super java/lang/Object, 3 interfaces, a field "value" of type [C
test_parse_all_core: every class under java/lang, java/util and java/io in rt.jar (1,926) parses with DEFINE_OK
test_damaged:        java/lang/Object cut after every length from 0 to its size - 1: DEFINE_FORMAT, never a crash
test_version:        major version changed to 53: DEFINE_VERSION
test_wrong_name:     parsed as "Other": DEFINE_NAME
```

- [ ] **Step 2: Run** `python tests/run_tests.py class`. Expected: build failure.
- [ ] **Step 3: Implement.** Jar entries that are compressed stop with `vm_fatal("compressed jars are not supported yet: %s")`.
- [ ] **Step 4: Run** the same command. Expected: 7 passed.
- [ ] **Step 5: Commit** `jvm: read classes from rt.jar`.

### Task 3: Linking and the interpreter's basics

**Files:** Create `src/link.c`, `src/rewrite.c`, `src/thread.h`, `src/thread.c`, `src/interp.c`, `src/native.h`, `src/native_test.c`, `src/main.c`, `tests/java/T.java`, `tests/java/Numbers.java`, `tests/java/Flow.java`.

**Interfaces — Consumes:** Tasks 1-2. **Produces:**

```c
Ref  class_find(Ref name, Ref loader);                    // loads and links; 0 if missing
Ref  method_find(Ref cls, Ref name, Ref descriptor);
typedef struct Thread Thread;                             // stack position, current frame, pending exception
Thread *thread_new(Ref java_thread);
void frame_push(Thread *, Ref method, const uint32_t *args);
void interp_run(void);                                    // until no Java thread is left

typedef enum { NAT_DONE, NAT_THROW, NAT_CALL, NAT_WAIT } NativeResult;
typedef struct { Thread *thread; uint32_t *args; uint32_t *result; uint32_t step; Ref keep[4]; } NativeCall;
typedef NativeResult (*NativeFn)(NativeCall *);
void native_register(const char *cls, const char *name, const char *descriptor, NativeFn);
```

After `NAT_CALL` the interpreter runs the method pushed with `frame_push`, then calls the same function again with `step + 1` and the result in `result`. `keep` holds references that the collector must see and update.

**`T`** is the output class of the early tests: `static void i(int)`, `l(long)`, `f(float)`, `d(double)`, `s(String)`. In the reference run it prints with `System.out.println`, `f` and `d` as raw bits in hexadecimal. In our VM, the setting `-Xtest` lets `native_test.c` replace these methods, although they are not declared `native`. From Task 7 on, the same tests must also pass without `-Xtest`.

- [ ] **Step 1: Write the tests.** `run_tests.py` compiles `tests/java/*.java` with `javac` 8, runs each on both VMs and compares output, error output and exit status.
  - `Numbers.java`: every `int`, `long`, `float` and `double` operation and conversion over all pairs of 0, 1, -1, 2, 31, 32, 63, 64, the type's minimum and maximum, and for the floating types also -0.0, NaN, both infinities, the smallest denormal and 1e10. It includes `MIN_VALUE / -1`, shifts by more than the width, `%` on floats and doubles, and NaN to `int` and `long`.
  - `Flow.java`: all `if` forms, `tableswitch` and `lookupswitch` with first, last, default and negative keys, nested loops, `iinc` by 1 and by -1000, `static` fields of all types, recursion (`fib(20)` is 6765), and more than 255 local variables, so that `wide` is used.
- [ ] **Step 2: Run** `python tests/run_tests.py Numbers Flow`. Expected: failure, no `java.exe`.
- [ ] **Step 3: Implement linking and rewriting.** Subclasses inherit the method table and append. Interface calls search the class's interface tables. Default and static interface methods follow the Java 8 selection rules. Bytecodes that depend on a type become typed forms at load time. Each `jsr` gets its own copy of the subroutine.
- [ ] **Step 4: Implement the interpreter** for numbers, control flow, static fields and static calls. `frem`/`drem` need an exact remainder written here, since the board has no C library to rely on. Conversions from floating to integer types saturate as Java requires, and NaN gives 0.
- [ ] **Step 5: Run** the same command. Expected: 2 passed.
- [ ] **Step 6: Commit** `jvm: linking and the basic interpreter`.

### Task 4: Objects, calls and exceptions

**Files:** Create `src/heap.h`, `src/heap.c`, `src/throw.c`, `tests/java/Objects.java`, `Calls.java`, `Arrays2.java`, `Throwing.java`, `Init.java`. Modify `src/interp.c`.

**Interfaces — Consumes:** Task 3. **Produces:**

```c
Ref  heap_object(Ref cls);                                // 0 when full: the caller throws OutOfMemoryError
Ref  heap_array(Ref array_cls, uint32_t length);
Ref  string_new(const char *utf8);  Ref string_intern(Ref string);
bool is_instance(Ref object, Ref cls);
void vm_throw(Thread *, const char *cls, const char *message);     // message may be NULL
```

`vm_throw` creates the object and runs its constructor through a pushed frame, then throws, because `Throwable`'s fields need their initializers. The header is 8 bytes (class, then flags with hash or lock). Array elements start at 12, or at 16 for `long` and `double`.

- [ ] **Step 1: Write the tests:**
  - `Objects`: fields of all nine types through three levels of inheritance, a hidden field, `instanceof` and casts over classes, interfaces and arrays.
  - `Calls`: virtual, interface, `super` and private calls, a default method inherited from two interfaces and overridden, a static interface method, 30 arguments including `long` and `double`.
  - `Arrays2`: every element type, `multianewarray` with missing dimensions, `length`, `System.arraycopy` overlapping both ways and with a failing element type, a 3,000,000-element `int[]` touched only at both ends.
  - `Throwing`: null access of a field, array, method and lock, index -1 and `length`, negative size, `/ 0`, bad cast, wrong store into an array, nested `finally`, a rethrow, and the full text of `getStackTrace()`.
  - `Init`: the order of static initializers, constants that start no initializer, a failing initializer (`ExceptionInInitializerError`, then `NoClassDefFoundError`).
- [ ] **Step 2: Run** `python tests/run_tests.py Objects Calls Arrays2 Throwing Init`. Expected: 5 failures.
- [ ] **Step 3: Implement** without collection. Objects are only allocated, straight into the old area's size groups.
- [ ] **Step 4: Run** the same command. Expected: 5 passed.
- [ ] **Step 5: Commit** `jvm: objects, calls and exceptions`.

### Task 5: Garbage collection

**Files:** Create `src/gc.c`, `src/refmap.c`, `tests/java/Garbage.java`, `tests/java/Full.java`, `tests/unit/test_gc.c`. Modify `src/heap.c`, `src/interp.c`.

**Interfaces — Consumes:** Task 4. **Produces:**

```c
void gc_minor(void);  void gc_full(void);
void gc_root(Ref *slot);                                  // a C variable the collector sees and updates
void heap_store(Ref object, uint32_t offset, Ref value);  // every store of a reference goes through this
void refmap_at(Ref method, uint32_t pc, uint32_t *bits);  // which locals and stack slots hold references
typedef struct { uint32_t live_bytes, minor, full, pages_read_marking; } GcStats;
GcStats gc_stats(void);
```

- [ ] **Step 1: Write the tests:**
  - `Garbage.java`: a tree of 200,000 nodes built and half of it cut off, a million short-lived strings, old objects pointing to new ones, a cycle, objects whose `hashCode` is taken before they move, and references alive only on the operand stack or only during a `finally`.
  - `Full.java` with `heap_max` of 4 MB: fills a list until `OutOfMemoryError`, catches it, drops the list, and allocates 3 MB again.
  - `test_gc.c`: a `byte[]` of 1 MB that was swapped out is not read back by `gc_full()` (`pages_read_marking` stays 0 for it); a page whose objects all died is dropped without a write; `refmap_at` for a method where the same slot holds an `int` on one path and a reference on the other.
- [ ] **Step 2: Run** `python tests/run_tests.py Garbage Full gc`. Expected: failures.
- [ ] **Step 3: Implement the collector** as in the design, section 2: new objects are copied out once and stay put afterwards; pages of one object size; primitive arrays on their own pages; marking sorted by page, pages in RAM first. Stores of new references into old objects are remembered in a list of 1,024 entries, and a full list triggers a minor collection.
- [ ] **Step 4: Add the settings** `-Xgc-always`, `-Xshake`, `-Xframes=N`, `-Xmx=N` to `main.c`.
- [ ] **Step 5: Run** the same command, then every Java test again with `-Xgc-always` and with `-Xframes=16`. Expected: all pass.
- [ ] **Step 6: Commit** `jvm: garbage collection`.

### Task 6: Threads and locks

**Files:** Create `tests/java/Threads.java`, `tests/java/Deep.java`. Modify `src/thread.c`, `src/interp.c`; create `src/native_thread.c`.

**Interfaces — Consumes:** Tasks 3-5. **Produces:**

```c
void thread_wait_until(Thread *, uint64_t nanos);         // used with NAT_WAIT
bool lock_enter(Thread *, Ref object);                    // false: the thread now waits
void lock_exit(Thread *, Ref object);
```

Threads switch after 1,000 backward jumps and calls. Each stack may grow to 512 KB in pages of 4 KB.

- [ ] **Step 1: Write the tests.** `Threads`: `start`, `join`, `sleep`, `interrupt` during sleep and wait, `synchronized` blocks and methods left by an exception, `wait`/`notify` in a producer and consumer of 10,000 items, `wait` with a time limit, eight threads adding 10,000 each under a lock, `IllegalMonitorStateException`, daemon threads. `Deep`: recursion to depth 1,000 with the right sum; endless recursion caught as `StackOverflowError`, three times in a row.
- [ ] **Step 2: Run** `python tests/run_tests.py Threads Deep`. Expected: failures.
- [ ] **Step 3: Implement.** A lock that is free or held by one thread is kept in the object's header. A record is created only when another thread wants it or `wait` is called.
- [ ] **Step 4: Run** the same command, also with `-Xframes=16 -Xgc-always`. Expected: all pass.
- [ ] **Step 5: Commit** `jvm: threads and locks`.

### Task 7: The Java library starts: hello world

**Files:** Create `src/native_lang.c`, `src/native_reflect.c`, `src/native_unsafe.c`, `src/native_io.c`, `overlay/java/io/DefaultFileSystem.java`, `overlay/java/io/BoardFileSystem.java`, `overlay/sun/misc/OSEnvironment.java`, `tests/java/Hello.java`, `tests/java/Library.java`, `tests/java/Reflect.java`, `tests/errors/` (class files and command lines).

**Interfaces — Consumes:** everything above. **Produces:** `java.exe [-Xsettings] -cp FOLDER[;FOLDER] Main [arguments]`, with Java's exit statuses.

**Startup order:** `String`, `System`, `Class`, `ThreadGroup`, `Thread`, `Finalizer` and the reference handler, `System.initializeSystemClass()`, then the main class. `BoardFileSystem` uses `/` and `:` and needs no Windows calls. `OSEnvironment.initialize()` does nothing.

Native methods to write are the 60 that hello world calls and the set registered in bulk. To list them again, run real Java with `-verbose:jni`. A missing one throws `UnsatisfiedLinkError` with class, name and descriptor.

- [ ] **Step 1: Write the tests:**
  - `Hello`: prints `hello`, the arguments, and one line to `System.err`.
  - `Library`: `StringBuilder` with all types, `String.format` with `%d %5.2f %s %x`, `HashMap`, `TreeMap`, `ArrayList` sorting, `BigInteger` (100 factorial), `Integer.parseInt` failing, `Double.toString` over 1,000 seeded values, `Random(42)`, weak references cleared by `System.gc()`, a finalizer that ran.
  - `Reflect`: `Class.forName`, `newInstance`, `Method.invoke` with boxed arguments and a thrown exception, fields by name, arrays through `java.lang.reflect.Array`.
  - `tests/errors/`: an uncaught exception with its cause (same text and status 1 as Java), missing main class, class without `main`, a damaged class, version 53. The error's class name and the program's class name must match Java's, but not the whole text.
- [ ] **Step 2: Run** `python tests/run_tests.py Hello Library Reflect errors`. Expected: failures.
- [ ] **Step 3: Implement** the replacement classes and native methods. Every C function that allocates keeps its references in `keep` or `gc_root`.
- [ ] **Step 4: Run** the same command. Expected: all pass.
- [ ] **Step 5: Run** it again with `-Xshake -Xgc-always`. Expected: all pass. This is the test for references held only by C code.
- [ ] **Step 6: Commit** `jvm: hello world on the real class library`.

### Task 8: Every bytecode, under stress, and the report

**Files:** Create `tests/gen/Odd.java`, `tests/gen/expected_opcodes.txt`, `docs/milestone1-results.md`. Modify `src/interp.c` (`-Xcount`), `tests/run_tests.py`.

- [ ] **Step 1: Write `tests/gen/Odd.java`.** It uses `jdk.internal.org.objectweb.asm.ClassWriter` from the Zulu `rt.jar` to write classes that `javac` never produces: every `dup` and `swap` form with one- and two-slot values, `nop`, `goto_w`, `wide` with each instruction it allows, nested `jsr`/`ret` where a local holds an `int` for one caller and a reference for the other, and code just under 65,535 bytes. The classes print through `T` and run on both VMs.
- [ ] **Step 2: Add `-Xcount`,** which prints how often each original opcode ran, the total, page reads and writes, and collections. `expected_opcodes.txt` lists every opcode of Java 8 except `invokedynamic`, `breakpoint`, `impdep1` and `impdep2`.
- [ ] **Step 3: Add the coverage check:** the opcodes run by all tests together must equal that list. Run `python tests/run_tests.py coverage`. Expected: it names the opcodes still missing. Extend the tests until none is.
- [ ] **Step 4: Run the whole suite in four settings,** in parallel: normal (1,600 frames), `-Xframes=16 -Xnursery=2`, `-Xgc-always`, `-Xshake`. Tests too slow with `-Xgc-always` run with smaller counts there, and the runner prints which ones.
- [ ] **Step 5: Write `docs/milestone1-results.md`:** tests passed in each setting, bytecodes executed by hello world, its live heap and class data in our VM, page traffic with 16, 256 and 1,600 frames, and every known difference from Java.
- [ ] **Step 6: Commit** `jvm: full bytecode coverage and stress runs`.

**Milestone 1 is done when** `python tests/run_tests.py` passes in all four settings and the results file is written. The bytecode count for hello world then gives the first real estimate of how long Java takes to start on the board.
