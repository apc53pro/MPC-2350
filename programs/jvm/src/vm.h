// Common types and settings of the VM.
#ifndef VM_H
#define VM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t Ref;                       // an address in the VM's own 32-bit space; 0 is null

typedef struct {
    uint32_t frames;                        // pages of RAM, at least 16
    uint32_t fast_frames;                   // part of them in the fastest memory, for new objects and stacks
    uint32_t nursery_pages;                 // part of them, for new objects
    uint32_t store_kb;                      // more RAM, for squeezed pages; 0 for none
    uint32_t heap_max;                      // bytes
    uint32_t jit;                           // compile after this many calls/backedges, 0 disables
    uint32_t jit_cache;                     // optional smaller SRAM tier in bytes, for testing eviction
    uint32_t jit_psram;                     // executable PSRAM tier in bytes, 0 for SRAM only
    uint32_t jit_exit;                      // test a handoff at rewritten PC + 1, 0 for normal execution
    const char *swap_path;
    bool gc_always, shake;                  // stress: collect at every allocation; move pages after native calls
    bool count;                             // count bytecodes
    bool stats;                             // at the end, print times and swapping
    uint32_t clock;                         // while it works, so many seconds pass outside in one of the program's; 0 is 1
    uint32_t picture;                       // the program's clock moves at least so many milliseconds from picture to picture
    bool latch;                             // while Scroll Lock is on, keys and buttons stay down until they are pressed again
    bool test;                              // the tests' output class T gets native methods
    bool verbose_class;
} VmConfig;
extern VmConfig config;

_Noreturn void vm_fatal(const char *format, ...) __attribute__((format(printf, 1, 2)));    // message, exit status 2

#ifdef __arm__                              // the board: code and variables in on-chip memory
#define VM_HOT __attribute__((section(".hot"), noinline))
#define VM_FAST __attribute__((section(".bss.fast")))      // not for static variables
#else
#define VM_HOT
#define VM_FAST
#endif
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#endif
