// java.nio.file and file channels: the library's Linux classes, over files.h.
// Done: opening, reading, writing, folders, stat, rename, delete, copy, read-only maps (as copies), locks (nobody else is there).
// Refused with error 95: links, owners, permissions, extended attributes, lists of mounts, watching folders, pipes, writable maps.
// Nothing: setting dates, reading ahead, signals to threads.
#include "native.h"
#include "files.h"
#include "file_natives.h"
#include <stdio.h>

// ---- UnixException, which has no constructor for throw.c ----

static Ref unix_thrower;
static NativeResult unix_steps(NativeCall *c) {
    Ref cls;
    if (c->raw[0]) return throw_object(c->thread, c->keep[0]);
    if (class_load(sym("sun/nio/fs/UnixException"), 0, &cls)) vm_fatal("the class library has no sun/nio/fs/UnixException");
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    if (!(c->keep[0] = heap_object(cls))) return throw_memory(c->thread);
    c->raw[0] = 1;
    uint32_t args[2] = {c->keep[0], c->args[0]};
    frame_push(c->thread, method_declared(cls, sym("<init>"), sym("(I)V")), args);
    return NAT_CALL;
}
static NativeResult throw_unix(NativeCall *c, int error) {      // minus the error
    uint32_t number = (uint32_t)-error;
    frame_push(c->thread, unix_thrower, &number);
    return NAT_THROW;
}
static NativeResult unix_result(NativeCall *c, int32_t n) { return n < 0 ? throw_unix(c, n) : return_int(c, (uint32_t)n); }
static NativeResult refuse(NativeCall *c) { return throw_unix(c, -E_REFUSED); }
static NativeResult zero(NativeCall *c) { return return_long(c, 0); }

// ---- texts ----

static void text_at(uint32_t at, char *to, uint32_t size) {     // a zero-ended text in the VM's memory
    uint32_t n = 0;
    while (n < size - 1 && (to[n] = (char)mem_r8(at + n))) ++n;
    to[n] = 0;
}
static NativeResult return_bytes(NativeCall *c, const char *text) {
    uint32_t n = (uint32_t)strlen(text);
    Ref a = heap_array(class_find(sym("[B"), 0), n);
    if (!a) return throw_memory(c->thread);
    mem_write(a + 12, text, n);
    return return_int(c, a);
}
static NativeResult current_folder(NativeCall *c) { char full[PATH_BYTES]; int e = file_full_path(".", full); return e ? throw_unix(c, e) : return_bytes(c, full); }
static NativeResult error_text(NativeCall *c) { return return_bytes(c, file_error((int)c->args[0])); }

// ---- sun.nio.fs.UnixNativeDispatcher: a path is the address of its text, in two words ----

enum { LONGEST = 1000 };
static int info(const char *path, PathKind *kind, uint32_t *size) { int e = file_info(path, kind, size); return e ? e : *kind == PATH_NONE ? -E_MISSING : 0; }
static void put_long(Ref o, const char *name, uint64_t v) {
    uint32_t at = o + field_offset(object_class(o), name, "J");
    mem_w32(at, (uint32_t)v);
    mem_w32(at + 4, (uint32_t)(v >> 32));
}
static uint64_t identity(const char *path) {                    // the card gives files no numbers: one from the path, in which case does not count
    char full[PATH_BYTES];
    if (file_full_path(path, full)) return 0;
    uint64_t h = 14695981039346656037u;
    for (const char *p = full; *p; ++p) h = (h ^ (uint8_t)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p)) * 1099511628211u;
    return h >> 1;
}
static void fill_attributes(Ref o, const char *path, PathKind kind, uint32_t size) {
    mem_w32(o + field_offset(object_class(o), "st_mode", "I"), kind == PATH_FOLDER ? 040777 : 0100777);      // no permissions: everything is allowed
    mem_w32(o + field_offset(object_class(o), "st_nlink", "I"), 1);
    put_long(o, "st_ino", identity(path));
    put_long(o, "st_dev", 1);
    put_long(o, "st_size", size);
    put_long(o, "st_atime_sec", FILE_DATE);
    put_long(o, "st_mtime_sec", FILE_DATE);
    put_long(o, "st_ctime_sec", FILE_DATE);
}
static NativeResult stat_path(NativeCall *c) {
    char path[LONGEST];
    PathKind kind;
    uint32_t size;
    text_at(c->args[0], path, sizeof path);
    int e = info(path, &kind, &size);
    if (e) return throw_unix(c, e);
    fill_attributes(c->args[2], path, kind, size);
    return NAT_DONE;
}
static NativeResult stat_file(NativeCall *c) {
    int fd = (int)c->args[0];
    if (!file_is_open(fd)) return throw_unix(c, -E_BAD_FD);
    fill_attributes(c->args[1], file_path(fd), PATH_FILE, file_size(fd));
    return NAT_DONE;
}
static NativeResult only_if_there(NativeCall *c) {              // access, utimes
    char path[LONGEST];
    PathKind kind;
    uint32_t size;
    text_at(c->args[0], path, sizeof path);
    int e = info(path, &kind, &size);
    return e ? throw_unix(c, e) : NAT_DONE;
}
static NativeResult open_path(NativeCall *c) {
    char path[LONGEST];
    text_at(c->args[0], path, sizeof path);
    int fd = file_open(path, c->args[2]);
    return fd == -E_MANY && collect_and_wait(c) ? NAT_WAIT : unix_result(c, fd);
}
static NativeResult close_number(NativeCall *c) { return unix_result(c, file_close((int)c->args[0])); }
static NativeResult read_number(NativeCall *c) { return unix_result(c, file_to_vm((int)c->args[0], -1, c->args[1], c->args[3])); }
static NativeResult write_number(NativeCall *c) { return unix_result(c, file_from_vm((int)c->args[0], -1, c->args[1], c->args[3])); }
static NativeResult unlink_path(NativeCall *c) { char path[LONGEST]; text_at(c->args[0], path, sizeof path); return unix_result(c, file_remove(path)); }
static NativeResult mkdir_path(NativeCall *c) { char path[LONGEST]; text_at(c->args[0], path, sizeof path); return unix_result(c, file_make_folder(path)); }
static NativeResult rename_paths(NativeCall *c) {
    char from[LONGEST], to[LONGEST];
    text_at(c->args[0], from, sizeof from);
    text_at(c->args[2], to, sizeof to);
    return unix_result(c, file_rename(from, to));
}
static NativeResult real_path(NativeCall *c) {
    char path[LONGEST], full[PATH_BYTES];
    PathKind kind;
    uint32_t size;
    text_at(c->args[0], path, sizeof path);
    int e = info(path, &kind, &size);
    if (!e) e = file_full_path(path, full);
    return e ? throw_unix(c, e) : return_bytes(c, full);
}
static NativeResult unknown_name(NativeCall *c) { return return_int(c, 0xffffffff); }

// An open folder is its list of names, made at once: programs delete files while they walk through it. The first word is the next name's place.
static NativeResult open_folder(NativeCall *c) {
    char path[LONGEST];
    PathKind kind;
    uint32_t size, count;
    text_at(c->args[0], path, sizeof path);
    int e = info(path, &kind, &size);
    if (!e && kind != PATH_FOLDER) e = -E_NOT_FOLDER;
    if (e) return throw_unix(c, e);
    Ref names;
    if ((e = folder_names(path, &names, &count))) return throw_unix(c, e);
    if (!names) return throw_memory(c->thread);
    return return_long(c, names);
}
static NativeResult next_name(NativeCall *c) {
    char name[PATH_BYTES];
    Ref names = c->args[0];
    uint32_t at = mem_r32(names);
    text_at(names + at, name, sizeof name);
    if (!*name) return return_int(c, 0);
    mem_w32(names, at + (uint32_t)strlen(name) + 1);
    return return_bytes(c, name);
}
static NativeResult close_folder(NativeCall *c) { native_free(c->args[0]); return NAT_DONE; }

static int64_t copy_file(int to, int from, uint32_t at, uint32_t bytes) {       // from its place `at` to the other's position
    uint8_t part[512];
    uint32_t i = 0;
    while (i < bytes) {
        int32_t n = file_read_at(from, at + i, part, bytes - i < sizeof part ? bytes - i : sizeof part);
        if (n > 0) n = file_write(to, part, (uint32_t)n);
        if (n < 0) return n;
        if (!n) break;
        i += (uint32_t)n;
    }
    return i;
}
static NativeResult copy_all(NativeCall *c) {                   // UnixCopyFile.transfer(to, from, address of a cancel flag)
    int64_t n = copy_file((int)c->args[0], (int)c->args[1], 0, INT32_MAX);
    return n < 0 ? throw_unix(c, (int)n) : NAT_DONE;
}
static NativeResult event_size(NativeCall *c) { return return_int(c, 16); }
static NativeResult event_places(NativeCall *c) {
    Ref a = heap_array(class_find(sym("[I"), 0), 5);
    if (!a) return throw_memory(c->thread);
    for (uint32_t i = 0; i < 5; ++i) mem_w32(a + 12 + 4 * i, 4 * i);
    return return_int(c, a);
}

// ---- sun.nio.ch: the FileDescriptor in args[0], addresses and positions in two words ----

enum { AT_END = -1 };
static int number(Ref d) { return d ? (int)mem_r32(d + field_offset(object_class(d), "fd", "I")) : -1; }
static NativeResult get_number(NativeCall *c) { return return_int(c, (uint32_t)number(c->args[0])); }
static NativeResult set_number(NativeCall *c) { Ref d = c->args[0]; mem_w32(d + field_offset(object_class(d), "fd", "I"), c->args[1]); return NAT_DONE; }
static NativeResult got(NativeCall *c, int32_t n, uint32_t wanted) { return n < 0 ? throw_io(c, n) : return_long(c, (uint64_t)(int64_t)(n || !wanted ? n : AT_END)); }
static NativeResult put(NativeCall *c, int32_t n) { return n < 0 ? throw_io(c, n) : return_long(c, (uint64_t)n); }
static int32_t from_file(int fd, int64_t at, Ref to, uint32_t bytes) {
    char part[512];
    if (fd) return file_to_vm(fd, at, to, bytes);
    int32_t n = plat_in(part, bytes < sizeof part ? bytes : sizeof part);
    if (n > 0) mem_write(to, part, (uint32_t)n);
    return n;
}
static NativeResult channel_read(NativeCall *c) {
    int fd = number(c->args[0]);
    int32_t n = from_file(fd, -1, c->args[1], c->args[3]);
    return n < 0 && !fd ? wait_for_typing(c) : got(c, n, c->args[3]);
}
static NativeResult channel_write(NativeCall *c) { return put(c, file_from_vm(number(c->args[0]), -1, c->args[1], c->args[3])); }
static bool place(NativeCall *c, uint32_t i, int64_t *at) { *at = (int64_t)arg64(c->args + i); return *at >= 0 && *at <= INT32_MAX; }
static NativeResult channel_read_at(NativeCall *c) { int64_t at; return !place(c, 4, &at) ? got(c, 0, c->args[3]) : got(c, file_to_vm(number(c->args[0]), at, c->args[1], c->args[3]), c->args[3]); }
static NativeResult channel_write_at(NativeCall *c) { int64_t at; return !place(c, 4, &at) ? throw_io(c, -E_LARGE) : put(c, file_from_vm(number(c->args[0]), at, c->args[1], c->args[3])); }
static NativeResult several(NativeCall *c, bool write) {        // pairs of an address and a length
    int fd = number(c->args[0]);
    uint32_t wanted = 0, done = 0;
    for (uint32_t i = 0; i < c->args[3]; ++i) {
        Ref at = mem_r32(c->args[1] + 8 * i);
        uint32_t bytes = mem_r32(c->args[1] + 8 * i + 4);
        wanted += bytes;
        int32_t n = write ? file_from_vm(fd, -1, at, bytes) : from_file(fd, -1, at, bytes);
        if (n < 0 && !done) return fd ? throw_io(c, n) : wait_for_typing(c);
        if (n < 0) break;
        done += (uint32_t)n;
        if ((uint32_t)n < bytes) break;
    }
    return write ? put(c, (int32_t)done) : got(c, (int32_t)done, wanted);
}
static NativeResult channel_scatter(NativeCall *c) { return several(c, false); }
static NativeResult channel_gather(NativeCall *c) { return several(c, true); }
static NativeResult channel_force(NativeCall *c) { int fd = number(c->args[0]); return put(c, fd < 3 ? 0 : file_sync(fd)); }
static NativeResult channel_seek(NativeCall *c) {               // a negative place asks where it is
    int fd = number(c->args[0]);
    int64_t at = (int64_t)arg64(c->args + 1);
    if (!file_is_open(fd)) return throw_io(c, -E_BAD_FD);
    int e = at < 0 ? 0 : at > INT32_MAX ? -E_LARGE : file_seek(fd, (uint32_t)at);
    return e ? throw_io(c, e) : return_long(c, file_position(fd));
}
static NativeResult channel_cut(NativeCall *c) { int64_t size; return !place(c, 1, &size) ? throw_io(c, -E_LARGE) : put(c, file_resize(number(c->args[0]), (uint32_t)size)); }
static NativeResult channel_size(NativeCall *c) { int fd = number(c->args[0]); return file_is_open(fd) ? return_long(c, file_size(fd)) : throw_io(c, -E_BAD_FD); }
static NativeResult channel_close(NativeCall *c) {
    int fd = number(c->args[0]);
    if (fd < 3) return NAT_DONE;
    mem_w32(c->args[0] + field_offset(object_class(c->args[0]), "fd", "I"), 0xffffffff);
    return put(c, file_close(fd));
}
static NativeResult close_int(NativeCall *c) { return put(c, (int)c->args[0] < 3 ? 0 : file_close((int)c->args[0])); }
static NativeResult page_bytes(NativeCall *c) { return return_long(c, PAGE); }
static NativeResult map(NativeCall *c) {                        // (this, kind, place, size)
    enum { WRITABLE = 1 };
    int fd = number(mem_r32(c->args[0] + field_offset(object_class(c->args[0]), "fd", "Ljava/io/FileDescriptor;")));
    int64_t at, size;
    if (c->args[1] == WRITABLE) return vm_throw(c->thread, "java/io/IOException", "This computer cannot map a file for writing");
    if (!place(c, 2, &at) || !place(c, 4, &size)) return throw_io(c, -E_LARGE);
    Ref to = native_alloc((uint32_t)size);
    if (!to) return vm_throw(c->thread, "java/lang/OutOfMemoryError", "Map failed");
    int32_t n = file_to_vm(fd, at, to, (uint32_t)size);
    if (n < 0) { native_free(to); return throw_io(c, n); }
    for (uint32_t i = (uint32_t)n; i < (uint32_t)size; ++i) mem_w8(to + i, 0);
    return return_long(c, to);
}
static NativeResult unmap(NativeCall *c) { native_free(c->args[0]); return return_int(c, 0); }
static NativeResult transfer(NativeCall *c) {                   // (this, from, place, count, to)
    int64_t at, n = (int64_t)arg64(c->args + 4);
    int to = number(c->args[6]);
    if (!place(c, 2, &at)) return return_long(c, 0);
    if (!file_is_open(to)) return return_long(c, (uint64_t)-4);                 // the library copies itself
    n = copy_file(to, number(c->args[1]), (uint32_t)at, n > INT32_MAX ? INT32_MAX : (uint32_t)n);
    return n < 0 ? throw_io(c, (int)n) : return_long(c, (uint64_t)n);
}
static NativeResult file_key(NativeCall *c) {
    int fd = number(c->args[1]);
    if (!file_is_open(fd)) return throw_io(c, -E_BAD_FD);
    put_long(c->args[0], "st_dev", 1);
    put_long(c->args[0], "st_ino", identity(file_path(fd)));
    return NAT_DONE;
}
static NativeResult most_parts(NativeCall *c) { return return_int(c, 16); }
static NativeResult most_files(NativeCall *c) { return return_int(c, 35); }
static NativeResult random_bytes(NativeCall *c) {
    uint8_t part[64];
    uint32_t bytes = array_length(c->args[0]);
    for (uint32_t i = 0, n; i < bytes; i += n) { n = bytes - i < sizeof part ? bytes - i : sizeof part; plat_random(part, n); mem_write(c->args[0] + 12 + i, part, n); }
    return return_int(c, 1);
}
static NativeResult no_pipe(NativeCall *c) { return throw_io(c, -E_REFUSED); }
static NativeResult yes(NativeCall *c) { return return_int(c, 1); }
static NativeResult copy_swapped(NativeCall *c) {               // numbers whose bytes are the other way round; the two may be the same
    Ref from = c->args[0] + c->args[1], to = c->args[3] + c->args[4];
    uint32_t bytes = c->args[6], size = c->args[8];
    uint8_t in[8], out[8];
    for (uint32_t i = 0; i < bytes; i += size) {
        uint32_t k = from < to && from + bytes > to ? bytes - size - i : i;
        mem_read(from + k, in, size);
        for (uint32_t j = 0; j < size; ++j) out[j] = in[size - 1 - j];
        mem_write(to + k, out, size);
    }
    return NAT_DONE;
}

#define D "sun/nio/fs/UnixNativeDispatcher"
#define L "sun/nio/fs/LinuxNativeDispatcher"
#define W "sun/nio/fs/LinuxWatchService"
#define F "sun/nio/ch/FileDispatcherImpl"
#define N "sun/nio/ch/FileChannelImpl"
#define I "sun/nio/ch/IOUtil"
#define M "java/nio/MappedByteBuffer"
static const NativeEntry table[] = {
    {D, "init", NULL, zero}, {D, "getcwd", NULL, current_folder}, {D, "strerror", NULL, error_text}, {D, "open0", NULL, open_path}, {D, "close", NULL, close_number}, {D, "read", NULL, read_number}, {D, "write", NULL, write_number},
    {D, "unlink0", NULL, unlink_path}, {D, "rmdir0", NULL, unlink_path}, {D, "mkdir0", NULL, mkdir_path}, {D, "rename0", NULL, rename_paths}, {D, "realpath0", NULL, real_path},
    {D, "stat0", NULL, stat_path}, {D, "lstat0", NULL, stat_path}, {D, "fstat", NULL, stat_file}, {D, "access0", NULL, only_if_there}, {D, "utimes0", NULL, only_if_there}, {D, "futimes", NULL, native_nothing},
    {D, "opendir0", NULL, open_folder}, {D, "readdir", NULL, next_name}, {D, "closedir", NULL, close_folder}, {D, "getpwnam0", NULL, unknown_name}, {D, "getgrnam0", NULL, unknown_name},
    {D, "dup", NULL, refuse}, {D, "openat0", NULL, refuse}, {D, "fopen0", NULL, refuse}, {D, "fclose", NULL, refuse}, {D, "rewind", NULL, refuse}, {D, "link0", NULL, refuse}, {D, "unlinkat0", NULL, refuse}, {D, "mknod0", NULL, refuse},
    {D, "renameat0", NULL, refuse}, {D, "readlink0", NULL, refuse}, {D, "symlink0", NULL, refuse}, {D, "fstatat0", NULL, refuse}, {D, "chown0", NULL, refuse}, {D, "lchown0", NULL, refuse}, {D, "fchown", NULL, refuse}, {D, "chmod0", NULL, refuse},
    {D, "fchmod", NULL, refuse}, {D, "fdopendir", NULL, refuse}, {D, "getpwuid", NULL, refuse}, {D, "getgrgid", NULL, refuse}, {D, "statvfs0", NULL, refuse}, {D, "pathconf0", NULL, refuse}, {D, "fpathconf", NULL, refuse},
    {L, "init", NULL, native_nothing}, {L, "setmntent0", NULL, refuse}, {L, "getmntent0", NULL, refuse}, {L, "endmntent", NULL, refuse}, {L, "getlinelen", NULL, refuse}, {L, "fgetxattr0", NULL, refuse}, {L, "fsetxattr0", NULL, refuse},
    {L, "fremovexattr0", NULL, refuse}, {L, "flistxattr", NULL, refuse}, {"sun/nio/fs/UnixCopyFile", "transfer", NULL, copy_all},
    {W, "eventSize", NULL, event_size}, {W, "eventOffsets", NULL, event_places}, {W, "inotifyInit", NULL, refuse}, {W, "inotifyAddWatch", NULL, refuse}, {W, "inotifyRmWatch", NULL, refuse}, {W, "configureBlocking", NULL, refuse},
    {W, "socketpair", NULL, refuse}, {W, "poll", NULL, refuse},
    {"sun/nio/fs/GnomeFileTypeDetector", "initializeGio", NULL, zero}, {"sun/nio/fs/GnomeFileTypeDetector", "initializeGnomeVfs", NULL, zero}, {"sun/nio/fs/MagicFileTypeDetector", "initialize0", NULL, zero},
    {F, "init", NULL, native_nothing}, {F, "read0", NULL, channel_read}, {F, "pread0", NULL, channel_read_at}, {F, "readv0", NULL, channel_scatter}, {F, "write0", NULL, channel_write}, {F, "pwrite0", NULL, channel_write_at}, {F, "writev0", NULL, channel_gather},
    {F, "force0", NULL, channel_force}, {F, "seek0", NULL, channel_seek}, {F, "truncate0", NULL, channel_cut}, {F, "size0", NULL, channel_size}, {F, "lock0", NULL, zero}, {F, "release0", NULL, native_nothing},
    {F, "close0", NULL, channel_close}, {F, "preClose0", NULL, native_nothing}, {F, "closeIntFD", NULL, close_int},
    {N, "initIDs", NULL, page_bytes}, {N, "map0", NULL, map}, {N, "unmap0", NULL, unmap}, {N, "transferTo0", NULL, transfer}, {"sun/nio/ch/FileKey", "init", NULL, file_key},
    {I, "iovMax", NULL, most_parts}, {I, "fdLimit", NULL, most_files}, {I, "fdVal", NULL, get_number}, {I, "setfdVal", NULL, set_number}, {I, "configureBlocking", NULL, native_nothing}, {I, "randomBytes", NULL, random_bytes},
    {I, "makePipe", NULL, no_pipe}, {I, "drain", NULL, no_pipe}, {"sun/nio/ch/NativeThread", "init", NULL, native_nothing}, {"sun/nio/ch/NativeThread", "current", NULL, zero}, {"sun/nio/ch/NativeThread", "signal", NULL, native_nothing},
    {M, "isLoaded0", NULL, yes}, {M, "load0", NULL, native_nothing}, {M, "force0", NULL, native_nothing}, {"java/nio/Bits", "copySwapMemory0", NULL, copy_swapped},
};
void native_nio_start(void) {
    native_table(table, sizeof table / sizeof *table);
    unix_thrower = helper_method("throwUnix", "(I)V", unix_steps, MF_HIDDEN);
}
