// Open files, over calls that name a file by its path (plat.h). Four blocks of 4 KB are kept in memory.
// Results below zero are minus Linux's error numbers, which the Java library compares.
#ifndef FILES_H
#define FILES_H
#include "plat.h"

enum { FO_WRITE = 1, FO_READ_WRITE = 2, FO_CREATE = 0100, FO_NEW = 0200, FO_EMPTY = 01000, FO_APPEND = 02000 };     // Linux's O_ values
enum { E_MISSING = 2, E_IO = 5, E_BAD_FD = 9, E_BUSY = 16, E_EXISTS = 17, E_DEVICE = 19, E_NOT_FOLDER = 20, E_FOLDER = 21, E_INVALID = 22, E_MANY = 24,
       E_LARGE = 27, E_FULL = 28, E_NAME = 36, E_NOT_EMPTY = 39, E_REFUSED = 95 };

void     files_folder(const char *path);                                   // where relative paths begin; the text must stay
int      file_full_path(const char *path, char *to);                       // absolute, without "." and ".."; PATH_BYTES long
int      file_open(const char *path, uint32_t flags);                      // 3 and up
int32_t  file_read(int fd, void *to, uint32_t bytes);
int32_t  file_write(int fd, const void *from, uint32_t bytes);
int32_t  file_read_at(int fd, uint32_t at, void *to, uint32_t bytes);      // the position stays
int32_t  file_write_at(int fd, uint32_t at, const void *from, uint32_t bytes);
int      file_seek(int fd, uint32_t at);
uint32_t file_position(int fd);
uint32_t file_size(int fd);
const char *file_path(int fd);                                             // full; NULL if not open. The text stays there while it is open, and follows the file's name
uint32_t file_changes(int fd);                                             // counts what was written, and new names
int      file_resize(int fd, uint32_t size);
int      file_sync(int fd);
void     file_flush(const char *full_path);                                // if it is open: for others who read it by its path
int      file_close(int fd);
bool     file_is_open(int fd);
bool     file_can(int fd, bool write);
int      file_info(const char *path, PathKind *kind, uint32_t *size);      // PATH_NONE is no error
int      file_remove(const char *path);                                    // files and empty folders
int      file_rename(const char *from, const char *to);
int      file_make_folder(const char *path);
int32_t  file_entry(const char *folder, uint32_t index, char *name, uint32_t size);      // 1; 0 after the last
void     files_end(void);                                                  // writes what is left
const char *file_error(int error);                                         // of a positive number
extern uint32_t file_reads, file_writes;                                   // calls to plat_read_at and plat_write_at
#endif
