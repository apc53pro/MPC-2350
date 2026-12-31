#define __USE_MINGW_ANSI_STDIO 1
#define _CRT_RAND_S
#include "plat.h"
#include "files.h"
#include "vm.h"
#include <direct.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void plat_start(void) { _setmode(0, _O_BINARY); _setmode(1, _O_BINARY); _setmode(2, _O_BINARY); }
void *plat_ram(uint32_t bytes) {
    char *p = calloc(1, (size_t)bytes + 4096);
    if (!p) vm_fatal("this machine has no %u KB of memory left", bytes / 1024);
    return (void *)(((uintptr_t)p + 4095) & ~(uintptr_t)4095);
}
uint32_t plat_ram_left(void) { return UINT32_MAX; }
void *plat_fast_ram(uint32_t bytes) { return getenv("VM_NO_FAST") ? NULL : plat_ram(bytes); }
void plat_poll(void) {}
bool plat_stack_low(void) { return false; }
static char out_buffer[65536];
static uint32_t out_used;
static void out_all(int stream, const char *p, uint32_t n) {
    while (n) { int done = _write(stream, p, n); if (done <= 0) return; p += done; n -= (uint32_t)done; }
}
static void out_flush(void) { out_all(1, out_buffer, out_used); out_used = 0; }
void plat_out(int stream, const void *bytes, uint32_t count) {
    if (stream != 1 || count > sizeof out_buffer) { out_flush(); out_all(stream, bytes, count); return; }
    if (out_used + count > sizeof out_buffer) out_flush();
    memcpy(out_buffer + out_used, bytes, count);
    out_used += count;
}
int32_t plat_in(void *bytes, uint32_t count) { out_flush(); return _read(0, bytes, count); }
uint32_t plat_in_ready(void) {
    HANDLE in = (HANDLE)_get_osfhandle(0);
    DWORD n = 0;
    if (GetFileType(in) == FILE_TYPE_DISK) { int64_t left = _filelengthi64(0) - _telli64(0); return left > 0 ? (uint32_t)left : 0; }
    return PeekNamedPipe(in, NULL, 0, NULL, &n, NULL) ? n : 0;
}
void plat_exit(int status) { out_flush(); _exit(status); }

uint64_t plat_nanos(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
int64_t plat_millis(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
void plat_sleep(uint64_t nanos) { out_flush(); struct timespec t = {(time_t)(nanos / 1000000000u), (long)(nanos % 1000000000u)}; nanosleep(&t, NULL); }

bool plat_open(PlatFile *f, const char *path, bool write) {
    if (write) f->fd = _open(path, _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY | _O_TEMPORARY, _S_IREAD | _S_IWRITE);
    else {                                          // it may be deleted and renamed while it is open, as on Linux
        HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { errno = GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES; f->fd = -1; return false; }
        f->fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
    }
    if (f->fd < 0) return false;
    f->size = (uint64_t)_filelengthi64(f->fd);
    return true;
}
bool plat_read(PlatFile *f, uint64_t at, void *to, uint32_t bytes) {
    return _lseeki64(f->fd, (int64_t)at, SEEK_SET) == (int64_t)at && _read(f->fd, to, bytes) == (int)bytes;
}
bool plat_write(PlatFile *f, uint64_t at, const void *from, uint32_t bytes) {
    if (_lseeki64(f->fd, (int64_t)at, SEEK_SET) != (int64_t)at || _write(f->fd, from, bytes) != (int)bytes) return false;
    if (at + bytes > f->size) f->size = at + bytes;
    return true;
}
bool plat_open_swap(PlatFile *f, const char *path, uint32_t *room) { (void)room; return plat_open(f, path, true); }
void plat_swap_text(const PlatFile *f, char *to, uint32_t size) { snprintf(to, size, "%u MB", (unsigned)(f->size >> 20)); }
void plat_close(PlatFile *f) { _close(f->fd); f->fd = -1; }
bool plat_is_folder(const char *path) { struct _stat64 s; return !_stat64(path, &s) && (s.st_mode & _S_IFDIR); }
const char *plat_error(void) { return strerror(errno); }

// ---- files by path ----

int64_t plat_room = INT64_MAX;                      // for tests: this many bytes until the card is full
static int failure(void) {                          // Windows numbers a few errors in its own way
    switch (errno) { case ENOTEMPTY: return E_NOT_EMPTY; case ENAMETOOLONG: return E_NAME; case EACCES: return E_BUSY; default: return errno; }
}
int plat_path(const char *path, PathKind *kind, uint32_t *size) {
    struct _stat64 s;
    *kind = PATH_NONE; *size = 0;
    if (_stat64(path, &s)) return errno == ENOENT ? 0 : failure();
    *kind = s.st_mode & _S_IFDIR ? PATH_FOLDER : PATH_FILE;
    if (*kind == PATH_FILE) { if (s.st_size > INT32_MAX) return E_LARGE; *size = (uint32_t)s.st_size; }
    return 0;
}
int32_t plat_read_at(const char *path, uint32_t at, void *to, uint32_t bytes) {
    int fd = _open(path, _O_RDONLY | _O_BINARY);
    if (fd < 0) return -failure();
    int n = _lseek(fd, (long)at, SEEK_SET) < 0 ? -1 : _read(fd, to, bytes), e = failure();
    _close(fd);
    return n < 0 ? -e : n;
}
int plat_write_at(const char *path, uint32_t at, const void *from, uint32_t bytes) {
    if (plat_room < bytes) return E_FULL;
    plat_room -= bytes;
    int fd = _open(path, _O_WRONLY | _O_BINARY);
    if (fd < 0) return failure();
    bool ok = _filelength(fd) >= (long)at && _lseek(fd, (long)at, SEEK_SET) >= 0 && _write(fd, from, bytes) == (int)bytes;
    int e = failure();
    _close(fd);
    return ok ? 0 : e ? e : E_IO;
}
int plat_create(const char *path) {
    int fd = _open(path, _O_WRONLY | _O_BINARY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
    if (fd < 0) return failure();
    _close(fd);
    return 0;
}
int plat_remove(const char *path) { return _unlink(path) ? failure() : 0; }
int plat_make_folder(const char *path) { return _mkdir(path) ? failure() : 0; }
int plat_remove_folder(const char *path) { return _rmdir(path) ? failure() : 0; }
int plat_rename(const char *from, const char *to) { return rename(from, to) ? failure() : 0; }
int32_t plat_entry(const char *folder, uint32_t index, char *name, uint32_t size) {
    DIR *d = opendir(folder);
    if (!d) return -failure();
    int32_t found = 0;
    for (struct dirent *e; !found && (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && !index--) { snprintf(name, size, "%s", e->d_name); found = 1; }
    closedir(d);
    return found;
}
void plat_random(void *to, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) { unsigned v; rand_s(&v); ((uint8_t *)to)[i] = (uint8_t)v; }
}
