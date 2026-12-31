# Open files for NARM programs: design

Status: **approved and built** (2026-12-28), checked on the PC and in the emulator. `file_bench.narm` has not run on the board yet, so handle times are still estimates. Labels: **measured**, **read** (from the source), **estimate**, **my call**.

## Why

Every NARM file call today names the file by its path. For each call the firmware (read, `file_io_runtime.cpp` and `SDmgr.cpp`):

1. reads sector 0 and opens the root folder, to check that the card is still there;
2. opens the file by its path;
3. moves to the position;
4. reads or writes, then closes.

| Cost of one 4 KB read | |
|---|---:|
| Today, near the start of a file (measured 2026-12-23) | 12.0 ms |
| ... of which moving the data | 2.8 ms |
| With an open file (estimate) | about 4 ms |

**It gets worse in big files.** SdFat finds a position by following the file's chain of clusters from its start (read, `FatFile::seekSet`). At 48 MB, with 32 KB clusters, that is 1,536 links in 12 sectors of the card's table, for every call. The JVM's swap file would suffer from this most. The swap time in the JVM design (up to 8 minutes) did not include it, so today's calls would be slower than stated there. Measured since (2026-12-27): 13.5 ms per 4 KB in a swap file of about 9 MB, and about 28 ms per 8 KB at 58 MB in `rt.jar`. With these numbers the service saves about 2 to 5 minutes of the 35 to 50 that Minecraft's world takes (estimate).

SdFat skips the chain when it knows that a file lies in one piece. It learns that when the space is reserved in one go, or by checking the chain once after opening.

## What a program gets

Five new commands in the file interface (`0x0300`, minor version 1). NARM API minor version 23. The existing commands stay as they are.

| Command | Arguments | Returns |
|---|---|---|
| `NARM_FILE_OPEN` `0x0b` | path, flags, reserve_bytes | a handle above 0, or an error |
| `NARM_FILE_READ` `0x0c` | handle, buffer, offset, bytes | bytes read, fewer at the end of the file |
| `NARM_FILE_WRITE` `0x0d` | handle, buffer, offset, bytes | bytes written |
| `NARM_FILE_SYNC` `0x0e` | handle | 0, or an error |
| `NARM_FILE_CLOSE` `0x0f` | handle | 0, or an error |

**Flags:** `READ` 1, `WRITE` 2, `CREATE` 4 (make it if missing), `EMPTY` 8 (discard the old contents).

**`reserve_bytes`:** 0, or the size to reserve in one piece. It requires `WRITE`, `CREATE` and `EMPTY`. The file has that size from then on, and the reserved bytes hold whatever was on the card before (FAT) or read as zeros (exFAT). On exFAT, a write far past the last written byte first fills the gap with zeros, which can take minutes: write such a file in order. Without a large enough free piece the call fails with the new error `FILE_IO_ERR_SPACE` (-7), and leaves an empty file.

**Positions:** a write may start anywhere up to the current end of the file, and extends it if needed. Beyond the end it fails with `FILE_IO_ERR_SEEK`, as today.

**SD card only** (my call). The internal flash drive has no such cost, and USB storage mode can take it away from programs.

## Rules

- **Limits:** 8 open files in all, 4 per program (my call). Beyond that, `NARM_FILE_OPEN` returns `FILE_IO_ERR_OPEN`.
- **A handle belongs to the program that opened it.** Any other program gets `FILE_IO_ERR_ARGUMENTS`. A closed handle's number is not valid again when its slot is reused.
- **When a program ends, crashes or is closed, the firmware closes its files.**
- **No card check per call.** If the card was pulled, the read or write itself fails with `FILE_IO_ERR_IO`.
- **A remounted card makes every open handle invalid:** `FILE_IO_ERR_STORAGE` until the program closes it and opens the file again. A handle must never write to a card that was exchanged. The JVM then opens its swap file again without `EMPTY`, checks a mark it wrote at the start of the file, and continues, or stops if the mark is wrong.
- **An open file cannot be removed, renamed, recreated or written** through the path commands. Those return failure. The folder above it can be renamed, which moves nothing the open file uses. SdFat itself does not prevent this, and it would damage the card's file system.
- **One writer:** a file open for writing cannot be opened a second time. Any number of readers may share a file.
- **The size on the card is updated by SYNC and CLOSE,** not by each write. After a power cut, a file that grew keeps its old size.
- **During a screenshot** the calls wait, as the path commands do.

## In the firmware

| File | Change |
|---|---|
| `SDmgr.h`, `SDmgr.cpp` | `uint32_t sd_mount_generation()`, raised by every `sdBeginFresh()` |
| `file_io_handles.h`, `file_io_handles.cpp` (new) | the table of open files and the five operations |
| `file_io_runtime.cpp` | `REMOVE`, `RENAME`, `CREATE` and `WRITE_AT` ask `file_io_sd_path_open(path)` first |
| `native_abi.h` | command numbers, flags, API minor 23 |
| `native_runtime.cpp` | the five commands in `native_file_submit`, buffer checks as for `READ_AT`; `release_process` closes the program's files |

```c
int32_t file_io_open(uint32_t pid, const char *path, uint32_t flags, uint32_t reserve_bytes);
int32_t file_io_read(uint32_t pid, int32_t handle, void *to, uint32_t offset, uint32_t bytes);
int32_t file_io_write(uint32_t pid, int32_t handle, const void *from, uint32_t offset, uint32_t bytes);
int32_t file_io_sync(uint32_t pid, int32_t handle);
int32_t file_io_close(uint32_t pid, int32_t handle);
void    file_io_close_all(uint32_t pid);
bool    file_io_sd_path_open(const char *path);   // any program has this file open
```

- A slot holds the SdFat file, the owner, the mount generation and the handle. The slots are in PSRAM.
- A handle is the use counter shifted left by 3, plus the slot number.
- Files are compared by their first sector on the card, so any spelling of a path is recognized. An empty file has none and is compared by its place in the folder and its name; its first write is synced so that the card knows the sector.
- Right after opening an existing file, `contiguousRange()` is called once. It marks a file in one piece, so class images and jars get fast positions too. For a file in several pieces, nothing changes.
- Opening checks the card with `sdEnsureReady()`, as today.

NARMCC and ncc have the built-ins `narm_file_open`, `narm_file_read_open`, `narm_file_write_open`, `narm_file_sync` and `narm_file_close`.

## Tests

**On the PC,** with the real SdFat code on a card kept in memory (`python tests/files/run_tests.py`), on FAT and exFAT:

- read, write and extend, compared with the path commands on the same file;
- a reserved file lies in one piece, and reading at 100 MB reads no table sectors (the memory card counts sector reads);
- too little room in one piece gives -7;
- a ninth file, a fifth in one program, another program's handle, and an old handle number are all refused;
- remove, rename and recreate of an open file are refused, also in other letter case;
- after a remount every old handle gives `FILE_IO_ERR_STORAGE`, and nothing is written;
- `file_io_close_all` closes only that program's files.

**On the board,** a small program `file_bench.narm` prints the time for 4 KB and 32 KB reads and writes, through a path and through a handle, at the start and at 100 MB of a 128 MB file. This also gives the first real write times.

**Accepted when** those tests pass, and a 4 KB read at 100 MB takes under 6 ms on the board.

## Risks

- **A completely full exFAT card can hang the system.** SdFat's `ExFatPartition::bitmapFind()` never returns when a file that ends in the card's last cluster grows and nothing is free. The path commands have the same problem; it is not fixed here.
- **Reserving can take seconds** on a large, full card, because SdFat searches the table for a free piece. It happens once at program start, and the rest of the system waits meanwhile.
- **SdFat searches from the last place it used,** so it can miss a free piece that lies earlier. If reserving fails, the JVM falls back to a file that grows as needed.
- **Write speed through a handle is unknown.** With today's calls, 32 KB takes 38.5 ms on average in the JVM's swap file (measured 2026-12-27, 318 calls). Cards pause now and then while they erase. The bench will show it.
