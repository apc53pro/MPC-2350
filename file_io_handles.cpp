#include "file_io_handles.h"

#include "SDmgr.h"
#include "file_io_runtime.h"
#include "globals.h"

#include <limits.h>
#include <new>
#include <strings.h>

namespace
{
constexpr uint32_t kSlotBits = 3u;
static_assert(FILE_IO_MAX_OPEN == 1u << kSlotBits, "handle layout");

struct OpenFile
{
  FirmwareFile file;
  uint32_t pid;
  uint32_t mount;  // sd_mount_generation() when it was opened
  int32_t handle;  // 0 while the slot is free
  bool writable;
};

// PSRAM is not cleared at boot: the first open initializes the slots.
PSRAM OpenFile slots[FILE_IO_MAX_OPEN];
bool slots_ready = false;
uint32_t open_count = 0u;
uint32_t next_use = 1u;

bool stale(const OpenFile &slot) { return slot.mount != sd_mount_generation(); }

void free_slot(OpenFile &slot)
{
  // Starts a new object without closing the old one: after a remount, a close
  // would write the old directory entry to whatever card is there now.
  new (&slot.file) FirmwareFile();
  slot.pid = 0u;
  slot.handle = 0;
  --open_count;
}

int32_t close_slot(OpenFile &slot)
{
  const int32_t result = stale(slot) ? (int32_t)FILE_IO_ERR_STORAGE
                       : slot.file.close() ? 0 : (int32_t)FILE_IO_ERR_IO;
  free_slot(slot);
  return result;
}

OpenFile *find_slot(uint32_t pid, int32_t handle)
{
  if (handle <= 0 || open_count == 0u) return nullptr;
  OpenFile &slot = slots[(uint32_t)handle & (FILE_IO_MAX_OPEN - 1u)];
  return slot.handle == handle && slot.pid == pid ? &slot : nullptr;
}

// The first sector identifies a file under any spelling of its path. Files
// without data have none, so those compare by directory position and name.
bool same_file(FirmwareFile &a, FirmwareFile &b)
{
  if (a.firstSector() != b.firstSector()) return false;
  if (a.firstSector() != 0u) return true;
  if (a.dirIndex() != b.dirIndex()) return false;
  char name_a[64] = {0};
  char name_b[64] = {0};
  a.getName(name_a, sizeof(name_a));
  b.getName(name_b, sizeof(name_b));
  return strcasecmp(name_a, name_b) == 0;
}

// A slot on the mounted card that has this file open, for writing if
// `writers_only`.
bool path_open(const char *path, bool writers_only)
{
  if (open_count == 0u) return false;
  FirmwareFile file;
  if (!file.open(&SD, path, FIRMWARE_FILE_READ)) return false;
  bool found = false;
  for (OpenFile &slot : slots)
    if (slot.handle != 0 && !stale(slot) && (slot.writable || !writers_only) &&
        same_file(file, slot.file))
      found = true;
  file.close();
  return found;
}
}

bool file_io_sd_path_open(const char *path) { return path_open(path, false); }

int32_t file_io_open(uint32_t pid, const char *path, uint32_t flags,
                     uint32_t reserve_bytes)
{
  const bool writable = (flags & FILE_IO_OPEN_WRITE) != 0u;
  const uint32_t fresh = FILE_IO_OPEN_WRITE | FILE_IO_OPEN_CREATE | FILE_IO_OPEN_EMPTY;
  char scratch[FILE_IO_PATH_BYTES];
  const char *normalized = file_io_normalized_path(FILE_IO_SD, path, scratch);
  if (!normalized || (flags & ~(fresh | FILE_IO_OPEN_READ)) != 0u ||
      (flags & (FILE_IO_OPEN_READ | FILE_IO_OPEN_WRITE)) == 0u ||
      (!writable && (flags & fresh) != 0u) ||
      (reserve_bytes != 0u && (flags & fresh) != fresh))
    return FILE_IO_ERR_ARGUMENTS;

  SdBusGuard guard;
  if (sdEnsureReady() != 1) return FILE_IO_ERR_STORAGE;
  if (!slots_ready)
  {
    for (OpenFile &slot : slots)
    {
      new (&slot.file) FirmwareFile();
      slot.handle = 0;
    }
    slots_ready = true;
  }
  OpenFile *slot = nullptr;
  uint32_t owned = 0u;
  for (OpenFile &candidate : slots)
  {
    if (candidate.handle == 0) { if (!slot) slot = &candidate; }
    else if (candidate.pid == pid) ++owned;
  }
  // One writer alone, or any number of readers.
  if (!slot || owned >= FILE_IO_MAX_OPEN_PER_PROCESS || path_open(normalized, !writable))
    return FILE_IO_ERR_OPEN;

  oflag_t mode = !writable ? O_RDONLY : (flags & FILE_IO_OPEN_READ) ? O_RDWR : O_WRONLY;
  if (flags & FILE_IO_OPEN_CREATE) mode |= O_CREAT;
  if (flags & FILE_IO_OPEN_EMPTY) mode |= O_TRUNC;
  if (!slot->file.open(&SD, normalized, mode))
    return SD.exists(normalized) ? FILE_IO_ERR_OPEN : FILE_IO_ERR_NOT_FOUND;
  if (!slot->file.isFile())
  {
    slot->file.close();
    return FILE_IO_ERR_OPEN;
  }
  if (reserve_bytes != 0u)
  {
    if (!slot->file.preAllocate(reserve_bytes))
    {
      slot->file.close();
      return FILE_IO_ERR_SPACE;
    }
  }
  // Marks a file that lies in one piece, so SdFat computes positions in it
  // instead of following its cluster chain from the start.
  else if (slot->file.fileSize() != 0u)
    slot->file.contiguousRange(nullptr, nullptr);

  slot->pid = pid;
  slot->mount = sd_mount_generation();
  slot->writable = writable;
  slot->handle = (int32_t)(next_use << kSlotBits | (uint32_t)(slot - slots));
  if (++next_use > (uint32_t)INT32_MAX >> kSlotBits) next_use = 1u;
  ++open_count;
  return slot->handle;
}

int32_t file_io_read(uint32_t pid, int32_t handle, void *destination,
                     uint32_t file_offset, uint32_t byte_count)
{
  SdBusGuard guard;
  OpenFile *slot = find_slot(pid, handle);
  if (!slot || byte_count > INT32_MAX || (byte_count != 0u && !destination))
    return FILE_IO_ERR_ARGUMENTS;
  if (stale(*slot)) return FILE_IO_ERR_STORAGE;
  if (file_offset > slot->file.fileSize() || !slot->file.seekSet(file_offset))
    return FILE_IO_ERR_SEEK;
  if (byte_count == 0u) return 0;
  const int bytes = slot->file.read(destination, byte_count);
  return bytes < 0 ? (int32_t)FILE_IO_ERR_IO : (int32_t)bytes;
}

int32_t file_io_write(uint32_t pid, int32_t handle, const void *source,
                      uint32_t file_offset, uint32_t byte_count)
{
  SdBusGuard guard;
  OpenFile *slot = find_slot(pid, handle);
  if (!slot || !slot->writable || byte_count > INT32_MAX ||
      (byte_count != 0u && !source))
    return FILE_IO_ERR_ARGUMENTS;
  if (stale(*slot)) return FILE_IO_ERR_STORAGE;
  if (file_offset > slot->file.fileSize() || !slot->file.seekSet(file_offset))
    return FILE_IO_ERR_SEEK;
  if (byte_count == 0u) return 0;
  const bool had_data = slot->file.firstSector() != 0u;
  if (slot->file.write(source, byte_count) != byte_count) return FILE_IO_ERR_IO;
  // The card must know the first sector for same_file() to find this file.
  if (!had_data && !slot->file.sync()) return FILE_IO_ERR_IO;
  return (int32_t)byte_count;
}

int32_t file_io_sync(uint32_t pid, int32_t handle)
{
  SdBusGuard guard;
  OpenFile *slot = find_slot(pid, handle);
  if (!slot) return FILE_IO_ERR_ARGUMENTS;
  if (stale(*slot)) return FILE_IO_ERR_STORAGE;
  return slot->file.sync() ? 0 : (int32_t)FILE_IO_ERR_IO;
}

int32_t file_io_close(uint32_t pid, int32_t handle)
{
  SdBusGuard guard;
  OpenFile *slot = find_slot(pid, handle);
  return slot ? close_slot(*slot) : (int32_t)FILE_IO_ERR_ARGUMENTS;
}

void file_io_close_all(uint32_t pid)
{
  if (open_count == 0u) return;
  SdBusGuard guard;
  for (OpenFile &slot : slots)
    if (slot.handle != 0 && slot.pid == pid) close_slot(slot);
}
