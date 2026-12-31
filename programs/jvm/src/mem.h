// The VM's address space: 4 KB pages that live in RAM or in the swap file.
#ifndef MEM_H
#define MEM_H
#include "vm.h"
#include <string.h>

enum { PAGE = 4096, PAGE_BITS = 12 };
#define NULL_END  0x00100000u               // nothing is ever mapped below: null checks cost nothing
#define CLASS_AT  0x01000000u
#define STACK_AT  0x10000000u
#define NATIVE_AT 0x20000000u
#define BITS_AT   0x38000000u               // the collector's marks
#define HEAP_AT   0x40000000u

void  mem_start(const VmConfig *);
void *mem_lock(Ref at, bool write);         // the page stays put until mem_unlock; may be nested
void  mem_unlock(Ref at);
void  mem_read(Ref from, void *to, uint32_t bytes);        // may cross pages, as may the next three
void  mem_write(Ref to, const void *from, uint32_t bytes);
void  mem_copy(Ref to, Ref from, uint32_t bytes);          // handles overlap
void  mem_clear(Ref at, uint32_t bytes);
void  mem_drop(Ref at, uint32_t pages);     // contents gone: zeros again, no I/O
void  mem_pin_fast(Ref at, uint32_t pages); // always in RAM
bool  mem_resident(Ref at);                 // it need not come from the card
void  mem_shake(void);                      // moves every unlocked page that is in RAM
typedef struct { uint64_t reads, writes, write_calls, misses, read_nanos, write_nanos; uint32_t resident, fast, demoted, stored, unstored, table_bytes; uint64_t store_nanos, unstore_nanos; } MemStats; // fast: pages in fast frames; demoted: moved out of them; stored: pages squeezed; unstored: and brought back, with -Xstats also how long that took
MemStats mem_stats(void);
void mem_swap_text(char *to, uint32_t size);

Ref  native_alloc(uint32_t bytes);          // for C code, up to 256 MB; not cleared
void native_free(Ref);

// The page tables' fast part: recently used pages. A page is in tlb_write only if it is marked changed.
typedef struct { uint32_t page; uint8_t *host; } TlbEntry;
enum { TLB_SIZE = 256 };
extern TlbEntry tlb_read[TLB_SIZE], tlb_write[TLB_SIZE];
void *mem_miss(Ref at, bool write);

// Valid until the next mem_ call. NULL below NULL_END.
static inline void *mem_host(Ref at, bool write) {
    uint32_t page = at >> PAGE_BITS;
    TlbEntry *e = &(write ? tlb_write : tlb_read)[page % TLB_SIZE];
    if (LIKELY(e->page == page)) return e->host + (at & (PAGE - 1));
    return mem_miss(at, write);
}
#define MEM_ACCESS(name, type) \
    static inline type mem_r##name(Ref at) { return *(const type *)mem_host(at, false); } \
    static inline void mem_w##name(Ref at, type value) { *(type *)mem_host(at, true) = value; }
MEM_ACCESS(8, uint8_t)
MEM_ACCESS(16, uint16_t)
MEM_ACCESS(32, uint32_t)
MEM_ACCESS(64, uint64_t)
#undef MEM_ACCESS
#endif
