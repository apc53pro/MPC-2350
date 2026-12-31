// Zip files, and the places where classes are looked for.
#ifndef JAR_H
#define JAR_H
#include "vm.h"

typedef struct {
    uint32_t central, at, packed, bytes, crc, time;                     // central: its place in the directory; at: of its local header
    uint16_t method, flags, name_length, extra_length, comment_length;
} JarEntry;
int      jar_open(const char *path, const char **problem);              // -1 with a text; -2: a table is full, which closing others helps. A jar that is open already is shared
void     jar_close(int jar);
uint32_t jar_count(int jar);
bool     jar_find(int jar, const char *name, JarEntry *);
bool     jar_entry(int jar, uint32_t index, JarEntry *);                // in the directory's order; quick one after the other
bool     jar_entry_at(int jar, uint32_t central, JarEntry *);
bool     jar_text(int jar, uint32_t at, char *to, uint32_t bytes);      // any bytes of the file; the name lies at central + 46
uint32_t jar_comment(int jar, uint32_t *at);                            // the file's own: its length
int32_t  jar_read(int jar, const JarEntry *, uint32_t from, Ref to, uint32_t bytes);        // as it is packed; bytes read, -1: failed
bool     jar_load(int jar, const JarEntry *, Ref *bytes);               // unpacked, into native memory for the caller to free. False: damaged
bool     jar_attribute(int jar, const char *name, char *to, uint32_t size);     // from the manifest's main part

// Places have numbers from 1 on. The library's and the program's are searched apart, each in the order added.
void path_add(const char *folder_or_jar, bool library);                 // a missing one is skipped. The text must stay
uint32_t path_find(Ref name, bool library, Ref *bytes, uint32_t *length);       // a class: its place, 0 if there is none; the bytes are native memory for the caller to free
uint32_t path_find_file(const char *name, bool library, Ref *bytes, uint32_t *length);
int  path_jar(uint32_t place);                                          // its number, -1 for a folder or a missing jar
const char *path_text(uint32_t place);
void path_list(bool library, char *to, uint32_t size);                  // separated by ':'
extern uint32_t jar_reads;                                              // from all jars
#endif
