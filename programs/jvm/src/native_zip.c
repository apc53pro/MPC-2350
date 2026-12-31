// java.util.zip and java.util.jar.JarFile.
#include "native.h"
#include "file_natives.h"
#include "files.h"
#include "inflate.h"
#include "jar.h"
#include <stdio.h>

// ---- checksums ----

static NativeResult crc_byte(NativeCall *c) { return return_int(c, crc32_byte(c->args[0], (uint8_t)c->args[1])); }
static NativeResult crc_array(NativeCall *c) { return return_int(c, crc32_of(c->args[0], c->args[1] + 12 + c->args[2], c->args[3])); }
static NativeResult crc_memory(NativeCall *c) { return return_int(c, crc32_of(c->args[0], c->args[1] + c->args[3], c->args[4])); }
static NativeResult adler_byte(NativeCall *c) { return return_int(c, adler32_byte(c->args[0], (uint8_t)c->args[1])); }
static NativeResult adler_array(NativeCall *c) { return return_int(c, adler32_of(c->args[0], c->args[1] + 12 + c->args[2], c->args[3])); }
static NativeResult adler_memory(NativeCall *c) { return return_int(c, adler32_of(c->args[0], c->args[1] + c->args[3], c->args[4])); }

// ---- Inflater and Deflater: (this, state in two words, byte[], from, count) ----

static uint32_t int_field(Ref o, const char *name) { return mem_r32(o + field_offset(object_class(o), name, "I")); }
static void set_int(Ref o, const char *name, uint32_t v) { mem_w32(o + field_offset(object_class(o), name, "I"), v); }
static void set_flag(Ref o, const char *name, bool v) { mem_w8(o + field_offset(object_class(o), name, "Z"), v); }
static bool flag(Ref o, const char *name) { return mem_r8(o + field_offset(object_class(o), name, "Z")); }
static Ref buffer(Ref o) { return mem_r32(o + field_offset(object_class(o), "buf", "[B")); }

static NativeResult inflate_new(NativeCall *c) {        // (raw)
    Ref s = native_pages(INFLATE_BYTES);
    if (!s && collect_and_wait(c)) return NAT_WAIT;
    if (!s) return throw_memory(c->thread);
    inflate_start(s, !c->args[0]);
    return return_long(c, s);
}
static NativeResult inflate_bytes(NativeCall *c) {
    Ref me = c->args[0], state = c->args[1], from = buffer(me) + 12;
    uint32_t off = int_field(me, "off"), len = int_field(me, "len"), room = c->args[5];
    InflateResult r;
    do {
        uint8_t part[512];
        const uint8_t *in = part;
        uint32_t n = len < sizeof part ? len : sizeof part, left = n;
        mem_read(from + off, part, n);
        r = inflate_run(state, &in, &left, c->args[3] + 12 + c->args[4] + (c->args[5] - room), &room);
        off += n - left; len -= n - left;
    } while (r == INF_MORE_IN && len);
    set_int(me, "off", off);
    set_int(me, "len", len);
    if (r == INF_DONE) set_flag(me, "finished", true);
    if (r == INF_DICTIONARY) set_flag(me, "needDict", true);
    if (r == INF_BAD) return vm_throw(c->thread, "java/util/zip/DataFormatException", inflate_problem(state));
    return return_int(c, c->args[5] - room);
}
static NativeResult inflate_words(NativeCall *c) { inflate_dictionary(c->args[0], c->args[2] + 12 + c->args[3], c->args[4]); return NAT_DONE; }
static NativeResult inflate_sum(NativeCall *c) { return return_int(c, inflate_checksum(c->args[0])); }
static NativeResult inflate_again(NativeCall *c) { inflate_reset(c->args[0]); return NAT_DONE; }
static NativeResult give_back(NativeCall *c) { native_pages_free(c->args[0]); return NAT_DONE; }

static uint32_t level_of(uint32_t level) { return level > 9 ? 6 : level; }      // -1: the usual one
static NativeResult deflate_new(NativeCall *c) {        // (level, strategy, raw)
    Ref s = native_pages(DEFLATE_BYTES);
    if (!s && collect_and_wait(c)) return NAT_WAIT;
    if (!s) return throw_memory(c->thread);
    deflate_start(s, level_of(c->args[0]), !c->args[2]);
    return return_long(c, s);
}
static NativeResult deflate_bytes(NativeCall *c) {      // and a sixth argument: how much must come out
    Ref me = c->args[0], state = c->args[1], from = buffer(me) + 12 + int_field(me, "off"), start = from;
    uint32_t len = int_field(me, "len"), room = c->args[5];
    if (flag(me, "setParams")) { deflate_level(state, level_of(int_field(me, "level"))); set_flag(me, "setParams", false); }
    bool done = deflate_run(state, &from, &len, c->args[3] + 12 + c->args[4], &room, flag(me, "finish") ? DEF_FINISH : c->args[6]);
    set_int(me, "off", int_field(me, "off") + (from - start));
    set_int(me, "len", len);
    if (done) set_flag(me, "finished", true);
    return return_int(c, c->args[5] - room);
}
static NativeResult deflate_words(NativeCall *c) { deflate_dictionary(c->args[0], c->args[2] + 12 + c->args[3], c->args[4]); return NAT_DONE; }
static NativeResult deflate_sum(NativeCall *c) { return return_int(c, deflate_checksum(c->args[0])); }
static NativeResult deflate_again(NativeCall *c) { deflate_reset(c->args[0]); return NAT_DONE; }

// ---- ZipFile. Its number is the jar's plus 1. An entry's is its place in the directory, with the jar's number in the upper word ----

static NativeResult zip_open(NativeCall *c) {           // (name, mode, date, use a map): deleting it at the end is ZipFile's own work
    char name[1000], full[PATH_BYTES], text[1100];
    const char *problem = "error in opening zip file";
    PathKind kind;
    uint32_t size;
    string_utf8(c->args[0], name, sizeof name);
    int e = file_full_path(name, full);
    if (!e) e = file_info(full, &kind, &size);
    if (!e && kind == PATH_NONE) e = -E_MISSING;
    if (e) { snprintf(text, sizeof text, "%s (%s)", name, file_error(-e)); return vm_throw(c->thread, e == -E_MISSING ? "java/io/FileNotFoundException" : "java/util/zip/ZipException", text); }
    file_flush(full);
    int jar = kind == PATH_FOLDER ? -1 : jar_open(full, &problem);
    if (jar == -2 && collect_and_wait(c)) return NAT_WAIT;
    return jar < 0 ? vm_throw(c->thread, "java/util/zip/ZipException", problem) : return_long(c, (uint64_t)jar + 1);
}
static int jar_of(NativeCall *c) { return (int)c->args[0] - 1; }
static NativeResult zip_close(NativeCall *c) { jar_close(jar_of(c)); return NAT_DONE; }
static NativeResult zip_total(NativeCall *c) { return return_int(c, jar_count(jar_of(c))); }
static NativeResult entry_number(NativeCall *c, bool found, const JarEntry *e) { return return_long(c, found ? (uint64_t)c->args[0] << 32 | e->central : 0); }
static NativeResult zip_find(NativeCall *c) {           // (zip, name): a folder's name may lack its last /
    char name[1000];
    JarEntry e;
    uint32_t n = array_length(c->args[2]);
    if (n > sizeof name - 2) return return_long(c, 0);
    mem_read(c->args[2] + 12, name, n);
    name[n] = 0;
    bool found = jar_find(jar_of(c), name, &e);
    if (!found && n && name[n - 1] != '/') { strcpy(name + n, "/"); found = jar_find(jar_of(c), name, &e); }
    return entry_number(c, found, &e);
}
static NativeResult zip_next(NativeCall *c) { JarEntry e; bool found = jar_entry(jar_of(c), c->args[2], &e); return entry_number(c, found, &e); }
static NativeResult zip_read(NativeCall *c) {           // (zip, entry, place, byte[], from, count): as it is packed
    JarEntry e;
    int32_t n = jar_entry_at(jar_of(c), c->args[2], &e) ? jar_read(jar_of(c), &e, c->args[4], c->args[6] + 12 + c->args[7], c->args[8]) : -1;
    return n < 0 ? vm_throw(c->thread, "java/util/zip/ZipException", "error reading zip file") : return_int(c, (uint32_t)n);
}
static bool entry_of(NativeCall *c, JarEntry *e) { return jar_entry_at((int)c->args[1] - 1, c->args[0], e); }
static NativeResult entry_time(NativeCall *c) { JarEntry e; return return_long(c, entry_of(c, &e) ? e.time : 0); }
static NativeResult entry_crc(NativeCall *c) { JarEntry e; return return_long(c, entry_of(c, &e) ? e.crc : 0); }
static NativeResult entry_packed(NativeCall *c) { JarEntry e; return return_long(c, entry_of(c, &e) ? e.packed : 0); }
static NativeResult entry_size(NativeCall *c) { JarEntry e; return return_long(c, entry_of(c, &e) ? e.bytes : 0); }
static NativeResult entry_method(NativeCall *c) { JarEntry e; return return_int(c, entry_of(c, &e) ? e.method : 0); }
static NativeResult entry_flag(NativeCall *c) { JarEntry e; return return_int(c, entry_of(c, &e) ? e.flags : 0); }
static NativeResult jar_bytes(NativeCall *c, int jar, uint32_t at, uint32_t n) {
    Ref a = heap_array(class_find(sym("[B"), 0), n);
    if (!a) return throw_memory(c->thread);
    char part[256];
    for (uint32_t i = 0, k; i < n; i += k) {
        k = n - i < sizeof part ? n - i : sizeof part;
        if (!jar_text(jar, at + i, part, k)) return vm_throw(c->thread, "java/util/zip/ZipException", "error reading zip file");
        mem_write(a + 12 + i, part, k);
    }
    return return_int(c, a);
}
static NativeResult entry_bytes(NativeCall *c) {        // (entry, 0 name, 1 extra data, 2 comment)
    JarEntry e;
    if (!entry_of(c, &e)) return return_int(c, 0);
    uint32_t kind = c->args[2], at = e.central + 46 + (kind > 0 ? e.name_length : 0) + (kind > 1 ? e.extra_length : 0), n = kind == 0 ? e.name_length : kind == 1 ? e.extra_length : e.comment_length;
    return n || !kind ? jar_bytes(c, (int)c->args[1] - 1, at, n) : return_int(c, 0);
}
static NativeResult zip_comment(NativeCall *c) { uint32_t at, n = jar_comment(jar_of(c), &at); return n ? jar_bytes(c, jar_of(c), at, n) : return_int(c, 0); }
static NativeResult zip_starts(NativeCall *c) { char start[4] = ""; return return_int(c, jar_text(jar_of(c), 0, start, 4) && !memcmp(start, "PK\3\4", 4)); }
static NativeResult none(NativeCall *c) { return return_int(c, 0); }
static NativeResult zip_manifests(NativeCall *c) { JarEntry e; return return_int(c, jar_find(jar_of(c), "META-INF/MANIFEST.MF", &e)); }
static bool in_meta(int jar, const JarEntry *e, char *name, uint32_t size) {
    static const char want[] = "META-INF/";
    if (e->name_length < sizeof want || e->name_length >= size || !jar_text(jar, e->central + 46, name, e->name_length)) return false;
    name[e->name_length] = 0;
    for (uint32_t i = 0; want[i]; ++i) if ((name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]) != want[i]) return false;
    return true;
}
static NativeResult meta_names(NativeCall *c) {         // of the signature files and so on: null if there are none
    int jar = (int)mem_r32(c->args[0] + field_offset(object_class(c->args[0]), "jzfile", "J")) - 1;
    char name[300];
    JarEntry e;
    uint32_t count = 0, k = 0;
    for (uint32_t i = 0; jar_entry(jar, i, &e); ++i) count += in_meta(jar, &e, name, sizeof name);
    if (!count) return return_int(c, 0);
    if (!(c->keep[0] = heap_array(class_array_of(known[K_STRING]), count))) return throw_memory(c->thread);
    for (uint32_t i = 0; k < count && jar_entry(jar, i, &e); ++i) if (in_meta(jar, &e, name, sizeof name)) {
        Ref s = string_new(name);
        if (!s) return throw_memory(c->thread);
        heap_store(c->keep[0], 12 + 4 * k++, s);
    }
    return return_int(c, c->keep[0]);
}

#define I "java/util/zip/Inflater"
#define D "java/util/zip/Deflater"
#define Z "java/util/zip/ZipFile"
static const NativeEntry table[] = {
    {"java/util/zip/CRC32", "update", NULL, crc_byte}, {"java/util/zip/CRC32", "updateBytes", NULL, crc_array}, {"java/util/zip/CRC32", "updateByteBuffer", NULL, crc_memory},
    {"java/util/zip/Adler32", "update", NULL, adler_byte}, {"java/util/zip/Adler32", "updateBytes", NULL, adler_array}, {"java/util/zip/Adler32", "updateByteBuffer", NULL, adler_memory},
    {I, "init", NULL, inflate_new}, {I, "inflateBytes", NULL, inflate_bytes}, {I, "setDictionary", NULL, inflate_words}, {I, "getAdler", NULL, inflate_sum}, {I, "reset", NULL, inflate_again}, {I, "end", NULL, give_back},
    {D, "init", NULL, deflate_new}, {D, "deflateBytes", NULL, deflate_bytes}, {D, "setDictionary", NULL, deflate_words}, {D, "getAdler", NULL, deflate_sum}, {D, "reset", NULL, deflate_again}, {D, "end", NULL, give_back},
    {Z, "open", NULL, zip_open}, {Z, "close", NULL, zip_close}, {Z, "getTotal", NULL, zip_total}, {Z, "getEntry", NULL, zip_find}, {Z, "getNextEntry", NULL, zip_next}, {Z, "freeEntry", NULL, native_nothing}, {Z, "read", NULL, zip_read},
    {Z, "getEntryTime", NULL, entry_time}, {Z, "getEntryCrc", NULL, entry_crc}, {Z, "getEntryCSize", NULL, entry_packed}, {Z, "getEntrySize", NULL, entry_size}, {Z, "getEntryMethod", NULL, entry_method}, {Z, "getEntryFlag", NULL, entry_flag},
    {Z, "getEntryBytes", NULL, entry_bytes}, {Z, "getCommentBytes", NULL, zip_comment}, {Z, "getZipMessage", NULL, none}, {Z, "startsWithLOC", NULL, zip_starts}, {Z, "getManifestNum", NULL, zip_manifests},
    {"java/util/jar/JarFile", "getMetaInfEntryNames", NULL, meta_names},
};
void native_zip_start(void) { native_table(table, sizeof table / sizeof *table); }
