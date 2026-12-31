// java.io: the console, files and folders.
#include "native.h"
#include "files.h"
#include "file_natives.h"
#include "plat.h"
#include "start.h"
#include <stdio.h>

static Ref descriptor_object(NativeCall *c) {
    Ref o = c->args[0];
    return mem_r32(o + field_offset(object_class(o), "fd", "Ljava/io/FileDescriptor;"));
}
static int number_of(Ref d) { return d ? (int)mem_r32(d + field_offset(object_class(d), "fd", "I")) : -1; }
static int descriptor(NativeCall *c) { return number_of(descriptor_object(c)); }
static NativeResult closed(NativeCall *c) { return vm_throw(c->thread, "java/io/IOException", "Stream Closed"); }
NativeResult throw_io(NativeCall *c, int error) { return vm_throw(c->thread, "java/io/IOException", file_error(-error)); }
static NativeResult done_or_throw(NativeCall *c, int error) { return error < 0 ? throw_io(c, error) : NAT_DONE; }

// ---- reading and writing: (byte[], from, count) in args[1] to [3] ----

static bool in_range(NativeCall *c) { Ref a = c->args[1]; return a && (int32_t)c->args[2] >= 0 && (int32_t)c->args[3] >= 0 && c->args[2] + c->args[3] <= array_length(a); }
static NativeResult bad(NativeCall *c) { return vm_throw(c->thread, c->args[1] ? "java/lang/IndexOutOfBoundsException" : "java/lang/NullPointerException", NULL); }
int32_t file_to_vm(int fd, int64_t at, Ref to, uint32_t bytes) {       // at: -1 for the file's own position
    uint32_t i = 0;
    while (i < bytes) {
        uint32_t n = PAGE - ((to + i) & (PAGE - 1));
        if (n > bytes - i) n = bytes - i;
        void *p = mem_host(to + i, true);           // file_read never touches the VM's memory
        int32_t got = at < 0 ? file_read(fd, p, n) : file_read_at(fd, (uint32_t)at + i, p, n);
        if (got < 0 && !i) return got;
        if (got <= 0) break;
        i += (uint32_t)got;
        if ((uint32_t)got < n) break;
    }
    return (int32_t)i;
}
int32_t file_from_vm(int fd, int64_t at, Ref from, uint32_t bytes) {
    uint32_t i = 0;
    while (i < bytes) {
        uint32_t n = PAGE - ((from + i) & (PAGE - 1));
        if (n > bytes - i) n = bytes - i;
        const void *p = mem_host(from + i, false);
        int32_t done = 0;
        if (fd == 1 || fd == 2) plat_out(fd, p, n);
        else if ((done = at < 0 ? file_write(fd, p, n) : file_write_at(fd, (uint32_t)at + i, p, n)) < 0) return done;
        i += n;
    }
    return (int32_t)i;
}
static NativeResult write_bytes(NativeCall *c) {
    int fd = descriptor(c);
    if (!in_range(c)) return bad(c);
    if (fd != 1 && fd != 2 && !file_is_open(fd)) return closed(c);
    return done_or_throw(c, file_from_vm(fd, -1, c->args[1] + 12 + c->args[2], c->args[3]));
}
static NativeResult write_byte(NativeCall *c) {
    int fd = descriptor(c);
    char b = (char)c->args[1];
    if (fd == 1 || fd == 2) { plat_out(fd, &b, 1); return NAT_DONE; }
    return file_is_open(fd) ? done_or_throw(c, file_write(fd, &b, 1)) : closed(c);
}
bool collect_and_wait(NativeCall *c) {
    enum { TRIES = 150, EVERY = 50 };
    if (c->step >= TRIES) return false;
    if (c->step % EVERY == 0) gc_full(false);
    thread_wait_until(c->thread, T_SLEEPING, vm_deadline(20000000));      // meanwhile their finalizers run
    return true;
}
NativeResult wait_for_typing(NativeCall *c) { thread_wait_until(c->thread, T_SLEEPING, vm_deadline(20000000)); return NAT_WAIT; }       // the call is repeated then
static NativeResult read_bytes(NativeCall *c) {
    int fd = descriptor(c);
    if (!in_range(c)) return bad(c);
    if (!c->args[3]) return return_int(c, 0);
    int32_t n;
    if (fd == 0) {
        char part[512];
        n = plat_in(part, c->args[3] < sizeof part ? c->args[3] : sizeof part);
        if (n < 0) return wait_for_typing(c);
        if (n > 0) mem_write(c->args[1] + 12 + c->args[2], part, (uint32_t)n);
    } else if (!file_is_open(fd)) return closed(c);
    else if ((n = file_to_vm(fd, -1, c->args[1] + 12 + c->args[2], c->args[3])) < 0) return throw_io(c, n);
    return return_int(c, n > 0 ? (uint32_t)n : 0xffffffff);
}
static NativeResult read_byte(NativeCall *c) {
    int fd = descriptor(c);
    uint8_t b;
    if (fd != 0 && !file_is_open(fd)) return closed(c);
    int32_t n = fd == 0 ? plat_in(&b, 1) : file_read(fd, &b, 1);
    if (n < 0) return fd ? throw_io(c, n) : wait_for_typing(c);
    return return_int(c, n > 0 ? b : 0xffffffff);
}

// ---- the streams and RandomAccessFile ----

static NativeResult set_standard(NativeCall *c) { return return_long(c, c->args[0]); }
static NativeResult open_as(NativeCall *c, uint32_t flags) {
    char path[1000], text[1200];
    if (!c->args[1]) return vm_throw(c->thread, "java/lang/NullPointerException", NULL);
    string_utf8(c->args[1], path, sizeof path);
    int fd = file_open(path, flags);
    if (fd == -E_MANY && collect_and_wait(c)) return NAT_WAIT;
    if (fd < 0) { snprintf(text, sizeof text, "%s (%s)", path, file_error(-fd)); return vm_throw(c->thread, "java/io/FileNotFoundException", text); }
    Ref d = descriptor_object(c);
    mem_w32(d + field_offset(object_class(d), "fd", "I"), (uint32_t)fd);
    return NAT_DONE;
}
static NativeResult open_in(NativeCall *c) { return open_as(c, 0); }
static NativeResult open_out(NativeCall *c) { return open_as(c, FO_WRITE | FO_CREATE | (c->args[2] ? FO_APPEND : FO_EMPTY)); }
static NativeResult open_random(NativeCall *c) { return open_as(c, c->args[2] & 2 ? FO_READ_WRITE | FO_CREATE : 0); }        // RandomAccessFile.O_RDWR
static NativeResult close_file(NativeCall *c) {
    Ref d = descriptor_object(c);
    int fd = number_of(d);
    if (!d || fd < 3) return NAT_DONE;
    mem_w32(d + field_offset(object_class(d), "fd", "I"), 0xffffffff);
    return done_or_throw(c, file_close(fd));
}
static NativeResult available(NativeCall *c) {
    int fd = descriptor(c);
    if (fd == 0) return return_int(c, plat_in_ready());
    if (!file_is_open(fd)) return closed(c);
    uint32_t at = file_position(fd), size = file_size(fd);
    return return_int(c, at < size ? size - at : 0);
}
static NativeResult skip(NativeCall *c) {
    int fd = descriptor(c);
    int64_t n = (int64_t)arg64(c->args + 1), at = file_position(fd);
    if (!file_is_open(fd)) return fd == 0 ? vm_throw(c->thread, "java/io/IOException", "Illegal seek") : closed(c);
    if (at + n < 0 || at + n > INT32_MAX) return throw_io(c, -E_INVALID);
    file_seek(fd, (uint32_t)(at + n));
    return return_long(c, (uint64_t)n);
}
static NativeResult seek(NativeCall *c) {
    int fd = descriptor(c);
    int64_t at = (int64_t)arg64(c->args + 1);
    if (!file_is_open(fd)) return closed(c);
    if (at < 0) return vm_throw(c->thread, "java/io/IOException", "Negative seek offset");
    return at > INT32_MAX ? throw_io(c, -E_LARGE) : done_or_throw(c, file_seek(fd, (uint32_t)at));
}
static NativeResult tell(NativeCall *c) { int fd = descriptor(c); return file_is_open(fd) ? return_long(c, file_position(fd)) : closed(c); }
static NativeResult length(NativeCall *c) { int fd = descriptor(c); return file_is_open(fd) ? return_long(c, file_size(fd)) : closed(c); }
static NativeResult set_length(NativeCall *c) {
    int fd = descriptor(c);
    int64_t size = (int64_t)arg64(c->args + 1);
    if (!file_is_open(fd)) return closed(c);
    return size < 0 ? throw_io(c, -E_INVALID) : size > INT32_MAX ? throw_io(c, -E_LARGE) : done_or_throw(c, file_resize(fd, (uint32_t)size));
}
static NativeResult sync_file(NativeCall *c) {
    int fd = number_of(c->args[0]), e = fd < 3 ? 0 : file_sync(fd);
    return e ? vm_throw(c->thread, "java/io/SyncFailedException", "sync failed") : NAT_DONE;
}

// ---- java.io.UnixFileSystem: a File in args[1] ----

static void path_of(Ref file, char *to, uint32_t size) { string_utf8(mem_r32(file + field_offset(object_class(file), "path", "Ljava/lang/String;")), to, size); }
static bool there(NativeCall *c, PathKind *kind, uint32_t *size) {
    char path[1000];
    path_of(c->args[1], path, sizeof path);
    return !file_info(path, kind, size) && *kind != PATH_NONE;
}
static NativeResult attributes(NativeCall *c) { PathKind k; uint32_t n; return return_int(c, !there(c, &k, &n) ? 0 : k == PATH_FOLDER ? 1 | 4 : 1 | 2); }
static NativeResult exists(NativeCall *c) { PathKind k; uint32_t n; return return_int(c, there(c, &k, &n)); }         // there are no permissions
static NativeResult size_of(NativeCall *c) { PathKind k; uint32_t n; return return_long(c, there(c, &k, &n) ? n : 0); }
static NativeResult date_of(NativeCall *c) { PathKind k; uint32_t n; return return_long(c, there(c, &k, &n) ? FILE_DATE * 1000ull : 0); }
static NativeResult create_new(NativeCall *c) {
    char path[1000];
    string_utf8(c->args[1], path, sizeof path);
    int fd = file_open(path, FO_WRITE | FO_CREATE | FO_NEW);
    if (fd == -E_MANY && collect_and_wait(c)) return NAT_WAIT;
    if (fd == -E_EXISTS) return return_int(c, 0);
    if (fd < 0) return throw_io(c, fd);
    file_close(fd);
    return return_int(c, 1);
}
static NativeResult delete_path(NativeCall *c) { char path[1000]; path_of(c->args[1], path, sizeof path); return return_int(c, !file_remove(path)); }
static NativeResult make_folder(NativeCall *c) { char path[1000]; path_of(c->args[1], path, sizeof path); return return_int(c, !file_make_folder(path)); }
static NativeResult rename_path(NativeCall *c) {
    char from[1000], to[1000];
    path_of(c->args[1], from, sizeof from);
    path_of(c->args[2], to, sizeof to);
    return return_int(c, !file_rename(from, to));
}
int folder_names(const char *path, Ref *to, uint32_t *count) {
    char name[PATH_BYTES];
    uint32_t used = 4, room = 4096;
    int32_t more = 0;
    Ref names = native_alloc(room);
    *count = 0;
    while (names && (more = file_entry(path, *count, name, sizeof name)) == 1) {
        uint32_t n = (uint32_t)strlen(name) + 1;
        if (used + n >= room) {
            Ref larger = native_alloc(room *= 2);
            if (larger) mem_copy(larger, names, used);
            native_free(names);
            if (!(names = larger)) break;
        }
        mem_write(names + used, name, n);
        used += n;
        ++*count;
    }
    if (names) { mem_w32(names, 4); mem_w8(names + used, 0); }
    if (names && more < 0) { native_free(names); names = 0; }
    *to = names;
    return more < 0 ? more : 0;
}
static NativeResult list(NativeCall *c) {
    char path[1000], name[PATH_BYTES];
    PathKind k;
    uint32_t n, count;
    Ref names;
    path_of(c->args[1], path, sizeof path);
    if (file_info(path, &k, &n) || k != PATH_FOLDER || folder_names(path, &names, &count)) return return_int(c, 0);
    if (!names) return throw_memory(c->thread);
    c->keep[0] = heap_array(class_array_of(known[K_STRING]), count);
    for (uint32_t i = 0, at = 4; i < count && c->keep[0]; ++i) {
        for (n = 0; (name[n] = (char)mem_r8(names + at++)); ++n) {}
        Ref s = string_new(name);
        if (s) heap_store(c->keep[0], 12 + 4 * i, s); else c->keep[0] = 0;
    }
    native_free(names);
    return c->keep[0] ? return_int(c, c->keep[0]) : throw_memory(c->thread);
}
static NativeResult canonical(NativeCall *c) {
    char path[1000], full[PATH_BYTES];
    string_utf8(c->args[1], path, sizeof path);
    int e = file_full_path(path, full);
    if (e) return throw_io(c, e);
    Ref s = string_new(full);
    return s ? return_int(c, s) : throw_memory(c->thread);
}
static NativeResult no_error(NativeCall *c) { return return_int(c, 0); }
static NativeResult much_space(NativeCall *c) { return return_long(c, 1u << 30); }      // the firmware does not tell; none would stop programs that ask first
static NativeResult lock_preferences(NativeCall *c) {   // {a number for the lock, no error}: there are no other programs
    Ref a = heap_array(class_array_of(primitive_class['I']), 2);
    if (!a) return throw_memory(c->thread);
    mem_w32(a + 12, 1);
    return return_int(c, a);
}
static NativeResult none(NativeCall *c) { return return_int(c, 0); }

#define FILE_SYSTEM "java/io/UnixFileSystem"
static const NativeEntry table[] = {
    {"java/io/FileDescriptor", "set", NULL, set_standard}, {"java/io/FileDescriptor", "sync", NULL, sync_file}, {"java/io/Console", "istty", NULL, none},
    {"java/io/FileOutputStream", "open0", NULL, open_out}, {"java/io/FileOutputStream", "writeBytes", NULL, write_bytes}, {"java/io/FileOutputStream", "write", "(IZ)V", write_byte}, {"java/io/FileOutputStream", "close0", NULL, close_file},
    {"java/io/FileInputStream", "open0", NULL, open_in}, {"java/io/FileInputStream", "readBytes", NULL, read_bytes}, {"java/io/FileInputStream", "read0", NULL, read_byte}, {"java/io/FileInputStream", "available0", NULL, available},
    {"java/io/FileInputStream", "skip0", NULL, skip}, {"java/io/FileInputStream", "close0", NULL, close_file},
    {"java/io/RandomAccessFile", "open0", NULL, open_random}, {"java/io/RandomAccessFile", "readBytes", NULL, read_bytes}, {"java/io/RandomAccessFile", "read0", NULL, read_byte}, {"java/io/RandomAccessFile", "writeBytes", NULL, write_bytes},
    {"java/io/RandomAccessFile", "write0", NULL, write_byte}, {"java/io/RandomAccessFile", "getFilePointer", NULL, tell}, {"java/io/RandomAccessFile", "seek0", NULL, seek}, {"java/io/RandomAccessFile", "length", NULL, length},
    {"java/io/RandomAccessFile", "setLength", NULL, set_length}, {"java/io/RandomAccessFile", "close0", NULL, close_file},
    {FILE_SYSTEM, "getBooleanAttributes0", NULL, attributes}, {FILE_SYSTEM, "checkAccess", NULL, exists}, {FILE_SYSTEM, "getLength", NULL, size_of}, {FILE_SYSTEM, "getLastModifiedTime", NULL, date_of},
    {FILE_SYSTEM, "setLastModifiedTime", NULL, exists}, {FILE_SYSTEM, "setPermission", NULL, exists}, {FILE_SYSTEM, "setReadOnly", NULL, exists}, {FILE_SYSTEM, "getSpace", NULL, much_space},
    {"java/util/prefs/FileSystemPreferences", "chmod", NULL, no_error}, {"java/util/prefs/FileSystemPreferences", "lockFile0", NULL, lock_preferences}, {"java/util/prefs/FileSystemPreferences", "unlockFile0", NULL, no_error},
    {FILE_SYSTEM, "createFileExclusively", NULL, create_new}, {FILE_SYSTEM, "delete0", NULL, delete_path}, {FILE_SYSTEM, "list", NULL, list}, {FILE_SYSTEM, "createDirectory", NULL, make_folder},
    {FILE_SYSTEM, "rename0", NULL, rename_path}, {FILE_SYSTEM, "canonicalize0", NULL, canonical},
};
void native_io_start(void) { native_table(table, sizeof table / sizeof *table); }
