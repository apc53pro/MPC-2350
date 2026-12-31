#include "files.h"
#include <stdio.h>
#include <string.h>

enum { FILES = 288, BLOCKS = 4, BLOCK = 4096, FIRST = 3, LARGEST = 0x7fffffff };
typedef struct {                                    // one for each file, however often it is open
    char path[PATH_BYTES];
    uint32_t size, on_card;                         // bytes: with what is still in memory, and without
    int error;                                      // of an earlier write, not yet reported
    uint32_t changes;
    uint16_t users;
    bool random, doomed;                            // doomed: deleted while open; it has a hidden name, and goes away with its last user
} File;
typedef struct { File *file; uint32_t at, flags; } Open;
typedef struct { File *file; uint32_t at, from, to, used; } Block;       // from..to is changed; used: when, by the clock below
static File files[FILES];
static Open opened[FILES];
static Block blocks[BLOCKS];
static uint8_t memory[BLOCKS][BLOCK];
static uint32_t clock;
uint32_t file_reads, file_writes;

// ---- names ----

static const char *folder = "/";
void files_folder(const char *path) { folder = path; }

int file_full_path(const char *path, char *to) {
    uint32_t n = 0;
    for (int part = path[0] == '/'; part < 2; ++part) for (const char *p = part ? path : folder; *p;) {
        while (*p == '/') ++p;
        const char *end = p;
        while (*end && *end != '/') ++end;
        uint32_t length = (uint32_t)(end - p);
        if (length == 2 && p[0] == '.' && p[1] == '.') { while (n && to[--n] != '/') {} }
        else if (length && !(length == 1 && *p == '.')) {
            if (n + length + 2 > PATH_BYTES) return -E_NAME;
            to[n++] = '/';
            memcpy(to + n, p, length);
            n += length;
        }
        p = end;
    }
    if (!n) to[n++] = '/';
    to[n] = 0;
    return 0;
}
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool same_name(const char *a, const char *b) { while (*a && lower(*a) == lower(*b)) ++a, ++b; return lower(*a) == lower(*b); }
static bool is_random(const char *path) { return !strcmp(path, "/dev/random") || !strcmp(path, "/dev/urandom"); }
static File *known(const char *path) { for (File *f = files; f < files + FILES; ++f) if (f->users && !f->doomed && same_name(f->path, path)) return f; return NULL; }
#define HIDDEN ".gone-"

static const char *const texts[] = {
    [1] = "Operation not permitted", [E_MISSING] = "No such file or directory", [E_IO] = "Input/output error", [E_BAD_FD] = "Bad file descriptor", [13] = "Permission denied",
    [E_BUSY] = "Device or resource busy", [E_EXISTS] = "File exists", [18] = "Invalid cross-device link", [E_DEVICE] = "No such device", [E_NOT_FOLDER] = "Not a directory", [E_FOLDER] = "Is a directory", [E_INVALID] = "Invalid argument",
    [E_MANY] = "Too many open files", [E_LARGE] = "File too large", [E_FULL] = "No space left on device", [30] = "Read-only file system", [E_NAME] = "File name too long", [E_NOT_EMPTY] = "Directory not empty", [E_REFUSED] = "Operation not supported",
};
const char *file_error(int error) { return error > 0 && error < (int)(sizeof texts / sizeof *texts) && texts[error] ? texts[error] : "Unknown error"; }

// ---- the blocks in memory ----

static int put(File *f, uint32_t at, const void *from, uint32_t bytes) {
    static const uint8_t zeros[BLOCK];
    int e = 0;
    while (!e && f->on_card < at) {                 // the card's calls cannot leave a gap
        uint32_t n = at - f->on_card < sizeof zeros ? at - f->on_card : sizeof zeros;
        ++file_writes;
        if (!(e = plat_write_at(f->path, f->on_card, zeros, n))) f->on_card += n;
    }
    ++file_writes;
    if (!e) e = plat_write_at(f->path, at, from, bytes);
    if (!e && at + bytes > f->on_card) f->on_card = at + bytes;
    return e;
}
static int flush_file(File *f);
static int flush(Block *b) {                        // an error stays with the file until somebody asks
    if (b->from >= b->to) return 0;
    File *f = b->file;
    if (b->at + b->from > f->on_card) for (Block *o = blocks; o < blocks + BLOCKS; ++o) if (o->file == f && o->at < b->at && o->from < o->to) return flush_file(f);
    int e = put(f, b->at + b->from, memory[b - blocks] + b->from, b->to - b->from);
    b->from = b->to = 0;
    if (e) {
        f->error = e;
        for (Block *o = blocks; o < blocks + BLOCKS; ++o) if (o->file == f) { o->file = NULL; o->from = o->to = 0; }
        f->size = f->on_card;
    }
    return e;
}
static int flush_file(File *f) {
    for (;;) {                                      // from the front of the file to its end
        Block *first = NULL;
        for (Block *b = blocks; b < blocks + BLOCKS; ++b) if (b->file == f && b->from < b->to && (!first || b->at < first->at)) first = b;
        if (!first) break;
        int e = flush(first);
        if (e) return e;
    }
    return 0;
}
void file_flush(const char *path) { File *f = known(path); if (f) flush_file(f); }
static int reported(File *f) { int e = f->error; f->error = 0; return -e; }
static void forget(File *f) { for (Block *b = blocks; b < blocks + BLOCKS; ++b) if (b->file == f) { b->file = NULL; b->from = b->to = 0; } }

static int block_at(File *f, uint32_t at, Block **out) {        // the block of the file that holds this byte
    Block *old = blocks;
    at &= ~(uint32_t)(BLOCK - 1);
    for (Block *b = blocks; b < blocks + BLOCKS; ++b) {
        if (b->file == f && b->at == at) { b->used = ++clock; *out = b; return 0; }
        if (old->file && (!b->file || b->used < old->used)) old = b;
    }
    if (old->file) flush(old);
    uint8_t *m = memory[old - blocks];
    old->file = NULL;
    int32_t n = 0;
    if (at < f->on_card) {
        ++file_reads;
        n = plat_read_at(f->path, at, m, BLOCK);
        if (n < 0) return n;
    }
    memset(m + n, 0, BLOCK - (uint32_t)n);
    *old = (Block){f, at, 0, 0, ++clock};
    *out = old;
    return 0;
}

// ---- open files ----

static int resize(int fd, uint32_t size);

static Open *of(int fd) { return fd >= FIRST && fd < FIRST + FILES && opened[fd - FIRST].file ? &opened[fd - FIRST] : NULL; }
bool file_is_open(int fd) { return of(fd) != NULL; }
bool file_can(int fd, bool write) { Open *o = of(fd); return o && (o->flags & FO_READ_WRITE || (o->flags & FO_WRITE) == (write ? FO_WRITE : 0)); }

int file_open(const char *path, uint32_t flags) {
    char full[PATH_BYTES];
    int e = file_full_path(path, full), fd = 0;
    if (e) return e;
    bool write = flags & (FO_WRITE | FO_READ_WRITE);
    while (fd < FILES && opened[fd].file) ++fd;
    if (fd == FILES) return -E_MANY;
    File *f = known(full);
    if (!f) {
        PathKind kind = PATH_FILE;
        uint32_t size = 0;
        bool random = is_random(full);
        if (!random && (e = plat_path(full, &kind, &size))) return -e;
        if (kind == PATH_FOLDER) return -(flags & FO_NEW ? E_EXISTS : E_FOLDER);
        if (kind == PATH_NONE) {
            if (!(flags & FO_CREATE)) return -E_MISSING;
            if ((e = plat_create(full))) return -e;
        } else if (flags & FO_CREATE && flags & FO_NEW) return -E_EXISTS;
        for (f = files; f->users; ++f) {}           // there are as many as open files
        f->doomed = false;
        strcpy(f->path, full);
        f->size = f->on_card = size;
        f->error = 0;
        f->changes = 0;
        f->random = random;
    } else if (flags & FO_CREATE && flags & FO_NEW) return -E_EXISTS;
    ++f->users;
    opened[fd] = (Open){f, 0, flags};
    if (write && flags & FO_EMPTY && f->size && (e = file_resize(fd + FIRST, 0))) { --f->users; opened[fd].file = NULL; return e; }
    return fd + FIRST;
}
int32_t file_read_at(int fd, uint32_t at, void *to, uint32_t bytes) {
    Open *o = of(fd);
    if (!o || !file_can(fd, false)) return -E_BAD_FD;
    File *f = o->file;
    if (f->random) { plat_random(to, bytes); return (int32_t)bytes; }
    if (at >= f->size) return 0;
    if (bytes > f->size - at) bytes = f->size - at;
    for (uint32_t i = 0, n; i < bytes; i += n) {
        Block *b;
        int e = block_at(f, at + i, &b);
        if (e) return i ? (int32_t)i : e;
        uint32_t in = (at + i) & (BLOCK - 1);
        n = BLOCK - in < bytes - i ? BLOCK - in : bytes - i;
        memcpy((uint8_t *)to + i, memory[b - blocks] + in, n);
    }
    return (int32_t)bytes;
}
int32_t file_write_at(int fd, uint32_t at, const void *from, uint32_t bytes) {
    Open *o = of(fd);
    if (!o || !file_can(fd, true)) return -E_BAD_FD;
    File *f = o->file;
    if (f->random) return (int32_t)bytes;
    if (f->error) return reported(f);
    if (at > LARGEST - bytes || at > LARGEST) return -E_LARGE;
    if (bytes && at > f->size) { int e = resize(fd, at); if (e) return e; }
    ++f->changes;
    for (uint32_t i = 0, n; i < bytes; i += n) {
        Block *b;
        int e = block_at(f, at + i, &b);
        if (e) return e;
        if (f->error) return reported(f);           // the file's own block was written to make room
        uint32_t in = (at + i) & (BLOCK - 1);
        n = BLOCK - in < bytes - i ? BLOCK - in : bytes - i;
        memcpy(memory[b - blocks] + in, (const uint8_t *)from + i, n);
        if (b->from >= b->to) { b->from = in; b->to = in + n; }
        else { if (in < b->from) b->from = in; if (in + n > b->to) b->to = in + n; }
        if (at + i + n > f->size) f->size = at + i + n;
    }
    return (int32_t)bytes;
}
int32_t file_read(int fd, void *to, uint32_t bytes) {
    Open *o = of(fd);
    int32_t n = file_read_at(fd, o ? o->at : 0, to, bytes);
    if (n > 0 && !o->file->random) o->at += (uint32_t)n;
    return n;
}
int32_t file_write(int fd, const void *from, uint32_t bytes) {
    Open *o = of(fd);
    if (o && o->flags & FO_APPEND) o->at = o->file->size;
    int32_t n = file_write_at(fd, o ? o->at : 0, from, bytes);
    if (n > 0) o->at += (uint32_t)n;
    return n;
}
int file_seek(int fd, uint32_t at) { Open *o = of(fd); if (!o) return -E_BAD_FD; if (at > LARGEST) return -E_LARGE; o->at = at; return 0; }
uint32_t file_position(int fd) { Open *o = of(fd); return o ? o->at : 0; }
const char *file_path(int fd) { Open *o = of(fd); return o ? o->file->path : NULL; }
uint32_t file_changes(int fd) { Open *o = of(fd); return o ? o->file->changes : 0; }
uint32_t file_size(int fd) { Open *o = of(fd); return o ? o->file->size : 0; }

static int shorten(File *f, uint32_t size) {        // the firmware cannot, except to nothing: the front is copied to a second file
    char second[PATH_BYTES];
    int e;
    if (!size) return plat_create(f->path);
    if (strlen(f->path) + 5 > sizeof second) return E_NAME;
    strcpy(second, f->path);
    strcat(second, ".cut");
    if ((e = plat_create(second))) return e;
    for (uint32_t at = 0, n; !e && at < size; at += n) {
        n = size - at < BLOCK ? size - at : BLOCK;
        ++file_reads; ++file_writes;
        int32_t got = plat_read_at(f->path, at, memory[0], n);
        e = got < 0 ? -got : got != (int32_t)n ? E_IO : plat_write_at(second, at, memory[0], n);
    }
    if (!e) e = plat_remove(f->path);
    if (e) { plat_remove(second); return e; }
    return plat_rename(second, f->path);
}
static int resize(int fd, uint32_t size) {
    Open *o = of(fd);
    if (!o || !file_can(fd, true)) return -E_BAD_FD;
    File *f = o->file;
    int e;
    if (f->random) return 0;
    if (size > LARGEST) return -E_LARGE;
    if (size == f->size) return 0;
    ++f->changes;
    if ((e = flush_file(f))) return reported(f);
    if (size > f->size) {
        static const uint8_t zero;
        if ((e = put(f, size - 1, &zero, 1))) { f->size = f->on_card; forget(f); return -e; }
    } else {
        flush(blocks);                              // its memory carries the copy
        blocks[0].file = NULL;
        if ((e = shorten(f, size))) return -e;
        f->on_card = size;
    }
    f->size = size;
    forget(f);
    return 0;
}
int file_resize(int fd, uint32_t size) {
    int e = resize(fd, size);
    Open *o = of(fd);
    if (!e && o->at > size) o->at = size;
    return e;
}
int file_sync(int fd) {
    Open *o = of(fd);
    if (!o) return -E_BAD_FD;
    flush_file(o->file);
    return reported(o->file);
}
int file_close(int fd) {
    Open *o = of(fd);
    if (!o) return -E_BAD_FD;
    File *f = o->file;
    int e = file_can(fd, true) && !f->doomed ? file_sync(fd) : 0;
    if (f->users == 1) {
        if (!f->doomed) flush_file(f);
        forget(f);
        if (f->doomed) plat_remove(f->path);
    }
    --f->users;
    o->file = NULL;
    return e;
}
void files_end(void) {
    for (File *f = files; f < files + FILES; ++f) if (f->users) {
        if (f->doomed) { plat_remove(f->path); continue; }
        flush_file(f);
        if (!f->error) continue;
        char line[PATH_BYTES + 100];
        plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "java: %s could not be written: %s\n", f->path, file_error(f->error)));
        f->error = 0;
    }
}

// ---- files that are not open ----

int file_info(const char *path, PathKind *kind, uint32_t *size) {
    char full[PATH_BYTES];
    int e = file_full_path(path, full);
    *kind = PATH_NONE; *size = 0;
    if (e) return e;
    File *f = known(full);
    if (f || is_random(full)) { *kind = PATH_FILE; *size = f ? f->size : 0; return 0; }
    return -plat_path(full, kind, size);
}
int file_remove(const char *path) {
    char full[PATH_BYTES];
    PathKind kind;
    uint32_t size;
    int e = file_full_path(path, full);
    if (e) return e;
    File *f = known(full);
    if (f) {                                        // its users go on under a hidden name in the working folder
        char hidden[PATH_BYTES], name[sizeof HIDDEN + 12];
        if (f->random) return -E_REFUSED;
        snprintf(name, sizeof name, HIDDEN "%u", (unsigned)(f - files));
        if ((e = file_full_path(name, hidden))) return e;
        plat_remove(hidden);                        // one that a stopped program left
        if ((e = plat_rename(f->path, hidden))) return -e;
        strcpy(f->path, hidden);
        f->doomed = true;
        ++f->changes;
        return 0;
    }
    if ((e = plat_path(full, &kind, &size))) return -e;
    if (kind == PATH_NONE) return -E_MISSING;
    if (kind == PATH_FILE) return -plat_remove(full);
    char name[PATH_BYTES];
    if (plat_entry(full, 0, name, sizeof name) == 1) return -E_NOT_EMPTY;
    return -plat_remove_folder(full);
}
static bool lies_in(const char *path, const char *top) {      // or is it itself
    while (*top && lower(*path) == lower(*top)) ++path, ++top;
    return !*top && (!*path || *path == '/');
}
static int move(const char *a, const char *b) {     // open files keep their users, also those in a folder
    int e = 0;
    for (File *f = files; f < files + FILES; ++f) if (f->users && !f->doomed && lies_in(f->path, a) && strlen(f->path) - strlen(a) + strlen(b) >= PATH_BYTES) return -E_NAME;
    if ((e = plat_rename(a, b))) return -e;
    for (File *f = files; f < files + FILES; ++f) if (f->users && !f->doomed && lies_in(f->path, a)) {
        char rest[PATH_BYTES];
        strcpy(rest, f->path + strlen(a));
        snprintf(f->path, sizeof f->path, "%s%s", b, rest);
        ++f->changes;
    }
    return 0;
}
int file_rename(const char *from, const char *to) {
    char a[PATH_BYTES], b[PATH_BYTES];
    PathKind ka, kb;
    uint32_t size;
    int e;
    if ((e = file_full_path(from, a)) || (e = file_full_path(to, b))) return e;
    if ((e = plat_path(a, &ka, &size)) || (e = plat_path(b, &kb, &size))) return -e;
    if (ka == PATH_NONE) return -E_MISSING;
    if (kb != PATH_NONE && !same_name(a, b)) {
        if (ka != kb) return -(kb == PATH_FOLDER ? E_FOLDER : E_NOT_FOLDER);
        if ((e = file_remove(b))) return e;
    }
    if (!strcmp(a, b)) return 0;
    if (kb == PATH_NONE || !same_name(a, b)) return move(a, b);
    char other[PATH_BYTES];                         // only the case changes: for the card the new name is taken
    if ((uint32_t)snprintf(other, sizeof other, "%s.cut", a) >= sizeof other) return -E_NAME;
    return (e = move(a, other)) ? e : move(other, b);
}
int file_make_folder(const char *path) {
    char full[PATH_BYTES];
    PathKind kind;
    uint32_t size;
    int e = file_full_path(path, full);
    if (e) return e;
    if ((e = plat_path(full, &kind, &size))) return -e;
    if (kind != PATH_NONE) return -E_EXISTS;
    char parent[PATH_BYTES];                        // the card would make that one too
    strcpy(parent, full);
    parent[strrchr(parent, '/') == parent ? 1 : strrchr(parent, '/') - parent] = 0;
    if ((e = plat_path(parent, &kind, &size))) return -e;
    return kind == PATH_NONE ? -E_MISSING : kind == PATH_FILE ? -E_NOT_FOLDER : -plat_make_folder(full);
}
int32_t file_entry(const char *path, uint32_t index, char *name, uint32_t size) {
    char full[PATH_BYTES];
    int e = file_full_path(path, full);
    if (e) return e;
    bool hidden = false;                            // deleted files that are still open do not count
    for (File *f = files; f < files + FILES; ++f) hidden |= f->users && f->doomed;
    if (!hidden) return plat_entry(full, index, name, size);
    for (uint32_t i = 0;; ++i) {
        int32_t n = plat_entry(full, i, name, size);
        if (n != 1 || (strncmp(name, HIDDEN, sizeof HIDDEN - 1) && !index--)) return n;
    }
}
