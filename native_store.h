#ifndef NATIVE_STORE_H
#define NATIVE_STORE_H

#include <stddef.h>
#include <stdint.h>

// The flash program store.
//
// A program's flash block (flash code, __prefer_sram code, read-only data)
// is installed once into an unbroken run of 4 KiB flash sectors and runs
// from there until the image changes. A block is identified by the image's
// CRC32, size and build ID, so two copies of one image share a block.
//
// The directory is one sector, kept in two copies with a sequence number.
// A change writes the copy with the older sequence, so a power cut leaves
// the other copy intact. Each entry also records the CRC32 of its block,
// checked at every launch: a block damaged by a power cut during an
// install, or by a firmware that grew into the store, is installed again.
//
// The logic is independent of the hardware: the caller supplies the flash
// operations, and the host tests run it on a simulated flash.

static const uint32_t NARM_STORE_SECTOR_BYTES = 4096u;
static const uint32_t NARM_STORE_MAX_ENTRIES = 48u;
static const uint32_t NARM_STORE_NAME_BYTES = 32u;

struct NarmStoreKey
{
  uint32_t image_crc;
  uint32_t image_bytes;
  uint8_t build_id[16];
};

struct NarmStoreEntry
{
  NarmStoreKey key;
  uint32_t first_sector;   // Relative to the start of the store.
  uint32_t sector_count;
  uint32_t block_bytes;
  uint32_t block_crc;
  uint32_t last_launch;    // Launch counter value; larger is more recent.
  char name[NARM_STORE_NAME_BYTES];
};

struct NarmStoreFlash
{
  void *context;
  // Erases one sector / programs one sector at a byte offset in flash.
  bool (*erase_sector)(void *context, uint32_t flash_offset);
  bool (*program_sector)(void *context, uint32_t flash_offset, const uint8_t *data);
  // Readable (memory-mapped) view of flash offset 0.
  const uint8_t *mapped;
  // One sector of scratch memory for building sectors.
  uint8_t *scratch;
  // Store sectors start here; the two directory copies follow them.
  uint32_t store_offset;
  uint32_t store_sectors;
};

// Fills a new block once its flash address is known.
struct NarmStoreSource
{
  void *context;
  // Called once with the block's mapped address, before any read.
  bool (*prepare)(void *context, const uint8_t *block_address);
  // Copies `bytes` of the block, starting at `offset`, to `out`.
  bool (*read)(void *context, uint32_t offset, uint8_t *out, uint32_t bytes);
};

enum NarmStoreStatus : int32_t
{
  NARM_STORE_OK = 0,
  NARM_STORE_NOT_FOUND = 1,
  NARM_STORE_PENDING = 2,
  NARM_STORE_NO_SPACE = -1,     // Even after evicting every idle block.
  NARM_STORE_TOO_LARGE = -2,    // Larger than the whole store.
  NARM_STORE_FLASH_ERROR = -3,
  NARM_STORE_SOURCE_ERROR = -4,
  NARM_STORE_DIRECTORY_FULL = -5,
  NARM_STORE_UNAVAILABLE = -6
};

// Returns true when a block is in use (a running process executes from it)
// and must not be evicted.
typedef bool (*NarmStoreInUseFn)(void *context, const uint8_t *block_address,
                                 uint32_t block_bytes);

// Reads the directory: the valid copy with the higher sequence, or an empty
// directory. Entries outside the store, or overlapping, are dropped.
bool narm_store_begin(const NarmStoreFlash &flash);
bool narm_store_ready();

// Finds the installed block for `key` and checks its CRC. A damaged block's
// entry is dropped (in RAM; the next directory write records it).
NarmStoreStatus narm_store_find(const NarmStoreKey &key, const uint8_t **block_address,
                                uint32_t *block_bytes);

// One writer at a time. prepare() runs inside start, read() and its context
// must remain valid until the last step. The directory is published last.
struct NarmStoreInstall
{
  NarmStoreEntry entry;
  NarmStoreSource source;
  uint32_t done;
};
NarmStoreStatus narm_store_install_start(NarmStoreInstall &job, const NarmStoreKey &key,
                                         const char *name, uint32_t bytes, const NarmStoreSource &source,
                                         NarmStoreInUseFn in_use, void *in_use_context);
NarmStoreStatus narm_store_install_step(NarmStoreInstall &job, const uint8_t **block_address);

// Installs a block of `block_bytes` for `key`, evicting the least recently
// launched idle blocks when no free run is large enough. `progress` (may be
// null) is called after each sector with done and total sector counts.
NarmStoreStatus narm_store_install(const NarmStoreKey &key, const char *name,
                                   uint32_t block_bytes, const NarmStoreSource &source,
                                   NarmStoreInUseFn in_use, void *in_use_context,
                                   void (*progress)(uint32_t done, uint32_t total),
                                   const uint8_t **block_address);

// Marks the block at `block_address` as just launched. Kept in RAM and
// written with the next directory change, so launching never writes flash.
void narm_store_touch(const uint8_t *block_address);

// Removes every idle block and writes the directory.
NarmStoreStatus narm_store_clear(NarmStoreInUseFn in_use, void *in_use_context);

uint32_t narm_store_entry_count();
const NarmStoreEntry *narm_store_entry(uint32_t index);
uint32_t narm_store_free_sectors();
uint32_t narm_store_largest_free_run();
uint32_t narm_store_sequence();

uint32_t narm_store_crc32(uint32_t crc, const uint8_t *data, uint32_t bytes);

#endif
