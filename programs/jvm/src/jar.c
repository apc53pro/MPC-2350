#include "jar.h"
#include "class.h"
#include "files.h"
#include "inflate.h"
#include "plat.h"
#include <stdio.h>

enum { JARS = 168, PLACES = 160, CENTRAL = 46, LOCAL = 30, SLOT = 24 };
enum { SLOT_HASH = 0, SLOT_CENTRAL = 4, SLOT_AT = 8, SLOT_PACKED = 12, SLOT_BYTES = 16, SLOT_CRC = 20 };
typedef struct {
    char path[PATH_BYTES];
    PlatFile file;
    int held;                               // the open file it is, whose path follows a new name; -1 for a path with a drive, on the PC
    uint32_t changes;                       // of that file, when this was opened
    Ref index;                              // slots, found by the name's hash
    uint32_t mask, users, count, base;      // base: of all places in the file, when something lies before the zip file
    uint32_t directory, end, comment, comment_length;
    uint32_t next_index, next_at;           // where jar_entry goes on
    uint32_t data_of, data_at;              // the entry read last, and where its data starts
} Jar;
static Jar jars[JARS];
uint32_t jar_reads;

static uint32_t le16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static uint32_t hash(const char *s, uint32_t n) { uint32_t h = 2166136261u; while (n--) h = (h ^ (uint8_t)*s++) * 16777619u; return h ? h : 1; }

// ---- reading: a piece of one jar stays in memory ----

static uint8_t window[8192];
static uint32_t window_at, window_bytes;
static Jar *window_of;
// `need` bytes of the file, at most a window. If they are not there, `want` are read. Valid until the next call.
static const uint8_t *view(Jar *j, uint32_t at, uint32_t need, uint32_t want) {
    if (window_of == j && at >= window_at && at - window_at <= window_bytes && need <= window_bytes - (at - window_at)) return window + (at - window_at);
    uint32_t size = (uint32_t)j->file.size;
    if (need > sizeof window || at > size || need > size - at) return NULL;
    if (want < need) want = need;
    if (want > sizeof window) want = sizeof window;
    if (want > size - at) want = size - at;
    window_of = NULL;
    ++jar_reads;
    if (!plat_read(&j->file, at, window, want)) return NULL;
    window_of = j; window_at = at; window_bytes = want;
    return window;
}

// ---- opening ----

static const uint8_t *central(Jar *j, uint32_t at) {        // an entry of the directory with its name; NULL at the end
    if (at < j->directory || at + CENTRAL > j->end) return NULL;
    const uint8_t *e = view(j, at, CENTRAL, sizeof window);
    if (!e || le32(e) != 0x02014b50) return NULL;
    uint32_t need = CENTRAL + le16(e + 28);
    return at + need <= j->end ? view(j, at, need, sizeof window) : NULL;
}
static uint32_t after(uint32_t at, const uint8_t *e) { return at + CENTRAL + le16(e + 28) + le16(e + 30) + le16(e + 32); }

static const char *find_directory(Jar *j) {                 // its record is the last thing in the file, but for a comment
    uint32_t size = (uint32_t)j->file.size, low = size > 65557 ? size - 65557 : 0;
    if (j->file.size > INT32_MAX || size < 22) return "error in opening zip file";
    for (uint32_t top = size - 22;;) {                      // top: the last place still to try
        uint32_t from = top - low > sizeof window - 22 ? top - (sizeof window - 22) : low;
        const uint8_t *w = view(j, from, top - from + 22, 0);
        if (!w) return "error in opening zip file";
        for (uint32_t i = top - from + 1; i--;) {
            if (le32(w + i) != 0x06054b50 || from + i + 22 + le16(w + i + 20) != size) continue;
            uint32_t bytes = le32(w + i + 12), at = le32(w + i + 16);
            j->end = from + i;
            if (bytes > j->end || at > j->end - bytes) return "invalid END header (bad central directory size or offset)";
            j->directory = j->end - bytes;
            j->base = j->directory - at;
            j->count = le16(w + i + 10);
            j->comment = j->end + 22;
            j->comment_length = le16(w + i + 20);
            return NULL;
        }
        if (from == low) return "error in opening zip file";
        top = from - 1;
    }
}
static const char *make_index(Jar *j) {
    // The record counts modulo 65,536. The directory's length says how often it went round.
    uint32_t most = (j->end - j->directory) / CENTRAL;
    if (j->count > most) return "invalid CEN header (bad entry count)";
    uint32_t room = j->count + ((most - j->count) >> 16 << 16), slots = 16, count = 0, at = j->directory;
    while (slots < room + room / 3 + 1) slots *= 2;
    j->index = native_alloc(slots * SLOT);
    if (!j->index) return "no memory for its directory";
    mem_clear(j->index, slots * SLOT);
    j->mask = slots - 1;
    for (const uint8_t *e; at < j->end; at = after(at, e)) {
        e = central(j, at);
        if (!e || count == j->mask) return "invalid CEN header (bad signature)";
        uint32_t h = hash((const char *)e + CENTRAL, le16(e + 28)), k = h & j->mask;
        while (mem_r32(j->index + k * SLOT)) k = (k + 1) & j->mask;
        const uint32_t slot[SLOT / 4] = {h, at, le32(e + 42), le32(e + 20), le32(e + 24), le32(e + 16)};
        mem_write(j->index + k * SLOT, slot, SLOT);
        ++count;
    }
    if ((count & 0xffff) != j->count) return "invalid CEN header (bad entry count)";
    j->count = count;
    return NULL;
}
int jar_open(const char *path, const char **problem) {
    Jar *j = NULL;
    char full[PATH_BYTES];
    bool hold = path[0] && path[1] != ':' && !file_full_path(path, full);
    if (hold) path = full;                  // the class path and java.util.zip share one jar
    for (Jar *i = jars; i < jars + JARS; ++i) {
        if (i->users && (i->held < 0 || file_changes(i->held) == i->changes) && !strcmp(i->path, path)) { ++i->users; return (int)(i - jars); }
        if (!i->users && !j) j = i;
    }
    if (!j) { *problem = "too many zip files are open"; return -2; }
    if (strlen(path) >= sizeof j->path) { *problem = "its path is too long"; return -1; }
    memset(j, 0, sizeof *j);
    strcpy(j->path, path);
    j->held = hold ? file_open(path, 0) : -1;
    if (j->held == -E_MANY) { *problem = file_error(E_MANY); return -2; }
    j->changes = file_changes(j->held);
    if (!plat_open(&j->file, j->held < 0 ? j->path : file_path(j->held), false)) { *problem = plat_error(); if (j->held >= 0) file_close(j->held); return -1; }
    if (window_of == j) window_of = NULL;
    *problem = find_directory(j);
    if (!*problem) *problem = make_index(j);
    j->users = 1;
    if (*problem) { jar_close((int)(j - jars)); return -1; }
    return (int)(j - jars);
}
void jar_close(int jar) {
    Jar *j = &jars[jar];
    if (--j->users) return;
    native_free(j->index);
    plat_close(&j->file);
    if (j->held >= 0) file_close(j->held);
    if (window_of == j) window_of = NULL;
}
uint32_t jar_count(int jar) { return jars[jar].count; }
uint32_t jar_comment(int jar, uint32_t *at) { *at = jars[jar].comment; return jars[jar].comment_length; }

// ---- entries ----

bool jar_entry_at(int jar, uint32_t at, JarEntry *to) {
    const uint8_t *e = central(&jars[jar], at);
    if (!e) return false;
    *to = (JarEntry){at, le32(e + 42), le32(e + 20), le32(e + 24), le32(e + 16), le32(e + 12), (uint16_t)le16(e + 10), (uint16_t)le16(e + 8), (uint16_t)le16(e + 28), (uint16_t)le16(e + 30), (uint16_t)le16(e + 32)};
    return true;
}
bool jar_entry(int jar, uint32_t index, JarEntry *to) {
    Jar *j = &jars[jar];
    if (index >= j->count) return false;
    if (index < j->next_index || !j->next_at) { j->next_index = 0; j->next_at = j->directory; }
    for (const uint8_t *e;; ++j->next_index, j->next_at = after(j->next_at, e)) {
        if (!(e = central(j, j->next_at))) return false;
        if (j->next_index == index) return jar_entry_at(jar, j->next_at, to);
    }
}
static bool find_slot(Jar *j, const char *name, uint32_t *slot, uint32_t *k) {      // the next one with this hash, from *k on
    uint32_t h = hash(name, (uint32_t)strlen(name));
    for (*k = *k == ~0u ? h & j->mask : (*k + 1) & j->mask;; *k = (*k + 1) & j->mask) {
        uint32_t seen = mem_r32(j->index + *k * SLOT);
        if (!seen) return false;
        if (seen == h) { mem_read(j->index + *k * SLOT, slot, SLOT); return true; }
    }
}
bool jar_find(int jar, const char *name, JarEntry *to) {
    Jar *j = &jars[jar];
    uint32_t slot[SLOT / 4], n = (uint32_t)strlen(name);
    for (uint32_t k = ~0u; find_slot(j, name, slot, &k);) {
        const uint8_t *e = central(j, slot[SLOT_CENTRAL / 4]);
        if (e && le16(e + 28) == n && !memcmp(e + CENTRAL, name, n)) return jar_entry_at(jar, slot[SLOT_CENTRAL / 4], to);
    }
    return false;
}
bool jar_text(int jar, uint32_t at, char *to, uint32_t bytes) {
    while (bytes) {
        uint32_t n = bytes < 4096 ? bytes : 4096;
        const uint8_t *p = view(&jars[jar], at, n, 4096);
        if (!p) return false;
        memcpy(to, p, n);
        at += n; to += n; bytes -= n;
    }
    return true;
}
static bool data_start(Jar *j, const JarEntry *e, uint32_t want, uint32_t *at) {
    if (j->data_of != e->central) {
        const uint8_t *l = view(j, j->base + e->at, LOCAL, want);
        if (!l || le32(l) != 0x04034b50) return false;
        j->data_at = j->base + e->at + LOCAL + le16(l + 26) + le16(l + 28);
        j->data_of = e->central;
    }
    *at = j->data_at;
    return *at <= j->file.size && e->packed <= j->file.size - *at;
}
static bool copy_out(Jar *j, uint32_t at, Ref to, uint32_t bytes) {
    while (bytes) {
        uint32_t there = window_of == j && at >= window_at && at < window_at + window_bytes ? window_at + window_bytes - at : sizeof window;
        uint32_t n = bytes < there ? bytes : there;
        const uint8_t *p = view(j, at, n, n < 4096 ? 4096 : n);
        if (!p) return false;
        mem_write(to, p, n);
        at += n; to += n; bytes -= n;
    }
    return true;
}
int32_t jar_read(int jar, const JarEntry *e, uint32_t from, Ref to, uint32_t bytes) {
    uint32_t at;
    if (!data_start(&jars[jar], e, 4096, &at)) return -1;
    if (from >= e->packed) return 0;
    if (bytes > e->packed - from) bytes = e->packed - from;
    return copy_out(&jars[jar], at + from, to, bytes) ? (int32_t)bytes : -1;
}
static bool unpack(Jar *j, uint32_t at, const JarEntry *e, Ref to) {
    if (e->method == 0) return e->packed == e->bytes && copy_out(j, at, to, e->bytes);
    if (e->method != 8 || !inflate_whole_start()) return false;
    InflateResult r = INF_MORE_IN;
    for (uint32_t left = e->packed, n; left && r == INF_MORE_IN; at += n, left -= n) {
        uint32_t there = window_of == j && at >= window_at && at < window_at + window_bytes ? window_at + window_bytes - at : sizeof window;
        n = left < there ? left : there;
        const uint8_t *p = view(j, at, n, n);
        if (!p) return false;
        r = inflate_whole(p, n, to, e->bytes);
    }
    return r == INF_DONE;
}
bool jar_load(int jar, const JarEntry *e, Ref *bytes) {
    Jar *j = &jars[jar];
    uint32_t at;
    if (!data_start(j, e, LOCAL + e->name_length + 64 + (e->packed < sizeof window ? e->packed : sizeof window), &at)) return false;      // 64: what follows the name is mostly short
    Ref to = e->bytes < 256u << 20 ? native_alloc(e->bytes ? e->bytes : 1) : 0;
    if (!to) return false;
    if (!unpack(j, at, e, to) || crc32_of(0, to, e->bytes) != e->crc) { native_free(to); return false; }
    *bytes = to;
    return true;
}

// The value of `Name: value` before the first empty line. A line that starts with a space goes on with the one before.
bool jar_attribute(int jar, const char *name, char *to, uint32_t size) {
    JarEntry e;
    Ref text;
    if ((!jar_find(jar, "META-INF/MANIFEST.MF", &e) && !jar_find(jar, "meta-inf/manifest.mf", &e)) || !jar_load(jar, &e, &text)) return false;
    uint32_t n = 0, i = 0;
    bool found = false;
    while (i < e.bytes) {
        uint32_t start = i, k = 0;
        for (char c; i < e.bytes && (c = (char)mem_r8(text + i)) != '\r' && c != '\n'; ++i) {}
        uint32_t end = i;
        if (i < e.bytes && mem_r8(text + i) == '\r') ++i;
        if (i < e.bytes && mem_r8(text + i) == '\n') ++i;
        if (end == start) break;
        if (found) {
            if (mem_r8(text + start) != ' ') break;
            ++start;
        } else {
            while (name[k] && start + k < end && (mem_r8(text + start + k) | 32) == (uint8_t)(name[k] | 32)) ++k;
            if (name[k] || start + k >= end || mem_r8(text + start + k) != ':') continue;
            found = true;
            start += k + 1;
            if (start < end && mem_r8(text + start) == ' ') ++start;
        }
        for (; start < end && n < size - 1; ++start) to[n++] = (char)mem_r8(text + start);
    }
    to[n] = 0;
    native_free(text);
    return found;
}

// ---- where classes are looked for ----

typedef struct { const char *path; bool library; uint8_t kind; int16_t next; int number; } Place;      // next: in the order of the search, -1 at the end
enum { UNSEEN, FOLDER, JAR, MISSING };
static Place places[PLACES];
static int16_t place_count, last_place = -1;
static char texts[8192];                        // paths from Class-Path
static uint32_t texts_used;

static void insert(const char *path, bool library, int after) {
    if (place_count == PLACES) vm_fatal("more than %d places to search for classes", PLACES);
    places[place_count] = (Place){path, library, UNSEEN, after < 0 ? -1 : places[after].next, -1};
    if (after >= 0) places[after].next = place_count;
    if (after == last_place) last_place = place_count;
    ++place_count;
}
void path_add(const char *path, bool library) { insert(path, library, last_place); }

static int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
// The jars and folders that a jar's manifest names, seen from the jar's own folder, are searched right after it.
static void add_class_path(int after) {
    const char *jar = places[after].path, *slash = strrchr(jar, '/');
    char *list = texts + texts_used;
    uint32_t room = sizeof texts - texts_used;
    if (!jar_attribute(places[after].number, "Class-Path", list, room)) return;
    if (strlen(list) == room - 1) vm_fatal("the Class-Path in %s is too long", jar);
    static char words[sizeof texts];
    strcpy(words, list);
    for (char *p = words; *p;) {
        while (*p == ' ') ++p;
        if (!*p) break;
        char *to = texts + texts_used, *t = to, *end = texts + sizeof texts - 1;
        if (!strncmp(p, "file:", 5)) p += 5;
        if (*p != '/' && slash) for (const char *q = jar; q <= slash && t < end; ++q) *t++ = *q;
        for (; *p && *p != ' ' && t < end; ++p) {
            int high = *p == '%' ? digit(p[1]) : -1, low = high >= 0 ? digit(p[2]) : -1;
            if (low >= 0) { *t++ = (char)(high << 4 | low); p += 2; } else *t++ = *p;
        }
        if (t >= end) vm_fatal("the Class-Path in %s is too long", jar);
        if (t > to + 1 && t[-1] == '/') --t;
        *t = 0;
        bool known = false;
        for (Place *q = places; q < places + place_count; ++q) known |= !strcmp(q->path, to);
        if (known) continue;
        texts_used += (uint32_t)(t - to) + 1;
        insert(to, false, after);
        after = place_count - 1;
    }
}
static bool ready(Place *p) {                   // looked at when something is first looked for in it: a large jar's directory takes seconds on the board
    if (p->kind != UNSEEN) return p->kind == JAR;
    if (plat_is_folder(p->path)) { p->kind = FOLDER; return false; }
    const char *problem;
    PlatFile f;
    if ((p->number = jar_open(p->path, &problem)) >= 0) {
        p->kind = JAR;
        if (!p->library) add_class_path((int)(p - places));
        return true;
    }
    p->kind = MISSING;
    static bool said;
    if (p->library ? !said : plat_open(&f, p->path, false)) {       // a missing jar of the program is no error, as in Java
        char line[600];
        if (p->library) said = true; else plat_close(&f);
        plat_out(2, line, (uint32_t)snprintf(line, sizeof line, "java: %s%s cannot be opened: %s\n", p->library ? "the library " : "", p->path, problem));
    }
    return false;
}
int path_jar(uint32_t place) { return place - 1 < (uint32_t)place_count && ready(&places[place - 1]) ? places[place - 1].number : -1; }
const char *path_text(uint32_t place) { return places[place - 1].path; }
void path_list(bool library, char *to, uint32_t size) {
    uint32_t n = 0;
    to[0] = 0;
    for (int i = place_count ? 0 : -1; i >= 0; i = places[i].next) if (places[i].library == library && n < size) n += (uint32_t)snprintf(to + n, size - n, "%s%s", n ? ":" : "", places[i].path);
}

static bool read_folder(const char *folder, const char *name, Ref *bytes, uint32_t *length) {
    char path[800];
    PlatFile f;
    if (snprintf(path, sizeof path, "%s/%s", folder, name) >= (int)sizeof path || !plat_open(&f, path, false)) return false;
    *length = (uint32_t)f.size;
    Ref to = f.size < 256u << 20 ? native_alloc(*length ? *length : 1) : 0;
    bool ok = to != 0;
    for (uint32_t i = 0, n; ok && i < *length; i += n) {
        n = PAGE - ((to + i) & (PAGE - 1));
        if (n > *length - i) n = *length - i;
        ok = plat_read(&f, i, mem_host(to + i, true), n);
    }
    plat_close(&f);
    if (!ok) native_free(to);
    *bytes = to;
    return ok;
}
uint32_t path_find_file(const char *name, bool library, Ref *bytes, uint32_t *length) {
    uint32_t n = (uint32_t)strlen(name), slot[SLOT / 4];
    for (int i = place_count ? 0 : -1; i >= 0; i = places[i].next) {
        Place *p = &places[i];
        if (p->library != library) continue;
        if (!ready(p)) { if (p->kind == FOLDER && read_folder(p->path, name, bytes, length)) return (uint32_t)i + 1; continue; }
        Jar *j = &jars[p->number];
        for (uint32_t k = ~0u; find_slot(j, name, slot, &k);) {         // the local header has the name too: the directory is not needed
            JarEntry e = {.central = slot[SLOT_CENTRAL / 4], .at = slot[SLOT_AT / 4], .packed = slot[SLOT_PACKED / 4], .bytes = slot[SLOT_BYTES / 4], .crc = slot[SLOT_CRC / 4], .name_length = (uint16_t)n};
            uint32_t whole = LOCAL + n + 64 + (e.packed < sizeof window ? e.packed : sizeof window);
            const uint8_t *l = view(j, j->base + e.at, LOCAL + n, whole);
            if (!l) vm_fatal("%s is damaged at %s", p->path, name);
            if (le16(l + 26) != n || memcmp(l + LOCAL, name, n)) continue;
            e.method = (uint16_t)le16(l + 8);
            if (!jar_load(p->number, &e, bytes)) vm_fatal("%s is damaged at %s", p->path, name);
            *length = e.bytes;
            return (uint32_t)i + 1;
        }
    }
    return 0;
}
uint32_t path_find(Ref name, bool library, Ref *bytes, uint32_t *length) {
    char file[700];
    if (sym_length(name) > sizeof file - 7) return 0;
    sym_copy(name, file, sizeof file);
    strcat(file, ".class");
    return path_find_file(file, library, bytes, length);
}
