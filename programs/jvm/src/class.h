// Classes, fields and methods are records of 32-bit words in the VM's address space.
#ifndef CLASS_H
#define CLASS_H
#include "mem.h"

enum { ACC_PUBLIC = 1, ACC_PRIVATE = 2, ACC_PROTECTED = 4, ACC_STATIC = 8, ACC_FINAL = 0x10, ACC_SYNCHRONIZED = 0x20, ACC_SUPER = 0x20,
       ACC_VARARGS = 0x80, ACC_NATIVE = 0x100, ACC_INTERFACE = 0x200, ACC_ABSTRACT = 0x400, ACC_SYNTHETIC = 0x1000 };
enum { CP_UTF8 = 1, CP_INT = 3, CP_FLOAT, CP_LONG, CP_DOUBLE, CP_CLASS, CP_STRING, CP_FIELD, CP_METHOD, CP_IMETHOD, CP_NAMETYPE,
       CP_HANDLE = 15, CP_MTYPE, CP_INDY = 18 };

enum { C_NAME, C_SUPER, C_SUPER_NAME, C_ACCESS, C_STATE, C_FLAGS, C_LOADER, C_NEXT, C_ALL, C_MIRROR, C_INIT_THREAD,
       C_SIZE,                      // bytes of an object
       C_STATIC_SIZE,               // bytes of the mirror with the static fields
       C_REFS, C_REF_COUNT,         // offsets of the fields that hold references, inherited ones included
       C_STATIC_REFS, C_STATIC_REF_COUNT,
       // The constant pool: a value, a tag and a resolved pair {a, b} for each entry.
       C_CP, C_TAGS, C_SLOTS, C_CP_COUNT,
       C_IFACES, C_IFACE_COUNT,     // names, replaced by classes at linking
       C_FIELDS, C_FIELD_COUNT, C_METHODS, C_METHOD_COUNT, C_VTABLE, C_VLEN,
       C_ELEM, C_DIMS, C_TYPE,      // arrays: the element class, the dimensions, the element's type letter; for int and so on the letter
       C_ARRAY,                     // the array class with this element, once made
       C_VERSION, C_SOURCE, C_SIGNATURE, C_INNER, C_ENCLOSING, C_ANNOTATIONS, C_BOOTSTRAP, C_HOST,
       C_PLACE,                     // of a class that the VM found: where (jar.h)
       C_WORDS };
enum { S_PARSED, S_LINKED, S_RUNNING, S_READY, S_FAILED };
enum { CF_ARRAY = 1, CF_PRIMITIVE = 2, CF_FINALIZER = 4, CF_SOFT = 8, CF_WEAK = 16, CF_FINAL = 32, CF_PHANTOM = 64, CF_MIRROR = 128, CF_DEFAULTS = 256,
       CF_REFERENCE = CF_SOFT | CF_WEAK | CF_FINAL | CF_PHANTOM };

enum { F_CLASS, F_NAME, F_DESC, F_ACCESS, F_OFFSET, F_CONST, F_SIGNATURE, F_ANNOTATIONS, F_WORDS };
enum { M_CLASS, M_NAME, M_DESC, M_ACCESS, M_FLAGS, M_CODE, M_CODE_LEN, M_LOCALS, M_STACK, M_ARGS, M_RETURN, M_VINDEX,
       M_EXC, M_EXC_COUNT,          // {start, end, handler, constant pool index of the class or 0}
       M_LINES, M_LINE_COUNT,       // {start, line}
       M_NATIVE, M_ORIGIN, M_SLOT, M_THROWS, M_SIGNATURE, M_ANNOTATIONS, M_PARAM_ANNOTATIONS, M_DEFAULT, M_WORDS };
enum { MF_CATCHES = 1, MF_HIDDEN = 2, MF_INIT = 4, MF_CLINIT = 8, MF_CONFLICT = 16, MF_CALLER_SENSITIVE = 32 };

#define CLASS_GET(c, f) mem_r32((c) + 4 * C_##f)
#define CLASS_SET(c, f, v) mem_w32((c) + 4 * C_##f, v)
#define FIELD_GET(c, f) mem_r32((c) + 4 * F_##f)
#define FIELD_SET(c, f, v) mem_w32((c) + 4 * F_##f, v)
#define METHOD_GET(c, f) mem_r32((c) + 4 * M_##f)
#define METHOD_SET(c, f, v) mem_w32((c) + 4 * M_##f, v)
static inline Ref class_field(Ref c, uint32_t i) { return CLASS_GET(c, FIELDS) + i * 4 * F_WORDS; }
static inline Ref class_method(Ref c, uint32_t i) { return CLASS_GET(c, METHODS) + i * 4 * M_WORDS; }
static inline uint32_t cp_value(Ref c, uint32_t i) { return mem_r32(CLASS_GET(c, CP) + 4 * i); }
static inline uint8_t cp_tag(Ref c, uint32_t i) { return mem_r8(CLASS_GET(c, TAGS) + i); }
static inline Ref cp_slot(Ref c, uint32_t i) { return CLASS_GET(c, SLOTS) + 8 * i; }

// Names: one Ref for each distinct text (modified UTF-8).
Ref  sym(const char *utf8);
Ref  sym_n(const char *utf8, uint32_t length);
Ref  sym_from(Ref bytes, uint32_t length);
bool sym_is(Ref, const char *utf8);
uint32_t sym_length(Ref);
static inline Ref sym_bytes(Ref s) { return s + 12; }
const char *sym_text(Ref);                                      // a copy, valid for the next three calls; long ones are cut
void sym_copy(Ref, char *to, uint32_t size);

Ref  class_alloc(uint32_t bytes);                               // class data is never freed
Ref  class_alloc_page(uint32_t bytes);                          // in one page if it fits there, else from the start of one
Ref  class_top(void);

typedef enum { DEFINE_OK, DEFINE_FORMAT, DEFINE_VERSION, DEFINE_NAME } DefineResult;
// Reads a class file. expected_name may be 0. The class still has to be linked.
DefineResult class_parse(Ref bytes, uint32_t length, Ref expected_name, uint32_t loader, Ref *out);

// ---- linking (link.c) ----
enum { MF_REWRITTEN = 64 };
typedef enum { K_OBJECT, K_CLASS, K_STRING, K_CLONEABLE, K_SERIALIZABLE, K_THROWABLE, K_REFERENCE, K_THREAD, K_COUNT } KnownClass;
extern Ref known[K_COUNT];
extern Ref primitive_class[128];                                // by type letter
extern Ref all_classes;                                         // linked by C_ALL

typedef enum { LOAD_OK, LOAD_MISSING, LOAD_FORMAT, LOAD_VERSION, LOAD_NAME, LOAD_CIRCULAR, LOAD_CHANGED, LOAD_TWICE, LOAD_ASK, LOAD_BIG, LOAD_DEEP } LoadResult;
extern char load_detail[600];                                   // the message for the last failure
enum { PROGRAM = 1 };                                            // the loader of the program's own classes, which the VM finds too. 0 is the library's
void link_start(void);
LoadResult class_load(Ref name, uint32_t loader, Ref *out);     // loads and links. LOAD_ASK: the Java loader has to be asked for *out, a name
// class_define in two steps, for classes whose superclass a Java loader has to find: class_link may be repeated.
LoadResult class_prepare(Ref bytes, uint32_t length, Ref name, uint32_t loader, Ref *out);
LoadResult class_anonymous(Ref bytes, uint32_t length, Ref host, Ref *out);     // instead of class_prepare: gets a name of its own, by which nothing finds it
LoadResult class_link(Ref cls, Ref *ask);
LoadResult class_define(Ref bytes, uint32_t length, Ref name, uint32_t loader, Ref *out);
void class_record(Ref name, uint32_t loader, Ref cls);          // this loader answers so for this name
Ref  class_known(Ref name, uint32_t loader);                    // if already loaded
Ref  class_find(Ref name, uint32_t loader);                     // for the VM's own needs: 0 if anything fails
Ref  class_array_of(Ref element);
Ref  class_mirror(Ref cls);                                     // its java.lang.Class
Ref  mirror_class(Ref mirror);
bool class_is_sub(Ref cls, Ref of);                             // also interfaces and arrays
bool class_same_package(Ref a, Ref b);

Ref  method_declared(Ref cls, Ref name, Ref desc);
Ref  method_find(Ref cls, Ref name, Ref desc);                  // in the class, its superclasses, then its interfaces
Ref  method_named(Ref cls, const char *name, const char *desc); // the same; stops the VM if missing
Ref  method_select(Ref cls, Ref method);                        // what a call of an interface method runs. 0: none; 1: a conflict
Ref  field_find(Ref cls, Ref name, Ref desc);
uint32_t field_offset(Ref cls, const char *name, const char *desc);     // stops the VM if missing
uint8_t  method_return(Ref desc);
static inline uint32_t type_size(uint8_t letter) {
    switch (letter) { case 'J': case 'D': return 8; case 'C': case 'S': return 2; case 'B': case 'Z': return 1; default: return 4; }
}
static inline uint32_t type_words(uint8_t letter) { return letter == 'J' || letter == 'D' ? 2 : letter == 'V' ? 0 : 1; }
static inline bool type_is_ref(uint8_t letter) { return letter == 'L' || letter == '['; }
Ref method_new(Ref cls, const char *name, const char *desc, uint32_t access, uint32_t native, uint32_t flags);     // the VM's own methods
#endif
