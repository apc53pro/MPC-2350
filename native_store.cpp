#include "native_store.h"

#include <string.h>

namespace
{
// Directory sector: header, then the entries.
//   0x00 magic 'NSTD'   0x04 u16 version, u16 entry count
//   0x08 sequence       0x0c CRC32 of the sector with these four bytes zero
//   0x10 launch counter 0x14..0x1f zero
//   0x20 entries, NarmStoreEntry each
const uint32_t kDirectoryMagic = 0x4454534eu;
const uint16_t kDirectoryVersion = 1u;
const uint32_t kHeaderBytes = 0x20u;
const uint32_t kCrcOffset = 0x0cu;
static_assert(sizeof(NarmStoreKey) == 24u, "store key layout");
static_assert(sizeof(NarmStoreEntry) == 76u, "store entry layout");
static_assert(kHeaderBytes + NARM_STORE_MAX_ENTRIES * sizeof(NarmStoreEntry) <=
                  NARM_STORE_SECTOR_BYTES,
              "the directory must fit one sector");

NarmStoreFlash store_flash = {};
bool store_ready = false;
NarmStoreEntry entries[NARM_STORE_MAX_ENTRIES];
uint32_t entry_count = 0u;
uint32_t sequence = 0u;
uint32_t launch_counter = 0u;
// Index (0 or 1) of the directory copy holding the current sequence; the
// next write goes to the other one.
uint32_t current_copy = 1u;

uint32_t read_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

void write_le32(uint8_t *p, uint32_t value)
{
  p[0] = (uint8_t)value;
  p[1] = (uint8_t)(value >> 8);
  p[2] = (uint8_t)(value >> 16);
  p[3] = (uint8_t)(value >> 24);
}

uint32_t directory_offset(uint32_t copy)
{
  return store_flash.store_offset + (store_flash.store_sectors + copy) * NARM_STORE_SECTOR_BYTES;
}

const uint8_t *block_address_of(const NarmStoreEntry &entry)
{
  return store_flash.mapped + store_flash.store_offset +
         entry.first_sector * NARM_STORE_SECTOR_BYTES;
}

uint32_t sectors_for(uint32_t bytes)
{
  return (bytes + NARM_STORE_SECTOR_BYTES - 1u) / NARM_STORE_SECTOR_BYTES;
}

bool keys_equal(const NarmStoreKey &a, const NarmStoreKey &b)
{
  return a.image_crc == b.image_crc && a.image_bytes == b.image_bytes &&
         memcmp(a.build_id, b.build_id, sizeof(a.build_id)) == 0;
}

void remove_entry(uint32_t index)
{
  for (uint32_t i = index + 1u; i < entry_count; ++i) entries[i - 1u] = entries[i];
  --entry_count;
}

// Sorts by first sector, so free runs are the gaps between neighbours.
void sort_entries()
{
  for (uint32_t i = 1; i < entry_count; ++i)
  {
    NarmStoreEntry entry = entries[i];
    uint32_t j = i;
    while (j > 0 && entries[j - 1u].first_sector > entry.first_sector)
    {
      entries[j] = entries[j - 1u];
      --j;
    }
    entries[j] = entry;
  }
}

bool entry_plausible(const NarmStoreEntry &entry)
{
  return entry.block_bytes != 0u && entry.sector_count == sectors_for(entry.block_bytes) &&
         entry.first_sector < store_flash.store_sectors &&
         entry.sector_count <= store_flash.store_sectors - entry.first_sector;
}

// Reads one directory copy; false if it is not a valid directory.
bool read_copy(uint32_t copy, uint32_t &copy_sequence, uint32_t &copy_count)
{
  const uint8_t *raw = store_flash.mapped + directory_offset(copy);
  if (read_le32(raw) != kDirectoryMagic) return false;
  const uint16_t version = (uint16_t)(raw[4] | (raw[5] << 8));
  copy_count = (uint32_t)(raw[6] | (raw[7] << 8));
  if (version != kDirectoryVersion || copy_count > NARM_STORE_MAX_ENTRIES) return false;
  const uint8_t zero[4] = {};
  uint32_t crc = narm_store_crc32(0u, raw, kCrcOffset);
  crc = narm_store_crc32(crc, zero, sizeof(zero));
  crc = narm_store_crc32(crc, raw + kCrcOffset + 4u,
                         NARM_STORE_SECTOR_BYTES - kCrcOffset - 4u);
  if (crc != read_le32(raw + kCrcOffset)) return false;
  copy_sequence = read_le32(raw + 8u);
  return true;
}

bool write_directory()
{
  uint8_t *sector = store_flash.scratch;
  memset(sector, 0xff, NARM_STORE_SECTOR_BYTES);
  memset(sector, 0, kHeaderBytes);
  write_le32(sector, kDirectoryMagic);
  sector[4] = (uint8_t)kDirectoryVersion;
  sector[5] = (uint8_t)(kDirectoryVersion >> 8);
  sector[6] = (uint8_t)entry_count;
  sector[7] = (uint8_t)(entry_count >> 8);
  write_le32(sector + 8u, sequence + 1u);
  write_le32(sector + 0x10u, launch_counter);
  memcpy(sector + kHeaderBytes, entries, entry_count * sizeof(NarmStoreEntry));
  write_le32(sector + kCrcOffset, narm_store_crc32(0u, sector, NARM_STORE_SECTOR_BYTES));

  const uint32_t target = current_copy ^ 1u;
  const uint32_t offset = directory_offset(target);
  if (!store_flash.erase_sector(store_flash.context, offset) ||
      !store_flash.program_sector(store_flash.context, offset, sector))
  {
    return false;
  }
  ++sequence;
  current_copy = target;
  return true;
}

// First free run of `sectors` sectors among the entries not marked in
// `skip`, or UINT32_MAX. The entries must be sorted.
uint32_t find_free_run(uint32_t sectors, const bool *skip)
{
  uint32_t next = 0u;
  for (uint32_t i = 0; i < entry_count; ++i)
  {
    if (skip && skip[i]) continue;
    if (entries[i].first_sector >= next && entries[i].first_sector - next >= sectors) return next;
    const uint32_t end = entries[i].first_sector + entries[i].sector_count;
    if (end > next) next = end;
  }
  if (store_flash.store_sectors >= next && store_flash.store_sectors - next >= sectors) return next;
  return UINT32_MAX;
}

bool idle(const NarmStoreEntry &entry, NarmStoreInUseFn in_use, void *in_use_context)
{
  return !(in_use && in_use(in_use_context, block_address_of(entry), entry.block_bytes));
}

}  // namespace

uint32_t narm_store_crc32(uint32_t crc, const uint8_t *data, uint32_t bytes)
{
  static const uint32_t nibble[16] = {
      0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu, 0x76dc4190u, 0x6b6b51f4u,
      0x4db26158u, 0x5005713cu, 0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
      0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu};
  crc = ~crc;
  for (uint32_t i = 0; i < bytes; ++i)
  {
    crc ^= data[i];
    crc = (crc >> 4) ^ nibble[crc & 15u];
    crc = (crc >> 4) ^ nibble[crc & 15u];
  }
  return ~crc;
}

bool narm_store_begin(const NarmStoreFlash &flash)
{
  store_flash = flash;
  store_ready = false;
  entry_count = 0u;
  sequence = 0u;
  launch_counter = 0u;
  current_copy = 1u;
  if (!flash.mapped || !flash.erase_sector || !flash.program_sector || !flash.scratch ||
      flash.store_sectors == 0u || (flash.store_offset % NARM_STORE_SECTOR_BYTES) != 0u)
  {
    return false;
  }

  uint32_t sequences[2] = {};
  uint32_t counts[2] = {};
  const bool valid[2] = {read_copy(0u, sequences[0], counts[0]),
                         read_copy(1u, sequences[1], counts[1])};
  if (valid[0] || valid[1])
  {
    const uint32_t copy = (valid[0] && (!valid[1] || sequences[0] >= sequences[1])) ? 0u : 1u;
    const uint8_t *raw = flash.mapped + directory_offset(copy);
    current_copy = copy;
    sequence = sequences[copy];
    launch_counter = read_le32(raw + 0x10u);
    for (uint32_t i = 0; i < counts[copy]; ++i)
    {
      NarmStoreEntry entry;
      memcpy(&entry, raw + kHeaderBytes + i * sizeof(NarmStoreEntry), sizeof(entry));
      entry.name[NARM_STORE_NAME_BYTES - 1u] = '\0';
      if (!entry_plausible(entry)) continue;
      bool overlaps = false;
      for (uint32_t j = 0; j < entry_count && !overlaps; ++j)
      {
        overlaps = entry.first_sector < entries[j].first_sector + entries[j].sector_count &&
                   entries[j].first_sector < entry.first_sector + entry.sector_count;
      }
      if (overlaps) continue;
      if (entry.last_launch > launch_counter) launch_counter = entry.last_launch;
      entries[entry_count++] = entry;
    }
  }
  store_ready = true;
  return true;
}

bool narm_store_ready()
{
  return store_ready;
}

NarmStoreStatus narm_store_find(const NarmStoreKey &key, const uint8_t **block_address,
                                uint32_t *block_bytes)
{
  if (!store_ready) return NARM_STORE_UNAVAILABLE;
  for (uint32_t i = 0; i < entry_count; ++i)
  {
    if (!keys_equal(entries[i].key, key)) continue;
    const uint8_t *address = block_address_of(entries[i]);
    if (narm_store_crc32(0u, address, entries[i].block_bytes) != entries[i].block_crc)
    {
      remove_entry(i);
      return NARM_STORE_NOT_FOUND;
    }
    if (block_address) *block_address = address;
    if (block_bytes) *block_bytes = entries[i].block_bytes;
    return NARM_STORE_OK;
  }
  return NARM_STORE_NOT_FOUND;
}

NarmStoreStatus narm_store_install_start(NarmStoreInstall &job, const NarmStoreKey &key,
                                         const char *name, uint32_t block_bytes,
                                         const NarmStoreSource &source, NarmStoreInUseFn in_use,
                                         void *in_use_context)
{
  if (!store_ready) return NARM_STORE_UNAVAILABLE;
  if (!source.read || block_bytes == 0u) return NARM_STORE_SOURCE_ERROR;
  const uint32_t sectors = sectors_for(block_bytes);
  if (sectors > store_flash.store_sectors) return NARM_STORE_TOO_LARGE;

  // A stale entry for the same key is replaced.
  for (uint32_t i = 0; i < entry_count; ++i)
  {
    if (keys_equal(entries[i].key, key) && idle(entries[i], in_use, in_use_context))
    {
      remove_entry(i);
      break;
    }
  }

  // Choose evictions, least recently launched idle block first, without
  // changing anything yet: a failure before writing leaves the store as it was.
  sort_entries();
  bool evict[NARM_STORE_MAX_ENTRIES] = {};
  uint32_t kept = entry_count;
  uint32_t first = UINT32_MAX;
  while (true)
  {
    if (kept < NARM_STORE_MAX_ENTRIES)
    {
      first = find_free_run(sectors, evict);
      if (first != UINT32_MAX) break;
    }
    uint32_t victim = UINT32_MAX;
    for (uint32_t i = 0; i < entry_count; ++i)
    {
      if (evict[i] || !idle(entries[i], in_use, in_use_context)) continue;
      if (victim == UINT32_MAX || entries[i].last_launch < entries[victim].last_launch) victim = i;
    }
    if (victim == UINT32_MAX)
    {
      return kept >= NARM_STORE_MAX_ENTRIES ? NARM_STORE_DIRECTORY_FULL : NARM_STORE_NO_SPACE;
    }
    evict[victim] = true;
    --kept;
  }

  const uint8_t *address = store_flash.mapped + store_flash.store_offset +
                           first * NARM_STORE_SECTOR_BYTES;
  if (source.prepare && !source.prepare(source.context, address)) return NARM_STORE_SOURCE_ERROR;
  for (uint32_t i = entry_count; i-- > 0;)
  {
    if (evict[i]) remove_entry(i);
  }

  // From here evicted sectors are overwritten: the RAM directory keeps the
  // evictions even if the install fails, and their blocks fail the CRC
  // check if an older directory still names them.
  job = {};
  job.source = source;
  job.entry.key = key;
  job.entry.first_sector = first;
  job.entry.sector_count = sectors;
  job.entry.block_bytes = block_bytes;
  if (name) strncpy(job.entry.name, name, NARM_STORE_NAME_BYTES - 1u);
  return NARM_STORE_PENDING;
}

NarmStoreStatus narm_store_install_step(NarmStoreInstall &job, const uint8_t **block_address)
{
  NarmStoreEntry &entry = job.entry;
  if (!job.source.read) return NARM_STORE_SOURCE_ERROR;
  if (job.done < entry.sector_count)
  {
    uint8_t *sector = store_flash.scratch;
    const uint32_t offset = job.done * NARM_STORE_SECTOR_BYTES;
    const uint32_t remaining = entry.block_bytes - offset;
    const uint32_t bytes = remaining < NARM_STORE_SECTOR_BYTES ? remaining : NARM_STORE_SECTOR_BYTES;
    memset(sector, 0xff, NARM_STORE_SECTOR_BYTES);
    if (!job.source.read(job.source.context, offset, sector, bytes)) return NARM_STORE_SOURCE_ERROR;
    const uint32_t flash_offset = store_flash.store_offset +
                                  (entry.first_sector + job.done) * NARM_STORE_SECTOR_BYTES;
    if (!store_flash.erase_sector(store_flash.context, flash_offset) ||
        !store_flash.program_sector(store_flash.context, flash_offset, sector))
    {
      return NARM_STORE_FLASH_ERROR;
    }
    entry.block_crc = narm_store_crc32(entry.block_crc, sector, bytes);
    ++job.done;
    return NARM_STORE_PENDING;
  }

  job.source = {};
  entry.last_launch = ++launch_counter;
  entries[entry_count++] = entry;
  if (!write_directory())
  {
    // A failed commit must not turn the next launch into a cache hit.
    --entry_count;
    return NARM_STORE_FLASH_ERROR;
  }
  if (block_address) *block_address = block_address_of(entry);
  return NARM_STORE_OK;
}

NarmStoreStatus narm_store_install(const NarmStoreKey &key, const char *name,
                                   uint32_t block_bytes, const NarmStoreSource &source,
                                   NarmStoreInUseFn in_use, void *in_use_context,
                                   void (*progress)(uint32_t done, uint32_t total),
                                   const uint8_t **block_address)
{
  NarmStoreInstall job = {};
  NarmStoreStatus status = narm_store_install_start(job, key, name, block_bytes, source,
                                                    in_use, in_use_context);
  while (status == NARM_STORE_PENDING)
  {
    status = narm_store_install_step(job, block_address);
    if (progress && status == NARM_STORE_PENDING) progress(job.done, job.entry.sector_count);
  }
  return status;
}

void narm_store_touch(const uint8_t *block_address)
{
  for (uint32_t i = 0; i < entry_count; ++i)
  {
    if (block_address_of(entries[i]) == block_address)
    {
      entries[i].last_launch = ++launch_counter;
      return;
    }
  }
}

NarmStoreStatus narm_store_clear(NarmStoreInUseFn in_use, void *in_use_context)
{
  if (!store_ready) return NARM_STORE_UNAVAILABLE;
  for (uint32_t i = entry_count; i-- > 0;)
  {
    if (idle(entries[i], in_use, in_use_context)) remove_entry(i);
  }
  return write_directory() ? NARM_STORE_OK : NARM_STORE_FLASH_ERROR;
}

uint32_t narm_store_entry_count()
{
  return entry_count;
}

const NarmStoreEntry *narm_store_entry(uint32_t index)
{
  return index < entry_count ? &entries[index] : nullptr;
}

uint32_t narm_store_free_sectors()
{
  uint32_t used = 0u;
  for (uint32_t i = 0; i < entry_count; ++i) used += entries[i].sector_count;
  return store_flash.store_sectors - used;
}

uint32_t narm_store_largest_free_run()
{
  sort_entries();
  uint32_t next = 0u;
  uint32_t largest = 0u;
  for (uint32_t i = 0; i < entry_count; ++i)
  {
    if (entries[i].first_sector > next && entries[i].first_sector - next > largest)
    {
      largest = entries[i].first_sector - next;
    }
    const uint32_t end = entries[i].first_sector + entries[i].sector_count;
    if (end > next) next = end;
  }
  if (store_flash.store_sectors - next > largest) largest = store_flash.store_sectors - next;
  return largest;
}

uint32_t narm_store_sequence()
{
  return sequence;
}
