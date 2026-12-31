// Objects. The header is the class, then a word with the lock and the hash; arrays continue with their length.
#ifndef HEAP_H
#define HEAP_H
#include "class.h"

enum { OBJ_CLASS = 0, OBJ_FLAGS = 4, OBJ_LENGTH = 8, OBJ_FIELDS = 8, MIRROR_CLASS = 8, MIRROR_DOMAIN = 12 };      // MIRROR_CLASS: in a java.lang.Class
void heap_start(void);
// These may collect, which moves new objects. They return 0 when the heap is full.
Ref  heap_object(Ref cls);
Ref  heap_array(Ref array_cls, uint32_t length);
// Never collects. Pass the instance size with type 0, or the array length
// with its element type. A zero result leaves allocation to the interpreter.
Ref  heap_try_new(Ref cls, uint32_t size_or_length, uint8_t type);
Ref  heap_object_old(Ref cls, uint32_t bytes);                  // never moves; bytes 0: as the class says
Ref  heap_array_old(Ref array_cls, uint32_t length);
extern bool heap_unlimited;                                     // for class loading, which goes on when the heap is full
void heap_store(Ref object, uint32_t offset, Ref value);        // every store of a reference into an object goes through this
uint32_t object_size(Ref);
static inline Ref object_class(Ref o) { return mem_r32(o); }
static inline uint32_t array_length(Ref o) { return mem_r32(o + OBJ_LENGTH); }
static inline uint32_t array_data(uint8_t type) { return type == 'J' || type == 'D' ? 16 : 12; }
uint32_t object_hash(Ref);
bool is_instance(Ref object, Ref cls);

Ref  string_new(const char *utf8);                              // these four return 0 when the heap is full
Ref  string_from_sym(Ref);
Ref  string_intern(Ref string);
Ref  string_constant(Ref symbol);                               // interned
uint32_t string_length(Ref);
uint16_t string_char(Ref, uint32_t i);
uint32_t string_utf8(Ref string, char *to, uint32_t size);      // ends with a zero; cut if too long; returns the length
Ref  string_symbol(Ref string);

// Collection (gc.c)
void gc_minor(void);
void gc_full(bool clear_soft);
void gc_root(Ref *variable);                                    // the collector sees and updates it
typedef struct { uint32_t live_bytes, minor, full, pages_read_marking; } GcStats;
GcStats gc_stats(void);
extern bool gc_references_waiting;                              // Reference.pending has new entries

// Shared by heap.c and gc.c
enum { P_FREE, P_SMALL, P_LARGE, P_MORE };                      // P_MORE: a later page of a large object
enum { PF_DATA = 1, PF_REMEMBERED = 2, PF_PENDING = 4 };        // PF_DATA: no references, never read by the collector
typedef struct { uint8_t kind, size, flags, spare; uint32_t link; uint32_t pending; } PageInfo;     // link: next page with room; large: pages, or the first page
extern PageInfo *heap_pages;
extern uint32_t heap_page_count, heap_pages_used, heap_pages_max, heap_large_free_from;
extern Ref nursery_at, nursery_end, nursery_top;
enum { SIZES = 25, BITS_BYTES = 64 };                           // 32 bytes with a mark for each cell, then 32 with a "still to scan"
extern const uint16_t cell_size[SIZES];
extern struct SizeGroup { uint32_t page, word, room, partial; } heap_groups[SIZES][2];
static inline Ref page_at(uint32_t p) { return HEAP_AT + p * PAGE; }
static inline uint32_t page_of(Ref at) { return (at - HEAP_AT) / PAGE; }
static inline Ref bits_at(uint32_t p) { return BITS_AT + p * BITS_BYTES; }
static inline bool is_new(Ref at) { return at - nursery_at < nursery_end - nursery_at; }
Ref  heap_cell(uint32_t bytes, bool data);                      // in the old area, not cleared if small; ignores the limit. 0: no address space
void heap_page_free(uint32_t p);
void heap_page_remember(Ref slot);
Ref  intern_table_each(uint32_t *place);                        // walks the interned strings
#endif
