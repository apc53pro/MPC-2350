#ifndef FILE_IO_HANDLES_H
#define FILE_IO_HANDLES_H

#include <stdint.h>

// SD files that programs keep open between calls. Each handle belongs to the
// process that opened it. OPEN_FILE_DESIGN.md has the rules.
enum FileIoOpenFlag : uint32_t
{
  FILE_IO_OPEN_READ = 1u << 0,
  FILE_IO_OPEN_WRITE = 1u << 1,
  FILE_IO_OPEN_CREATE = 1u << 2, // make the file if it is missing
  FILE_IO_OPEN_EMPTY = 1u << 3   // discard the old contents
};

static constexpr uint32_t FILE_IO_MAX_OPEN = 8u;
static constexpr uint32_t FILE_IO_MAX_OPEN_PER_PROCESS = 4u;

// A handle above 0, or a FileIoResult. reserve_bytes, if not 0, reserves that
// size in one piece and needs WRITE, CREATE and EMPTY.
int32_t file_io_open(uint32_t pid, const char *path, uint32_t flags,
                     uint32_t reserve_bytes);
int32_t file_io_read(uint32_t pid, int32_t handle, void *destination,
                     uint32_t file_offset, uint32_t byte_count);
int32_t file_io_write(uint32_t pid, int32_t handle, const void *source,
                      uint32_t file_offset, uint32_t byte_count);
int32_t file_io_sync(uint32_t pid, int32_t handle);
int32_t file_io_close(uint32_t pid, int32_t handle);
void file_io_close_all(uint32_t pid);

// True if any process has this SD file open. The caller holds the SD bus and
// has checked the card; the path is already normalized.
bool file_io_sd_path_open(const char *path);

#endif
