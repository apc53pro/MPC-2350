# Thumb-2 JIT for the MPC-2350 JVM

The board VM compiles hot Java methods at run time on the Cortex-M33. The PC VM stays interpreted. The [design and trial](2026-12-28-jit-design.md) describe the experiments that led to this implementation.

## Running it

The new `java.narm` requires NARM API 1.26. Update the firmware and `/java/java.narm` together. You can keep the matching Java 8 library, classes, settings and saves on the card.

At the board prompt, or on the first line of `/java/run.txt`, try these commands on separate starts.

| Command | Purpose |
| --- | --- |
| `-Xstats Board quick` | Run the arithmetic and memory checks with the default threshold of 200. |
| `-Xstats -Xjit-psram=0 Board quick` | Run with just the 96 KiB SRAM cache for comparison. |
| `-Xstats -Xjit=0 Board quick` | Run entirely in the interpreter. |
| `-Xstats -Xjit=1 Board quick` | Compile eligible methods at the first opportunity. |
| `-Xstats -Xjit=500 MyClass` | Wait for 500 method entries or taken backward branches. |

For the same comparison on a card containing `board.txt`, run `-Xjit=0 @board` and then `-Xjit=200 @board` on separate starts. Save `out.txt` between runs. Use `quick` on both commands for a shorter check. Compare the same round counts and look for `numbers ok`, `memory ok` and zero publication failures.

`-Xjit=N` accepts 0 through 65534. The VM can run with SRAM alone or PSRAM alone if only one allocation succeeds. If neither is available, or you disable the only available tier, it uses the interpreter. A rejected publication disables the JIT for the rest of the process. A method that cannot be compiled stays interpreted.

Read `/java/out.txt` directly or with `python tools/board_report.py out.txt`. Under `-Xstats`, methods and bytes count fresh compilations, including recompilations. Entries count transfers from the interpreter. Evictions count methods that lost their last executable copy. Refusals count ineligible or oversized compilations, including failed publications. Failures count rejected writes. The second line counts exits to the interpreter and missed entry lookups. A method can make many compiled calls during a single entry.

The `jit paths` line reports successful recompilations after linking, the number of call sites inlined in published code, dispatch cache hits and successful compiled allocations. Inlined sites count compiled copies. Cache hits and allocations count runtime events. A drop in entries can mean that more iterations completed during each stretch of compiled execution.

Look for `jit cache: 1024 KB PSRAM, 96 KB SRAM`. The two run counts include entries from the interpreter and calls from compiled methods. A nonzero PSRAM count confirms direct dispatch into PSRAM. Promotions count successful copies into SRAM and report the number of bytes copied. A demotion switches the method back to its existing PSRAM address without a write. Zero promotions can be normal for a short run. Compare elapsed time with `-Xjit-psram=0` using the same workload, input and threshold.

## Board memory and swap

The board defaults to 928 frames of 4 KiB, including 48 fast frames, plus a 2 MiB compressed page store. The JIT no longer consumes any of that store. Its private 1 MiB PSRAM allocation holds every compiled method, including those promoted to the 96 KiB SRAM tier. This means up to 1 MiB of distinct compiled code before alignment and directory limits. The loader reserves space before JVM arguments are read, so disabling a tier for comparison does not release the allocation.

The interpreter locks bytecode pages for reading. Only a real instruction patch invalidates an existing backing copy. The JVM opens and marks the swap file immediately before staging the first page that needs disk backing. A run that never needs it reports `swap file: none`. The initial 256 MiB reservation, 128 MiB fallback, growing-file fallback and card identity checks still apply.

To compare the new and previous memory settings, run these separately and save `/java/out.txt` between runs.

```text
-Xstats Streams
-Xstats -Xframes=364 -Xstore=4440K Streams
```

Use `-Xstats -Xjit=1 -Xjit-cache=8K -Xjit-psram=32K Streams` to exercise frequent demotions and evictions. `-Xjit-cache` limits SRAM to 256 bytes through 96 KiB. `-Xjit-psram` accepts 0 for SRAM only, or 256 bytes through 1 MiB. The limits round down to 4 and 32 bytes respectively. The `@board` preset selects `-Xstore=0 -Xframes=1500` and still uses both executable tiers. `-Xstats Board` uses normal page settings.

## How execution works

- [jit.c](../src/jit.c) reads the VM's rewritten 16-bit instructions. The planner tracks instruction starts, reachability and stack depths at joins, including switches and page boundaries. It declines inconsistent layouts and methods over 3,000 units. It emits a sorted entry table for the method start, backward targets, switch targets and call continuations.
- The first emission pass measures code and resolves branch positions. The second publishes directly into executable PSRAM in chunks of at most 2,048 bytes. In SRAM-only mode it publishes directly into SRAM. A method becomes callable only after every chunk succeeds.
- Each of 1,024 method slots has a 16-bit entry handle. The high bit distinguishes a 32-byte PSRAM offset from a word offset in SRAM. The 16-bit PC table offsets are relative to a single method. Eight compiled visits or a loop exhausting a time slice can nominate a method for promotion. The next interpreter probe performs the copy if it fits. No method moves while a native continuation is live.
- Each tier uses free holes first. Otherwise a sliding window finds the contiguous range with the lowest total visit score. Scores decay under pressure. PSRAM eviction prefers methods with no SRAM copy. Retiring a method removes both copies. A fully occupied lookup set can also evict a method before the byte limit is reached.
- Registers cache frame words inside a straight-line block. Generated code keeps the frame page pinned, checks nulls and bounds before access, uses separate read and write TLBs and calls the VM on a miss. Reference stores use `heap_store`. Reference arrays also check assignment compatibility. Less common numeric operations share [the interpreter's arithmetic](../src/numbers.inc).
- When the interpreter patches an unresolved instruction it blocks both copies from being called and schedules recompilation. Direct calls check method identity and the current handle. A changed handle forces a dispatch lookup. Retiring a method invalidates every cached dispatch pointing at its slot. Local branches and continuations use relative offsets so promoted code runs unchanged at its new word-aligned address.
- Static and direct calls can build a same-page Java frame inline. Simple methods returning an argument or returning immediately can skip the frame after the usual guards. Virtual and interface calls look up a compiled target on a dispatch cache miss. A page crossing, unresolved target, native or synchronized method takes the normal VM path. Switches with up to 16 cases use compiled branches with the same backedge budget.
- Compiled allocations of objects and one-dimensional arrays use the same page-bounded nursery allocation as the interpreter. The helper never collects. A full nursery, missing array class, invalid length, large allocation or forced collection returns to the original instruction with its operands intact. Only the interpreter can enter the collecting allocator. Monitor operations and exception delivery also use the interpreter.
- At every exit the Java frame records the next rewritten PC and the exact stack depth. A failed guard returns to the instruction before its effects, so the interpreter throws the original Java exception. Only VM addresses and the pinned frame survive a page miss. No collection or Java thread switch takes place inside generated code.
- The private native return stack is bounded by the number of minimum-sized Java frames in one page. Every entry starts at its zero sentinel. No native return address is used after a yield, exception or eviction. Java frame word `FR_STEP` remains available to native continuations. Compiled backedges and calls consume the same 1,000-unit turn budget as the interpreter. The host can still preempt a process.

## Firmware boundary

The [JVM defines its cache capacities](../src/jit.h) and [reserves two arrays](../src/board/jit_cache.c) in `.bss.rx.sram` and `.bss.rx.psram`. The [NARM packager](../../hl1/tools/build_narm.py) places those arrays in `NOLOAD` sections, emits their sizes as optional `CODE_SRAM` and `CODE_PSRAM` reservations and records ordinary address relocations for `jit_sram_start` and `jit_psram_start`. Neither array adds payload bytes to the image or to the flash store.

The [loader](../../../native_runtime.cpp) zeros private code allocations, copies any native functions and applies relocations. The optional SRAM reservation and the preferred native functions share one RX allocation when both fit. The preferred functions can still run from flash. An unavailable optional reservation resolves to a null pointer. Each non-null pointer and its JVM-defined capacity identify the usable range. The firmware has no knowledge of method placement or cache sizes.

The [generic `CODE_WRITE` service](../../../native_code_write.h) takes exactly three words, destination, source and byte count. A caller may replace any bytes in its private SRAM or PSRAM executable allocation, including loaded native functions. Flash remains immutable. The source must be writable process data, fast data or stack. All addresses and sizes must be word aligned. The JVM stages promotions through its existing 2 KiB data buffer. Empty, oversized, wrapping and cross-region writes fail.

[The MPU routine](../../../native_mpu.cpp) probes both ends of both spans. With the process suspended, firmware switches just the target code region from read/execute to privileged-only write with execution disabled. It copies at most 32 words per interrupt-masked interval and restores the permissions, selected region and interrupt mask. PSRAM publications clean and invalidate the affected XIP cache lines before the process resumes. The gate, shared context, flash block, data and stack retain their permissions.

Published instructions run with the same unprivileged rights as ordinary NARM code. The service limits where the firmware can write. It does not verify ARM instructions or guarantee that a faulty program can run successfully. Process fault handling remains the firmware's responsibility.

## Memory in the earlier relinking build

These measurements predate selective eviction and executable PSRAM. The current code uses 1,024 on-chip visit counters and 8 KiB of VM arena space for the resident directory. The final linked sizes of the new code have not been measured.

| Resource | Bytes | Budget |
| --- | ---: | ---: |
| Preferred code including cache and marker | 124,528 | |
| Fast data including compiler workspace | 245,608 | |
| On-chip total with MPU alignment | 370,176 | 372,736 |
| Data, BSS and 24 KiB stack | 7,166,956 | 7,168,000 |
| Flash code, preferred code and boot assets | 6,456,189 | 7.4 MiB |

That build used 364 default page frames, 48 fast pages and a 4,440 KiB compressed store. Its on-chip headroom was 2,560 bytes when both preferred regions were resident. Disabling compilation with a command-line option leaves the same image layout.

## Reproducing the checks

Build the firmware with the project's `build_firmware.ps1`. Run the following in `programs/jvm` with the existing Java 8 and ARM toolchains. All emulator tests run locally.

```powershell
python tools/build_board.py
python tests/firmware_jit.py
python tests/jit_tests.py --full
python tests/board_tests.py -t
```

The board suite refreshes the generated card folder under `build/board/card`. Keep personal files and game saves outside that build folder. The game tests use the existing local game installation. The standalone firmware test accepts an optional path to the firmware ELF. It runs the linked dispatcher and publication code in Unicorn, modeling the address probes and banked MPU registers. It also passes actual compiler output through that service and executes the resulting bytes in the board emulator.

`tests/jit_tests.py` alone runs the shorter isolation, failure, thread and memory checks. `--java`, `--random`, `--exits` and `--bench` select individual parts. A separate, slower `--pressure` run limits the VM to 24 page frames and moves pages after native calls. `-Xjit-exit=N` forces interpreter handoff before rewritten unit N minus one.

### Validation on 2026-12-29, before the relinking and allocation changes

| Check | Result |
| --- | --- |
| Firmware ELF | 54 cases passed, including bad pointers, foreign destinations, lost ownership, marker damage, interrupt masking and permission restoration. |
| JVM connected to the ELF service | Calls, Throwing and Arrays2 matched the interpreter across 380 publications. |
| Java 8 comparison | All 42 board programs matched with `-Xjit=1` and again with `-Xjit=0`. |
| Generated code | 2,048 reproducible methods matched the interpreter and Java 8 across 26 cache resets. |
| Transitions | 32 forced exit settings, matching bytecode counts, interrupted publication, a host close during an infinite loop and nested waits during collection all passed. |
| Board regression | All 189 passed. The 187-test run included javac, world generation and title/menu interaction. The two long world tests passed separately on fresh copies of the saved world. |
| Memory pressure | Six programs passed with full library startup and 24 moving page frames. Thirteen early cases also passed with collection on every allocation, including deep recursion and the numeric suite. |
| Host checks | 133 selected VM and library regressions and 42 javac comparisons passed. |

The 24-frame numeric test with full library printing and page shuffling exceeded 300 seconds. The same calculations passed with the early test output routines, 24 frames, page shuffling and collection on every allocation. Normal library output passed with the standard memory configuration. The early harness formats uncaught exceptions differently, so its `OddBig` diagnostic was compared directly with the interpreter.

In `game.save` the player moved, removed a block and saved. The PC VM reopened the emulated card's world and confirmed the change. In `game.full` the simulated card had only 200 bytes free. The game reported the write error, returned to the title and left a loadable world. Both runs exited with status 0.

| World test | Publication requests | C stack used | VM arena remaining |
| --- | ---: | ---: | ---: |
| `game.save` | 71,734 | 7,692 bytes | 71,128 bytes |
| `game.full` | 37,057 | 7,484 bytes | 92,632 bytes |

### Measured instruction counts before the relinking and allocation changes

These are emulated ARM instructions per iteration, computed from the difference between 11,100 and 1,100 iterations of the same program. Both counts include the same startup. Java 8 checks the outputs.

| Loop | Interpreter | Default JIT | Ratio |
| --- | ---: | ---: | ---: |
| Integer arithmetic | 184.13 | 35.26 | 5.22× |
| Static calls | 455.15 | 185.99 | 2.45× |
| Fields and arrays | 323.24 | 154.34 | 2.09× |

The emulator does not measure physical SRAM, PSRAM or flash latency. Exact MPU behavior, interrupt latency, fault recovery and elapsed speed on a physical MPC-2350 still require hardware testing.
