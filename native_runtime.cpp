#include "native_runtime.h"
#include "sram_hot.h"
#include "native_scheduler_arch.h"
#include "native_stack_diagnostics.h"
#include "native_live_diagnostics.h"
#include "native_fault_capture.h"
#include "native_mpu.h"
#include "native_store.h"

#include "SDmgr.h"
#include "globals.h"
#include "keyboard_runtime.h"
#include "mouse_runtime.h"
#include "audio_runtime.h"
#include "file_io_handles.h"
#include "file_io_runtime.h"
#include "gpu_display.h"
#include "screenshot.h"
#include "native_gpu_records.h"
#include "nano_gpu.h"
#include "system_overlay.h"
#include "terminal.h"
#include "ps2_keyboard_driver.h"
#include "ps2_pio_transport.h"
#include "usb_storage_mode.h"

#include <FatFS.h>
#include <FatFSFlash.h>
#include <hardware/regs/addressmap.h>
#include <hardware/irq.h>
#include <hardware/clocks.h>
#include <hardware/structs/qmi.h>
#include <hardware/sync.h>
#include <hardware/exception.h>
#include <hardware/structs/m33.h>
#include <pico/multicore.h>
#include <pico/critical_section.h>
#include <pico/rand.h>
#include <pico/time.h>

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "native_numeric_runtime.h"

namespace
{
static_assert((uint32_t)NARM_USB_STORAGE_DISABLED == (uint32_t)USB_STORAGE_DISABLED &&
              (uint32_t)NARM_USB_STORAGE_ENABLED == (uint32_t)USB_STORAGE_ENABLED &&
              (uint32_t)NARM_USB_STORAGE_HOST_OWNED == (uint32_t)USB_STORAGE_HOST_OWNED &&
              (uint32_t)NARM_USB_STORAGE_EJECTED == (uint32_t)USB_STORAGE_EJECTED &&
              (uint32_t)NARM_USB_STORAGE_ERROR == (uint32_t)USB_STORAGE_ERROR,
              "NARM and firmware USB storage states must remain identical");

static const uintptr_t NARM_XIP_CACHE_LINE_SIZE = 8u;
static const uintptr_t NARM_XIP_CACHE_INVALIDATE_BY_ADDRESS = 2u;
static const uintptr_t NARM_XIP_CACHE_CLEAN_BY_ADDRESS = 3u;

// The Arduino core does not link the SDK hardware_xip_cache library into
// sketches. This is the RP2350 maintenance-alias operation used by that SDK,
// kept in SRAM so the operation never depends on an XIP instruction fetch.
static void __attribute__((noinline, section(".time_critical.narm_xip_cache")))
narm_xip_cache_maintain(uintptr_t start_offset,
                        uintptr_t size_bytes,
                        uintptr_t operation)
{
  uintptr_t end = start_offset + size_bytes;
  for (uintptr_t offset = start_offset;
       offset < end;
       offset += NARM_XIP_CACHE_LINE_SIZE)
  {
    *(volatile uint8_t *)(XIP_MAINTENANCE_BASE + offset + operation) = 0;
  }
  __dsb();
  __isb();
}

struct NativeArena;

struct NativeAllocation
{
  void *raw;
  uint8_t *aligned;
  uint32_t bytes;         // Requested size.
  uint32_t region_bytes;  // Reserved size, whole 32-byte MPU granules.
  NativeArena *arena;
};

// The only firmware-provided data a process can read: its context and its
// copies of the API tables, whose function pointers are SVC gate stubs. The
// page is mapped read-only for the running process and is never written while
// that process's regions are loaded.
struct alignas(NARM_MPU_GRANULE) NativeProcessShared
{
  NativeContextV1 context;
  // Target of context.yield_requested. NARMCC safepoints poll it; it stays
  // zero because PendSV now preempts process code at any instruction.
  uint32_t control_word;
  NativeApiV1 api;
  NativeKeyboardApiV1 keyboard;
  NativeMouseApiV1 mouse;
  NativeAudioApiV2 audio;
  NativeFileApiV1 file;
  NativeGpuApiV1 gpu;
};
static_assert(sizeof(NativeProcessShared) % NARM_MPU_GRANULE == 0,
              "The context page must fill whole MPU granules");

struct NativeProcess
{
  uint32_t generation;
  uint32_t pid;
  NativeProcessState state;
  NativeRunMode selected_mode;
  NativeRunMode default_mode;
  uintptr_t entry;
  uint32_t wake_deadline_ms;
  uint32_t cpu_slices;
  uint32_t system_events[8];
  uint8_t system_event_read;
  uint8_t system_event_write;
  NativeSystemEvent focus_event;
  bool close_event_pending;
  bool focus_poll_deferred;
  bool service_retry;
  bool has_used_gpu;
  bool started;
  bool focused;
  bool close_requested;
  uint32_t close_deadline_ms;
  int32_t exit_status;
  bool exit_requested;
  NarmImageHeader image;
  // The program's block in the flash store: flash code, __prefer_sram code
  // (used from here when it found no SRAM), then read-only data. It belongs
  // to the store, not to an arena, and may be shared by two processes.
  NativeAllocation flash_block;
  NativeAllocation psram_code;
  // __sram code, then __prefer_sram code when SRAM has room for it.
  NativeAllocation sram_code;
  // Data and bss, then the heap at heap_offset.
  NativeAllocation data;
  NativeAllocation fast_data;
  NativeAllocation stack;
  uint32_t heap_offset;
  // Runtime address of each section, indexed by NarmSectionType.
  uint8_t *section_base[NARM_SECTION_TYPE_COUNT];
  uintptr_t lowest_hardware_psp;
  NativeProcessShared *shared;
  // A voice table is registered in the mixer slot of this process (its index).
  bool audio_registered;
  // The program's volume over its whole voice table. Only the firmware sets
  // it (Alt+F5/F6, AUDIO_VOLUME); programs set each voice's own gains.
  uint8_t program_volume_percent;
  uint32_t parent_pid;
  // Up to 255 input bytes, a leading slash if needed, and the terminator.
  char program_path[257];
  uint32_t program_storage;
  char launch_path[256];
  uint32_t launch_storage;
  bool launch_requested;
  bool spawn_requested;
  // The pending spawn starts its child in background mode and leaves focus
  // where it is (NARM_SERVICE_SPAWN_BACKGROUND).
  bool spawn_background;
  int32_t spawn_result;
  char name[64];
};

static const uint32_t NARM_ARENA_MAX_ALLOCATIONS = NARM_MAX_PROCESSES * 6u;

struct NativeArenaAllocation
{
  uintptr_t start;
  uint32_t bytes;
  bool used;
};

struct NativeArena
{
  uint8_t *base;
  uint32_t bytes;
  NativeArenaAllocation allocations[NARM_ARENA_MAX_ALLOCATIONS];
};

// These ordinary globals reserve NARM capacity at firmware link time while
// allowing the Arduino core to keep generating the linker script. Program
// text, data, heap and stacks are suballocated from these private pools;
// the general firmware malloc/pmalloc heaps can never consume them.
PSRAM __attribute__((aligned(4096)))
uint8_t narm_psram_storage[NARM_PSRAM_ARENA_BYTES];

// The MPU granule is all these two need (aligned_native_allocate() aligns each
// allocation). A coarser alignment only leaves an unused gap in SRAM.
alignas(NARM_MPU_GRANULE) uint8_t narm_sram_storage[NARM_SRAM_ARENA_BYTES];

alignas(NARM_MPU_GRANULE) uint8_t narm_fast_sram_storage[NARM_FAST_SRAM_BYTES != 0u ? NARM_FAST_SRAM_BYTES : 1u];

NativeArena narm_psram_arena = {
  narm_psram_storage,
  NARM_PSRAM_ARENA_BYTES,
  {}
};

NativeArena narm_sram_arena = {
  narm_sram_storage,
  NARM_SRAM_ARENA_BYTES,
  {}
};

NativeArena narm_fast_sram_arena = {
  narm_fast_sram_storage,
  NARM_FAST_SRAM_BYTES,
  {}
};

PSRAM NativeProcess processes[NARM_MAX_PROCESSES];
// A process's audio mixer slot is its index in processes[].
uint8_t audio_slot(const NativeProcess &process)
{
  return (uint8_t)(&process - processes);
}
// Per-process pages in internal SRAM. process_shared[i] is mapped read-only
// into process i; process_arch[i] is firmware-only saved register state that
// the context-switch handlers touch on every switch.
NativeProcessShared process_shared[NARM_MAX_PROCESSES];
NativeArchContext process_arch[NARM_MAX_PROCESSES];

// Always inlined: the SRAM-resident service path must not call into flash.
inline __attribute__((always_inline)) NativeArchContext &arch_of(NativeProcess &process)
{
  return process_arch[&process - processes];
}

inline __attribute__((always_inline)) const NativeArchContext &arch_of(const NativeProcess &process)
{
  return process_arch[&process - processes];
}

inline uint32_t &control_flags_of(NativeProcess &process);
// Control words are shared between the keyboard core, the timer ISR, and
// generated native code. Keep their atomic read/modify/write operations in
// internal SRAM, independently of the larger process records in PSRAM.
uint32_t process_control_flags[NARM_MAX_PROCESSES] = {};

inline __attribute__((always_inline)) uint32_t &control_flags_of(NativeProcess &process)
{
  return process_control_flags[&process - processes];
}
uint32_t *volatile scheduler_active_control_flags = nullptr;
bool process_table_initialized = false;
NarmStatus last_status = NARM_OK;
int32_t last_exit_status = 0;
NativeProcess *volatile active_process = nullptr;
NativeProcess *volatile focused_process = nullptr;
uint32_t scheduler_focused_pid = 0u;
bool terminal_has_focus = true;
uint32_t scheduler_cursor = 0;
uint8_t foreground_budget = 0;
repeating_timer_t scheduler_timer;
bool scheduler_timer_started = false;
bool scheduler_initialized = false;
bool scheduler_selftest_passed = false;
bool memory_trace_enabled = false;
uint32_t core1_progress_stage = 0u;
uint32_t core1_progress_loops = 0u;
uint32_t core1_progress_last_ms = 0u;
uint32_t core1_min_stack_free = UINT32_MAX;
uint32_t memory_trace_deadline_ms = 0u;
volatile uintptr_t scheduler_lowest_hardware_psp = UINTPTR_MAX;
volatile uintptr_t scheduler_stack_begin = 0u;
volatile uintptr_t scheduler_stack_end = 0u;
volatile uint32_t scheduler_timer_ticks = 0u;
volatile uint32_t scheduler_timer_core = 0xffffffffu;
uint32_t scheduler_timeslices = 0u;
uint32_t scheduler_yields = 0u;
uint32_t scheduler_commands_applied = 0u;
uint32_t scheduler_command_requests[3] = {};
critical_section_t scheduler_command_lock;
uint32_t scheduler_close_requested_pid = 0u;
uint32_t scheduler_mode_requested_pid = 0u;
volatile int32_t scheduler_doorbell = -1;
uint32_t scheduler_focus_steps = 0u;
static const uint32_t SCHEDULER_COMMAND_TOGGLE_MODE = 1u << 1;
static const uint32_t SCHEDULER_COMMAND_CLOSE_FOCUSED = 1u << 2;
static const uint32_t SCHEDULER_COMMAND_VOLUME = 1u << 3;
// Net Alt+F6 minus Alt+F5 presses since the scheduler last looked.
int32_t scheduler_volume_steps = 0;
uint64_t terminal_background_due_us = 0u;
bool focus_switch_pending = false;
uint32_t focus_switch_deadline_ms = 0u;
constexpr uint32_t FOCUS_BOUNDARY_GRACE_MS = 250u;

extern "C"
{
volatile NativeArchContext *narm_arch_current_context = nullptr;
volatile uint32_t narm_arch_firmware_exc_return = 0xfffffff9u;
volatile uint32_t narm_arch_firmware_control = 0u;
volatile uint32_t narm_arch_switch_reason = NARM_ARCH_SWITCH_NONE;
volatile NativeArchFaultInfo narm_arch_fault_info = {};
// Core 1 publishes commands here. Core 0 applies them only after a native
// timeslice or a cooperative service-entry checkpoint has returned safely.
volatile uint32_t narm_arch_scheduler_commands = 0u;
}

uintptr_t align_up(uintptr_t value, uint32_t alignment)
{
  return (value + alignment - 1u) & ~(uintptr_t)(alignment - 1u);
}

uint32_t native_arena_free_bytes(const NativeArena &arena)
{
  uint32_t used = 0;
  for (uint32_t i = 0; i < NARM_ARENA_MAX_ALLOCATIONS; ++i)
  {
    if (arena.allocations[i].used)
    {
      used += arena.allocations[i].bytes;
    }
  }
  return used <= arena.bytes ? arena.bytes - used : 0u;
}

// The allocator needs a free descriptor as well as one MPU-aligned hole.
// Walk the unsorted records in address order without a scratch array.
uint32_t native_arena_largest_free(const NativeArena &arena)
{
  const uintptr_t end = (uintptr_t)arena.base + arena.bytes;
  uintptr_t cursor = align_up((uintptr_t)arena.base, NARM_MPU_GRANULE);
  uint32_t largest = 0;
  bool has_record = false;
  while (cursor < end)
  {
    uintptr_t next = end, after = end;
    for (const NativeArenaAllocation &record : arena.allocations)
    {
      if (!record.used) { has_record = true; continue; }
      if (record.start >= cursor && record.start < next)
      {
        next = record.start;
        after = record.start + record.bytes;
      }
    }
    const uint32_t bytes = (uint32_t)(next - cursor) & ~(NARM_MPU_GRANULE - 1u);
    if (bytes > largest) largest = bytes;
    cursor = align_up(after, NARM_MPU_GRANULE);
  }
  return has_record ? largest : 0u;
}

uint32_t native_arena_total_free_bytes()
{
  return native_arena_free_bytes(narm_psram_arena) +
         native_arena_free_bytes(narm_sram_arena) +
         native_arena_free_bytes(narm_fast_sram_arena);
}

void *native_arena_allocate(NativeArena &arena,
                            uint32_t bytes,
                            uint32_t alignment)
{
  NativeArenaAllocation *record = nullptr;
  for (uint32_t i = 0; i < NARM_ARENA_MAX_ALLOCATIONS; ++i)
  {
    if (!arena.allocations[i].used)
    {
      record = &arena.allocations[i];
      break;
    }
  }
  if (!record)
  {
    return nullptr;
  }

  const uintptr_t arena_begin = (uintptr_t)arena.base;
  const uintptr_t arena_end = arena_begin + arena.bytes;
  uintptr_t candidate = align_up(arena_begin, alignment);

  while (candidate <= arena_end && bytes <= arena_end - candidate)
  {
    bool overlaps = false;
    uintptr_t next_candidate = candidate;
    const uintptr_t candidate_end = candidate + bytes;

    for (uint32_t i = 0; i < NARM_ARENA_MAX_ALLOCATIONS; ++i)
    {
      const NativeArenaAllocation &active = arena.allocations[i];
      if (!active.used)
      {
        continue;
      }

      const uintptr_t active_end = active.start + active.bytes;
      if (candidate < active_end && active.start < candidate_end)
      {
        overlaps = true;
        const uintptr_t after_active = align_up(active_end, alignment);
        if (after_active > next_candidate)
        {
          next_candidate = after_active;
        }
      }
    }

    if (!overlaps)
    {
      record->start = candidate;
      record->bytes = bytes;
      record->used = true;
      return (void *)candidate;
    }

    if (next_candidate <= candidate)
    {
      return nullptr;
    }
    candidate = next_candidate;
  }

  return nullptr;
}

bool native_arena_release(NativeArena &arena, void *address)
{
  if (!address)
  {
    return true;
  }

  const uintptr_t target = (uintptr_t)address;
  for (uint32_t i = 0; i < NARM_ARENA_MAX_ALLOCATIONS; ++i)
  {
    NativeArenaAllocation &record = arena.allocations[i];
    if (record.used && record.start == target)
    {
      record.start = 0;
      record.bytes = 0;
      record.used = false;
      return true;
    }
  }
  return false;
}

void release_allocation(NativeAllocation &allocation)
{
  if (allocation.arena) native_arena_release(*allocation.arena, allocation.raw);
  allocation = {};
}

void release_process(NativeProcess &process)
{
  // Returns once Core 1 can no longer read the table or its samples.
  audio_set_table(audio_slot(process), nullptr, 0u, nullptr, 0u);
  mouse_input_release(process.pid);
  file_io_close_all(process.pid);
  release_allocation(process.stack);
  release_allocation(process.data);
  release_allocation(process.fast_data);
  release_allocation(process.flash_block);
  release_allocation(process.psram_code);
  release_allocation(process.sram_code);
  __atomic_store_n(&process_control_flags[&process - processes], 0u,
                   __ATOMIC_RELEASE);
  // The scheduler unloads a process's MPU regions before it can be released,
  // so its read-only context page is writable again here.
  memset(&process_shared[&process - processes], 0, sizeof(NativeProcessShared));
  memset(&arch_of(process), 0, sizeof(NativeArchContext));
  uint32_t generation = process.generation;
  memset(&process, 0, sizeof(process));
  process.generation = generation;
  process.state = NATIVE_PROCESS_EMPTY;
}

// Allocates from preferred_arena, or from PSRAM when it is null. With
// psram_fallback, a full preferred arena falls back to PSRAM.
bool aligned_native_allocate(uint32_t bytes,
                             uint32_t alignment,
                             NativeArena *preferred_arena,
                             NativeAllocation &allocation,
                             bool psram_fallback = true)
{
  allocation = {};

  if (bytes == 0)
  {
    return true;
  }
  // Every allocation starts and ends on a 32-byte MPU granule, so a region
  // covering it can never expose a neighbouring allocation.
  if (alignment < NARM_MPU_GRANULE)
  {
    alignment = NARM_MPU_GRANULE;
  }
  if ((alignment & (alignment - 1u)) != 0 || alignment > 4096u ||
      bytes > UINT32_MAX - (alignment - 1u) ||
      bytes > UINT32_MAX - (NARM_MPU_GRANULE - 1u))
  {
    return false;
  }
  const uint32_t region_bytes = (uint32_t)align_up(bytes, NARM_MPU_GRANULE);

  NativeArena *arena = preferred_arena;
  void *raw = arena ? native_arena_allocate(*arena, region_bytes, alignment) : nullptr;
  if (!raw)
  {
    if (arena && !psram_fallback) return false;
    arena = &narm_psram_arena;
    raw = native_arena_allocate(*arena, region_bytes, alignment);
    if (!raw) return false;
  }

  allocation.raw = raw;
  allocation.aligned = (uint8_t *)raw;
  allocation.bytes = bytes;
  allocation.region_bytes = region_bytes;
  allocation.arena = arena;
  return true;
}

bool allocation_in_sram(const NativeAllocation &allocation)
{
  return allocation.arena && allocation.arena != &narm_psram_arena;
}

void initialize_process_table()
{
  if (!process_table_initialized)
  {
    // .psram is NOLOAD: it can contain arbitrary bytes on cold boot and
    // records from the previous run after a watchdog/reset. Clear it before
    // the scheduler or diagnostics can inspect tasks, even at the terminal.
    memset(processes, 0, sizeof(processes));
    process_table_initialized = true;
  }
}

NativeProcess *claim_process()
{
  initialize_process_table();
  for (uint32_t i = 0; i < NARM_MAX_PROCESSES; ++i)
  {
    if (processes[i].state == NATIVE_PROCESS_EMPTY)
    {
      __atomic_store_n(&process_control_flags[i], 0u, __ATOMIC_RELEASE);
      ++processes[i].generation;
      if (processes[i].generation == 0)
      {
        processes[i].generation = 1;
      }
      processes[i].pid = (processes[i].generation << 8) | (i + 1u);
      processes[i].selected_mode = NARM_RUN_MODE_AUTO;
      processes[i].default_mode = NARM_RUN_MODE_FOREGROUND;
      processes[i].program_volume_percent = 100u;
      audio_set_table(i, nullptr, 0u, nullptr, 0u);
      audio_set_table_volume(i, AUDIO_TABLE_VOLUME_UNITY);
      audio_set_table_paused(i, false);
      processes[i].state = NATIVE_PROCESS_LOADING;
      return &processes[i];
    }
  }
  return nullptr;
}

NativeRunMode effective_mode(const NativeProcess &process)
{
  return process.selected_mode == NARM_RUN_MODE_AUTO
           ? process.default_mode
           : process.selected_mode;
}

// A foreground-only program's voices pause while it is unfocused.
void update_process_audio_pause(NativeProcess &process)
{
  const bool unfocused = !process.focused &&
                         effective_mode(process) == NARM_RUN_MODE_FOREGROUND;
  audio_set_table_paused(audio_slot(process), unfocused);
}

// Push the program's volume to its mixer slot.
void apply_process_volume(NativeProcess &process)
{
  audio_set_table_volume(audio_slot(process), (float)process.program_volume_percent * 0.01f);
}

void push_system_event(NativeProcess &process, NativeSystemEvent event)
{
  if (event == NARM_EVENT_CLOSE_REQUESTED)
  {
    process.close_event_pending = true;
    return;
  }
  // A suspended app cannot observe focus changes. Deliver the latest one
  // first, so a single poll before drawing sees that its GPU state is stale.
  if (event == NARM_EVENT_FOCUS_GAINED || event == NARM_EVENT_FOCUS_LOST)
  {
    process.focus_event = event;
    return;
  }
  const uint8_t next = (uint8_t)((process.system_event_write + 1u) & 7u);
  if (next == process.system_event_read)
  {
    process.system_event_read = (uint8_t)((process.system_event_read + 1u) & 7u);
  }
  process.system_events[process.system_event_write] = (uint32_t)event;
  process.system_event_write = next;
}

SRAM_HOT(narm_pop_system_event) uint32_t pop_system_event(NativeProcess &process)
{
  if (process.close_event_pending)
  {
    process.close_event_pending = false;
    return NARM_EVENT_CLOSE_REQUESTED;
  }
  if (process.focus_event != NARM_EVENT_NONE)
  {
    const NativeSystemEvent event = process.focus_event;
    process.focus_event = NARM_EVENT_NONE;
    return event;
  }
  if (process.system_event_read == process.system_event_write)
    return NARM_EVENT_NONE;
  const uint32_t event = process.system_events[process.system_event_read];
  process.system_event_read = (uint8_t)((process.system_event_read + 1u) & 7u);
  return event;
}

bool service_supported(void *, uint32_t service_id, uint16_t minimum_version)
{
  // Images built for audio interface 1.x no longer load.
  if (service_id == NARM_INTERFACE_AUDIO)
    return minimum_version == NARM_AUDIO_INTERFACE_MAJOR;
  // Nor do images that send the draw records of GPU interface 1.x.
  if (service_id == NARM_INTERFACE_GPU)
    return minimum_version == NARM_GPU_INTERFACE_MAJOR;
  if (minimum_version > 1)
  {
    return false;
  }
  switch (service_id)
  {
    case NARM_SERVICE_YIELD:
    case NARM_SERVICE_MILLIS:
    case NARM_SERVICE_MICROS:
    case NARM_SERVICE_RANDOM_U32:
    case NARM_SERVICE_SLEEP_MS:
    case NARM_SERVICE_CHAIN_EXEC:
    case NARM_SERVICE_SIN_F32:
    case NARM_SERVICE_COS_F32:
    case NARM_SERVICE_GET_PID:
    case NARM_SERVICE_HAS_FOCUS:
    case NARM_SERVICE_GET_RUN_MODE:
    case NARM_SERVICE_GET_EFFECTIVE_RUN_MODE:
    case NARM_SERVICE_POLL_SYSTEM_EVENT:
    case NARM_SERVICE_SPAWN_PROGRAM:
    case NARM_SERVICE_SPAWN_BACKGROUND:
    case NARM_SERVICE_USB_STORAGE_ENABLE:
    case NARM_SERVICE_USB_STORAGE_DISABLE:
    case NARM_SERVICE_USB_STORAGE_STATUS:
    case NARM_SERVICE_GET_PROGRAM_PATH:
    case NARM_SERVICE_NUMERIC:
    case NARM_SERVICE_CODE_WRITE:
    case NARM_INTERFACE_KEYBOARD:
    case NARM_INTERFACE_MOUSE:
    case NARM_INTERFACE_FILE_IO:
      return true;
    default:
      return false;
  }
}

bool allocation_contains_bytes(const NativeAllocation &allocation,
                               const void *address,
                               uint32_t bytes,
                               uint32_t alignment)
{
  if (!allocation.aligned || !address || bytes == 0u ||
      alignment == 0u || (alignment & (alignment - 1u)) != 0u)
  {
    return false;
  }
  const uintptr_t begin = (uintptr_t)address;
  const uintptr_t end = begin + (uintptr_t)bytes;
  const uintptr_t allocation_begin = (uintptr_t)allocation.aligned;
  const uintptr_t allocation_end = allocation_begin + allocation.bytes;
  return (begin & (alignment - 1u)) == 0u && end >= begin &&
         allocation_end >= allocation_begin && begin >= allocation_begin &&
         end <= allocation_end;
}

bool valid_native_context(NativeContextV1 *context);

bool native_readable_valid(NativeContextV1 *context, const void *address,
                           uint32_t bytes, uint32_t alignment);

SRAM_HOT(narm_valid_service_arguments) bool valid_service_arguments(NativeContextV1 *context,
                             const uint32_t *args,
                             uint32_t arg_words)
{
  if (!valid_native_context(context))
  {
    return false;
  }

  if (arg_words == 0) return true;

  if (arg_words > UINT32_MAX / sizeof(uint32_t)) return false;
  NativeProcess *process = (NativeProcess *)context->process_handle;
  const uint32_t bytes = arg_words * sizeof(uint32_t);
  return native_readable_valid(context, args, bytes, alignof(uint32_t));
}

// Services run only from the SVC dispatcher, for the process that is
// scheduled. The context the process passes in r0 is accepted only if it is
// that process's own context page; no field of an untrusted pointer is read.
SRAM_HOT(narm_valid_native_context) bool valid_native_context(NativeContextV1 *context)
{
  NativeProcess *process = __atomic_load_n(&active_process, __ATOMIC_ACQUIRE);
  return context && process && process->shared &&
         context == &process->shared->context;
}

// How the dispatcher continues after the service now executing returns.
enum ServiceDisposition : uint8_t
{
  SERVICE_CONTINUE,   // resume the process at once
  SERVICE_END_SLICE,  // return to the scheduler; resume later
  SERVICE_EXIT        // the process has terminated
};
ServiceDisposition service_disposition = SERVICE_CONTINUE;

void request_end_slice()
{
  if (service_disposition == SERVICE_CONTINUE) service_disposition = SERVICE_END_SLICE;
}

void terminate_native(NativeContextV1 *context, int32_t status)
{
  NativeProcess *process = (NativeProcess *)context->process_handle;
  process->exit_status = status;
  process->exit_requested = true;
  service_disposition = SERVICE_EXIT;
}

SRAM_HOT(narm_has_capability) bool has_capability(const NativeContextV1 *context, uint64_t capability)
{
  if (!context)
  {
    return false;
  }
  uint64_t granted = (uint64_t)context->granted_capabilities_low |
                     ((uint64_t)context->granted_capabilities_high << 32);
  return (granted & capability) == capability;
}

SRAM_HOT(narm_pointer_valid) bool native_pointer_valid(NativeContextV1 *context,
                          const void *address,
                          uint32_t bytes,
                          uint32_t alignment = 4u)
{
  if (!valid_native_context(context) || bytes == 0u) return false;
  NativeProcess *process = (NativeProcess *)context->process_handle;
  // The allocation check keeps the ABI contract (data, fast data or stack).
  // The TTT check makes the MPU itself the final authority: the firmware
  // never touches memory on a process's behalf that the process could not
  // write directly.
  return (allocation_contains_bytes(process->data, address, bytes, alignment) ||
          allocation_contains_bytes(process->fast_data, address, bytes, alignment) ||
          allocation_contains_bytes(process->stack, address, bytes, alignment)) &&
         narm_mpu_user_access(address, bytes, true);
}

// For memory the firmware only reads: also accepts the read-only block, so
// const tables and string literals can be passed to services.
SRAM_HOT(narm_readable_valid) bool native_readable_valid(NativeContextV1 *context,
                                                         const void *address,
                                                         uint32_t bytes,
                                                         uint32_t alignment)
{
  if (!valid_native_context(context) || bytes == 0u) return false;
  NativeProcess *process = (NativeProcess *)context->process_handle;
  return (allocation_contains_bytes(process->data, address, bytes, alignment) ||
          allocation_contains_bytes(process->fast_data, address, bytes, alignment) ||
          allocation_contains_bytes(process->stack, address, bytes, alignment) ||
          allocation_contains_bytes(process->flash_block, address, bytes, alignment)) &&
         narm_mpu_user_access(address, bytes, false);
}

bool native_c_string_valid(NativeContextV1 *context,
                           const char *text,
                           uint32_t maximum_bytes)
{
  if (!valid_native_context(context) || !text || maximum_bytes == 0u)
    return false;
  NativeProcess *process = (NativeProcess *)context->process_handle;
  const NativeAllocation *allocations[] = {&process->data, &process->fast_data, &process->stack,
                                          &process->flash_block};
  const uintptr_t address = (uintptr_t)text;
  for (const NativeAllocation *allocation : allocations)
  {
    const uintptr_t begin = (uintptr_t)allocation->aligned;
    const uintptr_t end = begin + allocation->bytes;
    if (!allocation->aligned || end < begin || address < begin || address >= end)
      continue;
    uint32_t available = (uint32_t)(end - address);
    if (available > maximum_bytes) available = maximum_bytes;
    if (!narm_mpu_user_access(text, available, false)) return false;
    return memchr(text, 0, available) != nullptr;
  }
  return false;
}

bool native_owns_audio(NativeContextV1 *context)
{
  if (!valid_native_context(context) || !has_capability(context, NARM_CAP_AUDIO))
    return false;
  NativeProcess *process = (NativeProcess *)context->process_handle;
  return process->state == NATIVE_PROCESS_RUNNING &&
         __atomic_load_n(&active_process, __ATOMIC_ACQUIRE) == process;
}

SRAM_HOT(narm_owns_gpu) bool native_owns_gpu(NativeContextV1 *context)
{
  NativeProcess *process = (NativeProcess *)context->process_handle;
  return get_core_num() == 0u && process->state == NATIVE_PROCESS_RUNNING &&
         __atomic_load_n(&active_process, __ATOMIC_ACQUIRE) == process &&
         __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) == process;
}

// A service which has not yet sent a command can park its SVC frame. The
// next slice repeats all argument, MPU and focus checks before retrying.
int32_t retry_service(NativeContextV1 *context)
{
  ((NativeProcess *)context->process_handle)->service_retry = true;
  return NARM_SERVICE_ERR_BUSY; // Internal only, no result written until completion.
}

#include "native_gpu_api_impl.h"

const NativeGpuApiV1 native_gpu_api = {
  sizeof(NativeGpuApiV1), NARM_GPU_INTERFACE_MAJOR, 0u, native_gpu_submit
};

bool synchronize_psram_text(uintptr_t address, uint32_t size);

SRAM_HOT(narm_api_invoke) int32_t api_invoke(NativeContextV1 *context,
                   uint32_t service_id,
                   const uint32_t *args,
                   uint32_t arg_words)
{
  if (!valid_service_arguments(context, args, arg_words))
  {
    return NARM_SERVICE_ERR_ARGUMENTS;
  }
  native_fault_checkpoint(NARM_PHASE_INVOKE | service_id);

  switch (service_id)
  {
    case NARM_SERVICE_CODE_WRITE:
    {
      if (arg_words != 3u) return NARM_SERVICE_ERR_ARGUMENTS;
      const NativeProcess &owner = *(NativeProcess *)context->process_handle;
      uint32_t *dest = (uint32_t *)(uintptr_t)args[0];
      const uintptr_t source = args[1];
      const uint32_t bytes = args[2];
      // Only the two private RAM code allocations are mutable. The flash
      // block, including preferred code left in flash, is never eligible.
      const bool in_psram = owner.psram_code.arena == &narm_psram_arena &&
                            allocation_contains_bytes(owner.psram_code, dest, bytes, 4u);
      if (!in_psram && (owner.sram_code.arena != &narm_fast_sram_arena ||
                        !allocation_contains_bytes(owner.sram_code, dest, bytes, 4u)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      if (!native_pointer_valid(context, (const void *)source, bytes, 4u) ||
          !narm_mpu_publish(dest, (const uint32_t *)source, bytes) ||
          (in_psram && !synchronize_psram_text((uintptr_t)dest, bytes)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      return NARM_SERVICE_OK;
    }
    case NARM_SERVICE_YIELD:
      if (arg_words != 0) return NARM_SERVICE_ERR_ARGUMENTS;
      request_end_slice();
      return NARM_SERVICE_OK;
    case NARM_SERVICE_MILLIS:
      if (arg_words != 0) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)millis();
    case NARM_SERVICE_MICROS:
      if (arg_words != 0) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)micros();
    case NARM_SERVICE_RANDOM_U32:
      if (arg_words != 0) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)get_rand_32();
    case NARM_SERVICE_SLEEP_MS:
      if (arg_words != 1 || args[0] > 60000u) return NARM_SERVICE_ERR_ARGUMENTS;
      ((NativeProcess *)context->process_handle)->wake_deadline_ms = millis() + args[0];
      ((NativeProcess *)context->process_handle)->state = NATIVE_PROCESS_WAITING;
      request_end_slice();
      return NARM_SERVICE_OK;
    case NARM_SERVICE_CHAIN_EXEC:
    {
      if (arg_words != 2u || args[1] > 1u ||
          !has_capability(context, NARM_CAP_FILE_IO))
        return NARM_SERVICE_ERR_ARGUMENTS;
      if (usb_storage_active() || native_launch_pending() || screenshot_busy()) return NARM_SERVICE_ERR_BUSY;
      const char *path = (const char *)(uintptr_t)args[0];
      NativeProcess *process = (NativeProcess *)context->process_handle;
      if (!native_c_string_valid(context, path, sizeof(process->launch_path)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      size_t bytes = strnlen(path, sizeof(process->launch_path));
      if (bytes == 0u || bytes >= sizeof(process->launch_path))
        return NARM_SERVICE_ERR_ARGUMENTS;
      memcpy(process->launch_path, path, bytes + 1u);
      process->launch_storage = args[1];
      process->launch_requested = true;
      terminate_native(context, NARM_EXIT_CHAIN_EXEC);
      return NARM_SERVICE_OK;
    }
    case NARM_SERVICE_SPAWN_PROGRAM:
    case NARM_SERVICE_SPAWN_BACKGROUND:
    {
      if (arg_words != 2u || args[1] > 1u)
        return NARM_SERVICE_ERR_ARGUMENTS;
      if (!has_capability(context, NARM_CAP_FILE_IO))
        return NARM_SERVICE_ERR_CAPABILITY;
      if (usb_storage_active() || native_launch_pending() || screenshot_busy()) return NARM_SERVICE_ERR_BUSY;
      NativeProcess *process = (NativeProcess *)context->process_handle;
      const char *path = (const char *)(uintptr_t)args[0];
      if (!native_c_string_valid(context, path, sizeof(process->launch_path)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      const size_t bytes = strnlen(path, sizeof(process->launch_path));
      if (bytes == 0u || bytes >= sizeof(process->launch_path))
        return NARM_SERVICE_ERR_ARGUMENTS;
      memcpy(process->launch_path, path, bytes + 1u);
      process->launch_storage = args[1];
      process->spawn_result = NARM_SERVICE_ERR_BUSY;
      process->spawn_background = service_id == NARM_SERVICE_SPAWN_BACKGROUND;
      process->spawn_requested = true;
      // The dispatcher runs the loader once this service has returned, so no
      // service holds filesystem or graphics resources, and then returns the
      // child's PID (or the error) to the parent.
      request_end_slice();
      return process->spawn_result;
    }
    case NARM_SERVICE_USB_STORAGE_ENABLE:
    {
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      if (!has_capability(context, NARM_CAP_USB_STORAGE))
        return NARM_SERVICE_ERR_CAPABILITY;
      NativeProcess *process = (NativeProcess *)context->process_handle;
      if (__atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) != process)
        return NARM_SERVICE_ERR_BUSY;
      const int32_t result = usb_storage_enable(process->pid);
      if (result == USB_STORAGE_RESULT_OK ||
          result == USB_STORAGE_RESULT_UNCHANGED) return result;
      return result == USB_STORAGE_RESULT_BUSY ||
             result == USB_STORAGE_RESULT_NOT_OWNER
               ? NARM_SERVICE_ERR_BUSY : NARM_SERVICE_ERR_UNKNOWN;
    }
    case NARM_SERVICE_USB_STORAGE_DISABLE:
    {
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      if (!has_capability(context, NARM_CAP_USB_STORAGE))
        return NARM_SERVICE_ERR_CAPABILITY;
      NativeProcess *process = (NativeProcess *)context->process_handle;
      const int32_t result = usb_storage_disable(process->pid);
      if (result == USB_STORAGE_RESULT_OK ||
          result == USB_STORAGE_RESULT_UNCHANGED) return result;
      return result == USB_STORAGE_RESULT_BUSY ||
             result == USB_STORAGE_RESULT_NOT_OWNER
               ? NARM_SERVICE_ERR_BUSY : NARM_SERVICE_ERR_UNKNOWN;
    }
    case NARM_SERVICE_USB_STORAGE_STATUS:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      if (!has_capability(context, NARM_CAP_USB_STORAGE))
        return NARM_SERVICE_ERR_CAPABILITY;
      return (int32_t)usb_storage_status();
    case NARM_SERVICE_NUMERIC:
    {
      if (arg_words != 2u || args[0] >= NARM_NUM_OPERATION_COUNT)
        return NARM_SERVICE_ERR_ARGUMENTS;
      uint32_t *record = (uint32_t *)(uintptr_t)args[1];
      if (!native_pointer_valid(context, record, 6u * sizeof(uint32_t)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      return narm_numeric::execute(args[0], record) ? NARM_SERVICE_OK : NARM_SERVICE_ERR_ARGUMENTS;
    }
    case NARM_SERVICE_SIN_F32:
    case NARM_SERVICE_COS_F32:
    {
      if (arg_words != 1u) return NARM_SERVICE_ERR_ARGUMENTS;
      float input = 0.0f;
      memcpy(&input, &args[0], sizeof(input));
      float output = service_id == NARM_SERVICE_SIN_F32 ? sinf(input) : cosf(input);
      int32_t bits = 0;
      memcpy(&bits, &output, sizeof(bits));
      return bits;
    }
    case NARM_SERVICE_GET_PID:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)((NativeProcess *)context->process_handle)->pid;
    case NARM_SERVICE_GET_PROGRAM_PATH:
    {
      if (arg_words != 3u) return NARM_SERVICE_ERR_ARGUMENTS;
      char *out = (char *)(uintptr_t)args[0];
      const uint32_t capacity = args[1];
      uint32_t *storage_out = (uint32_t *)(uintptr_t)args[2];
      if (!native_pointer_valid(context, out, capacity, 1u) ||
          !native_pointer_valid(context, storage_out, sizeof(*storage_out)))
        return NARM_SERVICE_ERR_ARGUMENTS;

      const NativeProcess &process = *(NativeProcess *)context->process_handle;
      const size_t bytes = strnlen(process.program_path, sizeof(process.program_path));
      if (bytes == 0u || bytes == sizeof(process.program_path))
        return NARM_SERVICE_ERR_UNKNOWN;
      if (bytes >= capacity)
        return NARM_SERVICE_ERR_ARGUMENTS;

      const uintptr_t out_address = (uintptr_t)out;
      const uintptr_t storage_address = (uintptr_t)storage_out;
      if (out_address < storage_address + sizeof(*storage_out) &&
          storage_address < out_address + bytes + 1u)
        return NARM_SERVICE_ERR_ARGUMENTS;

      memcpy(out, process.program_path, bytes + 1u);
      *storage_out = process.program_storage;
      return (int32_t)bytes;
    }
    case NARM_SERVICE_HAS_FOCUS:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      return __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) ==
             (NativeProcess *)context->process_handle;
    case NARM_SERVICE_GET_RUN_MODE:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)((NativeProcess *)context->process_handle)->selected_mode;
    case NARM_SERVICE_GET_EFFECTIVE_RUN_MODE:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)effective_mode(*(NativeProcess *)context->process_handle);
    case NARM_SERVICE_POLL_SYSTEM_EVENT:
      if (arg_words != 0u) return NARM_SERVICE_ERR_ARGUMENTS;
      return (int32_t)pop_system_event(*(NativeProcess *)context->process_handle);
    default:
      return NARM_SERVICE_ERR_UNKNOWN;
  }
}

int32_t native_keyboard_key_down(NativeContextV1 *context, uint32_t key)
{
  if (!valid_native_context(context) || key > 0xffu)
    return NARM_SERVICE_ERR_ARGUMENTS;
  if (!has_capability(context, NARM_CAP_KEYBOARD))
    return NARM_SERVICE_ERR_CAPABILITY;
  if (__atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) !=
      (NativeProcess *)context->process_handle) return 0;
  return keyboard_key_down((uint16_t)key) ? 1 : 0;
}

int32_t native_keyboard_ps2_key_down(NativeContextV1 *context,
                                     uint32_t scan_code,
                                     uint32_t extended)
{
  if (!valid_native_context(context) || scan_code > 0xffu || extended > 1u)
    return NARM_SERVICE_ERR_ARGUMENTS;
  if (!has_capability(context, NARM_CAP_KEYBOARD))
    return NARM_SERVICE_ERR_CAPABILITY;
  if (__atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) !=
      (NativeProcess *)context->process_handle) return 0;
  return keyboard_ps2_key_down((uint8_t)scan_code, extended != 0u) ? 1 : 0;
}

int32_t native_keyboard_poll_event(NativeContextV1 *context,
                                   NativeKeyboardEventV1 *event)
{
  if (!valid_service_arguments(context, (const uint32_t *)event,
                               sizeof(*event) / sizeof(uint32_t)))
    return NARM_SERVICE_ERR_ARGUMENTS;
  if (!has_capability(context, NARM_CAP_KEYBOARD))
    return NARM_SERVICE_ERR_CAPABILITY;
  if (__atomic_load_n(&focused_process, __ATOMIC_ACQUIRE) !=
      (NativeProcess *)context->process_handle) return 0;

  KeyboardEvent source = {};
  if (!keyboard_poll_event(KEYBOARD_FOCUS_NARM, source)) return 0;
  event->key = source.key;
  event->action = source.action;
  event->modifiers = source.modifiers;
  event->character = source.character;
  event->physical_code = source.physical_code;
  event->reserved = 0;
  return 1;
}

uint32_t native_keyboard_dropped_events(NativeContextV1 *context)
{
  if (!valid_native_context(context)) return 0;
  if (!has_capability(context, NARM_CAP_KEYBOARD)) return 0;
  return keyboard_dropped_events();
}

const NativeKeyboardApiV1 native_keyboard_api = {
  sizeof(NativeKeyboardApiV1),
  1,
  1,
  native_keyboard_key_down,
  native_keyboard_poll_event,
  native_keyboard_dropped_events,
  native_keyboard_ps2_key_down
};

#include "native_mouse_api_impl.h"

uint32_t native_audio_status(NativeContextV1 *context)
{
  if (!valid_native_context(context) || !has_capability(context, NARM_CAP_AUDIO)) return 0u;
  uint32_t status = 0u;
  if (audio_runtime_ready()) status |= NARM_AUDIO_RUNTIME_READY;
  if (audio_output_ready()) status |= NARM_AUDIO_OUTPUT_READY;
  return status;
}

// Registers the program's voice table (count 0 unregisters). The table must
// lie in the program's data or fast data; its samples may be anywhere in its
// text, data or fast data, which the mixer checks at every block.
int32_t native_audio_voices(NativeContextV1 *context, NativeAudioVoiceV2 *table, uint32_t count)
{
  if (!valid_native_context(context)) return NARM_SERVICE_ERR_ARGUMENTS;
  native_fault_checkpoint(NARM_PHASE_AUDIO_API | count);
  if (!has_capability(context, NARM_CAP_AUDIO)) return NARM_SERVICE_ERR_CAPABILITY;
  if (!native_owns_audio(context)) return NARM_SERVICE_ERR_BUSY;
  NativeProcess &process = *(NativeProcess *)context->process_handle;
  const uint8_t slot = audio_slot(process);
  if (count == 0u)
  {
    audio_set_table(slot, nullptr, 0u, nullptr, 0u);
    process.audio_registered = false;
    return NARM_SERVICE_OK;
  }
  const uint32_t bytes = count * (uint32_t)sizeof(NativeAudioVoiceV2);
  if (count > NARM_AUDIO_MAX_VOICES ||
      !(allocation_contains_bytes(process.data, table, bytes, alignof(uint32_t)) ||
        allocation_contains_bytes(process.fast_data, table, bytes, alignof(uint32_t))) ||
      !narm_mpu_user_access(table, bytes, true))
    return NARM_SERVICE_ERR_ARGUMENTS;
  AudioMemoryRange ranges[AUDIO_TABLE_RANGES];
  uint32_t range_count = 0u;
  const NativeAllocation *sources[AUDIO_TABLE_RANGES] = {&process.flash_block, &process.data,
                                                         &process.fast_data};
  for (const NativeAllocation *allocation : sources)
  {
    if (!allocation->aligned || allocation->bytes == 0u) continue;
    ranges[range_count].begin = (uint32_t)(uintptr_t)allocation->aligned;
    ranges[range_count].end = (uint32_t)(uintptr_t)allocation->aligned + allocation->bytes;
    ++range_count;
  }
  apply_process_volume(process);
  update_process_audio_pause(process);
  audio_set_table(slot, table, count, ranges, range_count);
  process.audio_registered = true;
  return NARM_SERVICE_OK;
}

uint32_t native_audio_underruns(NativeContextV1 *context)
{
  if (!valid_native_context(context) || !has_capability(context, NARM_CAP_AUDIO)) return 0u;
  return audio_output_underflow_count();
}

const NativeAudioApiV2 native_audio_api = {
  sizeof(NativeAudioApiV2),
  NARM_AUDIO_INTERFACE_MAJOR,
  0,
  native_audio_status,
  native_audio_voices,
  native_audio_underruns
};

int32_t native_file_submit(NativeContextV1 *context,
                           uint32_t command,
                           const uint32_t *args,
                           uint32_t arg_words)
{
  if (!valid_service_arguments(context, args, arg_words))
    return NARM_SERVICE_ERR_ARGUMENTS;
  native_fault_checkpoint(NARM_PHASE_FILE | command);
  if (!has_capability(context, NARM_CAP_FILE_IO))
    return NARM_SERVICE_ERR_CAPABILITY;

  // The screenshot owns an open SD writer. All file commands except SIZE
  // put their storage selector last; open files are always on SD. Flash calls
  // may proceed as usual.
  if (screenshot_busy() && arg_words &&
      (command >= NARM_FILE_OPEN ||
       args[command == NARM_FILE_SIZE && arg_words == 3u ? 1u : arg_words - 1u] == FILE_IO_SD))
    return retry_service(context);

  const uint32_t context_pid = ((NativeProcess *)context->process_handle)->pid;
  auto path_argument = [&](uint32_t word) -> const char * {
    if (word >= arg_words) return nullptr;
    const char *path = (const char *)(uintptr_t)args[word];
    return native_c_string_valid(context, path, 256u) ? path : nullptr;
  };

  switch (command)
  {
    case NARM_FILE_MOUNT:
      if (arg_words != 1u) return NARM_SERVICE_ERR_ARGUMENTS;
      return file_io_mount(args[0]) ? 1 : 0;
    case NARM_FILE_EXISTS:
    case NARM_FILE_CREATE:
    case NARM_FILE_REMOVE:
    case NARM_FILE_MKDIR:
    case NARM_FILE_RMDIR:
    {
      if (arg_words != 2u) return NARM_SERVICE_ERR_ARGUMENTS;
      const char *path = path_argument(0u);
      if (!path) return NARM_SERVICE_ERR_ARGUMENTS;
      if (command == NARM_FILE_EXISTS) return file_io_exists(args[1], path) ? 1 : 0;
      if (command == NARM_FILE_CREATE) return file_io_create(args[1], path) ? 1 : 0;
      if (command == NARM_FILE_REMOVE) return file_io_remove(args[1], path) ? 1 : 0;
      if (command == NARM_FILE_MKDIR) return file_io_mkdir(args[1], path) ? 1 : 0;
      return file_io_rmdir(args[1], path) ? 1 : 0;
    }
    case NARM_FILE_RENAME:
    {
      if (arg_words != 3u) return NARM_SERVICE_ERR_ARGUMENTS;
      const char *from = path_argument(0u);
      const char *to = path_argument(1u);
      if (!from || !to) return NARM_SERVICE_ERR_ARGUMENTS;
      return file_io_rename(args[2], from, to) ? 1 : 0;
    }
    case NARM_FILE_SIZE:
    {
      if (arg_words != 3u) return NARM_SERVICE_ERR_ARGUMENTS;
      const char *path = path_argument(0u);
      uint32_t *size_out = (uint32_t *)(uintptr_t)args[2];
      if (!path || !native_pointer_valid(context, size_out, sizeof(*size_out)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      uint32_t size = 0u;
      const int32_t result = file_io_size(args[1], path, size);
      if (result == 0) *size_out = size;
      return result;
    }
    case NARM_FILE_READ_AT:
    case NARM_FILE_WRITE_AT:
    {
      if (arg_words != 5u) return NARM_SERVICE_ERR_ARGUMENTS;
      const char *path = path_argument(0u);
      void *buffer = (void *)(uintptr_t)args[1];
      if (!path || (args[3] != 0u &&
                    !(command == NARM_FILE_READ_AT
                        ? native_pointer_valid(context, buffer, args[3], 1u)
                        : native_readable_valid(context, buffer, args[3], 1u))))
        return NARM_SERVICE_ERR_ARGUMENTS;
      if (command == NARM_FILE_READ_AT)
        return file_io_read_at(args[4], path, args[2], buffer, args[3]);
      return file_io_write_at(args[4], path, args[2], buffer, args[3]);
    }
    case NARM_FILE_DIR_ENTRY:
    {
      if (arg_words != 7u || args[3] > 4096u)
        return NARM_SERVICE_ERR_ARGUMENTS;
      const char *path = path_argument(0u);
      char *name = (char *)(uintptr_t)args[2];
      uint32_t *name_length = (uint32_t *)(uintptr_t)args[4];
      uint32_t *type = (uint32_t *)(uintptr_t)args[5];
      if (!path || (args[3] != 0u &&
                    !native_pointer_valid(context, name, args[3], 1u)) ||
          !native_pointer_valid(context, name_length, sizeof(*name_length)) ||
          !native_pointer_valid(context, type, sizeof(*type)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      uint32_t length_value = 0u;
      uint32_t type_value = 0u;
      const int32_t result = file_io_dir_entry(args[6], path, args[1], name,
                                               args[3], length_value, type_value);
      *name_length = length_value;
      *type = type_value;
      return result;
    }
    case NARM_FILE_OPEN:
    {
      if (arg_words != 3u) return NARM_SERVICE_ERR_ARGUMENTS;
      const char *path = path_argument(0u);
      if (!path) return NARM_SERVICE_ERR_ARGUMENTS;
      return file_io_open(context_pid, path, args[1], args[2]);
    }
    case NARM_FILE_READ:
    case NARM_FILE_WRITE:
    {
      if (arg_words != 4u) return NARM_SERVICE_ERR_ARGUMENTS;
      void *buffer = (void *)(uintptr_t)args[1];
      if (args[3] != 0u &&
          !(command == NARM_FILE_READ
              ? native_pointer_valid(context, buffer, args[3], 1u)
              : native_readable_valid(context, buffer, args[3], 1u)))
        return NARM_SERVICE_ERR_ARGUMENTS;
      if (command == NARM_FILE_READ)
        return file_io_read(context_pid, (int32_t)args[0], buffer, args[2], args[3]);
      return file_io_write(context_pid, (int32_t)args[0], buffer, args[2], args[3]);
    }
    case NARM_FILE_SYNC:
    case NARM_FILE_CLOSE:
      if (arg_words != 1u) return NARM_SERVICE_ERR_ARGUMENTS;
      return command == NARM_FILE_SYNC ? file_io_sync(context_pid, (int32_t)args[0])
                                       : file_io_close(context_pid, (int32_t)args[0]);
    default:
      return NARM_SERVICE_ERR_UNKNOWN;
  }
}

const NativeFileApiV1 native_file_api = {
  sizeof(NativeFileApiV1),
  1,
  1,
  native_file_submit
};

const void *api_get_interface(NativeContextV1 *context,
                              uint32_t interface_id,
                              uint16_t interface_major,
                              uint16_t minimum_minor)
{
  if (!valid_native_context(context))
  {
    return nullptr;
  }
  if (interface_id == NARM_INTERFACE_KEYBOARD)
  {
    if (interface_major != native_keyboard_api.interface_major ||
        minimum_minor > native_keyboard_api.interface_minor ||
        !has_capability(context, NARM_CAP_KEYBOARD))
      return nullptr;
    return &native_keyboard_api;
  }
  if (interface_id == NARM_INTERFACE_MOUSE)
  {
    if(interface_major != native_mouse_api.interface_major ||
       minimum_minor > native_mouse_api.interface_minor ||
       !has_capability(context, NARM_CAP_MOUSE)) return nullptr;
    return &native_mouse_api;
  }
  if (interface_id == NARM_INTERFACE_AUDIO)
  {
    if (interface_major != native_audio_api.interface_major ||
        minimum_minor > native_audio_api.interface_minor ||
        !has_capability(context, NARM_CAP_AUDIO))
      return nullptr;
    return &native_audio_api;
  }
  if (interface_id == NARM_INTERFACE_FILE_IO)
  {
    if (interface_major != native_file_api.interface_major ||
        minimum_minor > native_file_api.interface_minor ||
        !has_capability(context, NARM_CAP_FILE_IO))
      return nullptr;
    return &native_file_api;
  }
  if (interface_id == NARM_INTERFACE_GPU)
  {
    if (interface_major != native_gpu_api.interface_major ||
        minimum_minor > native_gpu_api.interface_minor ||
        !has_capability(context, NARM_CAP_GPU))
      return nullptr;
    return &native_gpu_api;
  }
  return nullptr;
}

void api_yield(NativeContextV1 *context, uint32_t)
{
  if (!valid_native_context(context)) return;
  request_end_slice();
}

void api_exit(NativeContextV1 *context, int32_t status)
{
  if (!valid_native_context(context))
  {
    return;
  }
  terminate_native(context, status);
}

const NativeApiV1 native_api = {
  sizeof(NativeApiV1),
  NARM_API_MAJOR,
  NARM_API_MINOR,
  (uint32_t)(NARM_CAP_KEYBOARD | NARM_CAP_AUDIO |
             NARM_CAP_FILE_IO | NARM_CAP_USB_STORAGE | NARM_CAP_MOUSE | NARM_CAP_GPU),
  0,
  api_invoke,
  api_yield,
  api_exit,
  api_get_interface
};

bool copy_from_reader(const NarmReader &reader,
                      uint32_t file_offset,
                      uint8_t *destination,
                      uint32_t bytes)
{
  uint8_t buffer[512];
  uint32_t copied = 0;
  while (copied < bytes)
  {
    uint32_t remaining = bytes - copied;
    uint32_t chunk = remaining < sizeof(buffer) ? remaining : (uint32_t)sizeof(buffer);
    if (!narm_read_exact(reader, file_offset + copied, buffer, chunk))
    {
      return false;
    }
    memcpy(destination + copied, buffer, chunk);
    copied += chunk;
  }
  return true;
}

bool apply_relocations(const NarmReader &reader, NativeProcess &process)
{
  for (uint32_t i = 0; i < process.image.reloc_count; ++i)
  {
    NarmRelocation relocation = {};
    if (narm_read_relocation(reader, process.image, i, relocation) != NARM_OK)
    {
      return false;
    }
    // The store patched the read-only data when it installed the block.
    if (relocation.patch_section == NARM_SECTION_RODATA) continue;
    // narm_validate_image checked both sections and both offsets.
    // An omitted optional section has no addresses, including its end.
    const uint8_t *base = process.section_base[relocation.target_section];
    uint32_t value = 0;
    if (base)
    {
      value = (uint32_t)(uintptr_t)(base + relocation.target_addend);
      if (relocation.kind == NARM_RELOC_THUMB_FUNC) value |= 1u;
    }
    memcpy(process.section_base[relocation.patch_section] + relocation.patch_offset,
           &value, sizeof(value));
  }
  return true;
}

bool synchronize_executable_text(const NativeAllocation &text)
{
  if (text.bytes == 0) return true;
  if (!text.aligned) return false;
  if (allocation_in_sram(text))
  {
    __dsb();
    __isb();
    return true;
  }

  return synchronize_psram_text((uintptr_t)text.aligned, text.bytes);
}

// Synchronize loaded and republished code identically. A partial cache
// line may also contain live bytes of a neighbouring function.
bool synchronize_psram_text(uintptr_t address, uint32_t size)
{
  uintptr_t start = address & ~(NARM_XIP_CACHE_LINE_SIZE - 1u);
  uintptr_t end_unaligned = address + size;
  uintptr_t end = (end_unaligned + NARM_XIP_CACHE_LINE_SIZE - 1u) &
                  ~(NARM_XIP_CACHE_LINE_SIZE - 1u);
  if (start < XIP_BASE || end > XIP_END || end < start)
  {
    return false;
  }

  uintptr_t offset = start - XIP_BASE;
  uintptr_t bytes = end - start;
  narm_xip_cache_maintain(offset, bytes, NARM_XIP_CACHE_CLEAN_BY_ADDRESS);
  narm_xip_cache_maintain(offset, bytes, NARM_XIP_CACHE_INVALIDATE_BY_ADDRESS);
  return true;
}

void print_largest_free_spans()
{
  Serial.print(" NATIVE_PSRAM_LARGEST="); Serial.print(native_arena_largest_free(narm_psram_arena));
  Serial.print(" NATIVE_SRAM_LARGEST="); Serial.print(native_arena_largest_free(narm_sram_arena));
  Serial.print(" FAST_SRAM_LARGEST="); Serial.println(native_arena_largest_free(narm_fast_sram_arena));
}

void print_failure(const char *stage,
                   NarmStatus status,
                   const NarmDiagnostic &diagnostic,
                   uint32_t requested_bytes)
{
  Serial.print("\nNARM ");
  Serial.print(stage);
  Serial.print(" FAILED: ");
  Serial.print(narm_status_string(status));
  Serial.print(" (");
  Serial.print((int32_t)status);
  Serial.print(") FIELD=0x");
  Serial.print(diagnostic.field_offset, HEX);
  Serial.print(" DETAIL=");
  Serial.print(diagnostic.detail);
  Serial.print(" REQUESTED=");
  Serial.print(requested_bytes);
  Serial.print(" FREE_NARM_PSRAM=");
  Serial.print(native_arena_free_bytes(narm_psram_arena));
  Serial.print(" FREE_NARM_SRAM=");
  Serial.print(native_arena_free_bytes(narm_sram_arena));
  Serial.print(" FREE_FAST_SRAM="); Serial.print(native_arena_free_bytes(narm_fast_sram_arena));
  print_largest_free_spans();
}

uintptr_t gate_address(uint32_t gate)
{
  return (uintptr_t)narm_gate_begin + gate * NARM_GATE_STUB_BYTES;
}

template <typename Function>
Function gate_function(uint32_t gate)
{
  return reinterpret_cast<Function>(gate_address(gate) | 1u);
}

// Fill the process's read-only context page. Function pointers handed to the
// process are SVC gate stubs; the firmware implementations stay unreachable.
void populate_process_shared(NativeProcess &process)
{
  NativeProcessShared &shared = *process.shared;
  memset(&shared, 0, sizeof(shared));

  shared.api = native_api;
  shared.api.invoke = gate_function<NativeInvokeFn>(NARM_GATE_INVOKE);
  shared.api.yield_fn = gate_function<NativeYieldFn>(NARM_GATE_YIELD);
  shared.api.exit_fn = gate_function<NativeExitFn>(NARM_GATE_EXIT);
  shared.api.get_interface = gate_function<NativeGetInterfaceFn>(NARM_GATE_GET_INTERFACE);

  shared.keyboard = native_keyboard_api;
  shared.keyboard.key_down = gate_function<NativeKeyboardKeyDownFn>(NARM_GATE_KEY_DOWN);
  shared.keyboard.poll_event = gate_function<NativeKeyboardPollEventFn>(NARM_GATE_KEY_POLL_EVENT);
  shared.keyboard.dropped_events =
      gate_function<NativeKeyboardDroppedEventsFn>(NARM_GATE_KEY_DROPPED_EVENTS);
  shared.keyboard.ps2_key_down = gate_function<NativeKeyboardPs2KeyDownFn>(NARM_GATE_PS2_KEY_DOWN);

  shared.mouse = native_mouse_api;
  shared.mouse.get_state =
      gate_function<decltype(shared.mouse.get_state)>(NARM_GATE_MOUSE_GET_STATE);
  shared.mouse.poll_event =
      gate_function<decltype(shared.mouse.poll_event)>(NARM_GATE_MOUSE_POLL_EVENT);
  shared.mouse.read_motion =
      gate_function<decltype(shared.mouse.read_motion)>(NARM_GATE_MOUSE_READ_MOTION);
  shared.mouse.set_cursor_visible =
      gate_function<decltype(shared.mouse.set_cursor_visible)>(NARM_GATE_MOUSE_SET_CURSOR_VISIBLE);
  shared.mouse.set_relative_mode =
      gate_function<decltype(shared.mouse.set_relative_mode)>(NARM_GATE_MOUSE_SET_RELATIVE_MODE);
  shared.mouse.dropped_events =
      gate_function<decltype(shared.mouse.dropped_events)>(NARM_GATE_MOUSE_DROPPED_EVENTS);

  shared.audio = native_audio_api;
  shared.audio.status = gate_function<NativeAudioStatusFn>(NARM_GATE_AUDIO_STATUS);
  shared.audio.voices = gate_function<NativeAudioVoicesFn>(NARM_GATE_AUDIO_VOICES);
  shared.audio.underruns = gate_function<NativeAudioCounterFn>(NARM_GATE_AUDIO_UNDERRUNS);

  shared.file = native_file_api;
  shared.file.submit = gate_function<NativeFileSubmitFn>(NARM_GATE_FILE_SUBMIT);

  shared.gpu = native_gpu_api;
  shared.gpu.submit = gate_function<NativeGpuSubmitFn>(NARM_GATE_GPU_SUBMIT);

  NativeContextV1 &context = shared.context;
  const uint32_t capabilities = process.image.capabilities_low;
  context.struct_bytes = sizeof(NativeContextV1);
  context.abi_major = NARM_ABI_MAJOR;
  context.abi_minor = NARM_ABI_MINOR;
  context.api = &shared.api;
  // Opaque to the process; the firmware reads it only after confirming the
  // context is the scheduled process's own read-only page.
  context.process_handle = &process;
  context.text_base = process.flash_block.aligned;
  context.text_bytes = process.flash_block.bytes;
  context.data_base = process.data.aligned;
  context.data_bytes = process.data.bytes;
  context.heap_base = process.data.aligned
                        ? process.data.aligned + process.heap_offset
                        : nullptr;
  context.heap_bytes = process.image.heap_bytes;
  context.yield_requested = &shared.control_word;
  context.granted_capabilities_low = process.image.capabilities_low;
  context.granted_capabilities_high = process.image.capabilities_high;
  context.keyboard_api = (capabilities & (uint32_t)NARM_CAP_KEYBOARD) ? &shared.keyboard : nullptr;
  context.gpu_api = (capabilities & (uint32_t)NARM_CAP_GPU) ? &shared.gpu : nullptr;
  context.audio_api = (capabilities & (uint32_t)NARM_CAP_AUDIO) ? &shared.audio : nullptr;
  context.file_api = (capabilities & (uint32_t)NARM_CAP_FILE_IO) ? &shared.file : nullptr;
}

// Translate a firmware interface table into the process's gate copy.
const void *process_interface(NativeProcess &process, const void *table)
{
  NativeProcessShared &shared = *process.shared;
  if (table == &native_keyboard_api) return &shared.keyboard;
  if (table == &native_mouse_api) return &shared.mouse;
  if (table == &native_audio_api) return &shared.audio;
  if (table == &native_file_api) return &shared.file;
  if (table == &native_gpu_api) return &shared.gpu;
  return nullptr;
}

bool initialize_process_context(NativeProcess &process)
{
  uintptr_t top = (uintptr_t)(process.stack.aligned + process.image.stack_bytes);
  top &= ~(uintptr_t)7u;
  if (top < (uintptr_t)process.stack.aligned +
            NARM_STACK_CONTEXT_RESERVE_BYTES + 64u) return false;

  uint32_t *hardware_frame = (uint32_t *)top - 8;
  memset(hardware_frame, 0, 8u * sizeof(uint32_t));
  hardware_frame[0] = (uint32_t)(uintptr_t)&process.shared->context;
  // Returning from the entry function enters the task-return gate, which
  // reports r0 as the exit status.
  hardware_frame[5] = (uint32_t)(gate_address(NARM_GATE_TASK_RETURN) | 1u);
  hardware_frame[6] = (uint32_t)process.entry & ~1u;
  hardware_frame[7] = 0x01000000u;

  NativeArchContext &arch = arch_of(process);
  memset(&arch, 0, sizeof(arch));
  arch.r4_r11[4] = (uint32_t)(uintptr_t)process.section_base[NARM_SECTION_RODATA]; // r8
  arch.r4_r11[5] = (uint32_t)(uintptr_t)process.data.aligned;            // r9
  arch.r4_r11[6] = (uint32_t)(uintptr_t)&process.shared->context;      // r10
  arch.r4_r11[7] = (uint32_t)(uintptr_t)process.fast_data.aligned;       // r11
  arch.saved_psp = hardware_frame;
  arch.exception_return = 0xfffffffdu;
  // nPRIV: the process runs unprivileged, confined by its MPU regions.
  arch.control = 1u;
  arch.psplim = (uint32_t)(uintptr_t)process.stack.aligned +
                NARM_STACK_CONTEXT_RESERVE_BYTES;
  process.lowest_hardware_psp = (uintptr_t)hardware_frame;
  return true;
}

uint32_t process_memory_bytes(const NativeProcess &process)
{
  return process.psram_code.bytes + process.sram_code.bytes +
         process.data.bytes + process.fast_data.bytes + process.stack.bytes;
}

// ---- Flash program store ----------------------------------------------------

// The store lies between the first MiB (firmware) and the FatFS file system;
// its two directory sectors are the last two before the file system. Arduino
// boards define _FS_start; the stock 16MB (Sketch: 12MB, FS: 4MB) layout
// leaves about 11 MiB for the store.
extern "C" uint8_t _FS_start;
extern "C" uint8_t __flash_binary_end;
static const uint32_t NARM_STORE_FLASH_OFFSET = 0x100000u;
static const uint32_t NARM_STORE_MIN_SECTORS = 256u;

PSRAM __attribute__((aligned(4))) uint8_t store_scratch[NARM_STORE_SECTOR_BYTES];
bool store_started = false;
const char *store_problem = "not started";

bool store_erase(void *, uint32_t offset)
{
  return fatfs_flash_modify(offset, nullptr, NARM_STORE_SECTOR_BYTES, true);
}

bool store_program(void *, uint32_t offset, const uint8_t *data)
{
  return fatfs_flash_modify(offset, data, NARM_STORE_SECTOR_BYTES, false);
}

bool store_begin()
{
  if (store_started) return narm_store_ready();
  store_started = true;
  const uintptr_t firmware_end = (uintptr_t)&__flash_binary_end - XIP_BASE;
  const uintptr_t fs_start = (uintptr_t)&_FS_start - XIP_BASE;
  if (firmware_end > NARM_STORE_FLASH_OFFSET)
  {
    store_problem = "the firmware is larger than 1 MiB";
    return false;
  }
  if (fs_start < NARM_STORE_FLASH_OFFSET ||
      (fs_start - NARM_STORE_FLASH_OFFSET) / NARM_STORE_SECTOR_BYTES < NARM_STORE_MIN_SECTORS + 2u)
  {
    store_problem = "no room before the file system: build with flash=16777216_4194304";
    return false;
  }
  NarmStoreFlash flash = {};
  flash.erase_sector = store_erase;
  flash.program_sector = store_program;
  flash.mapped = (const uint8_t *)XIP_BASE;
  flash.scratch = store_scratch;
  flash.store_offset = NARM_STORE_FLASH_OFFSET;
  flash.store_sectors = (uint32_t)((fs_start - NARM_STORE_FLASH_OFFSET) / NARM_STORE_SECTOR_BYTES) - 2u;
  if (!narm_store_begin(flash))
  {
    store_problem = "invalid store configuration";
    return false;
  }
  store_problem = nullptr;
  return true;
}

bool process_is_live(const NativeProcess &process);

bool store_block_in_use(void *, const uint8_t *block_address, uint32_t)
{
  for (uint32_t i = 0; i < NARM_MAX_PROCESSES; ++i)
  {
    if (process_is_live(processes[i]) && processes[i].flash_block.aligned == block_address)
    {
      return true;
    }
  }
  return false;
}

// The block's layout: flash code, __prefer_sram code (always included, so
// the layout does not depend on whether SRAM had room), read-only data.
struct FlashBlockLayout
{
  uint32_t prefer_offset;
  uint32_t rodata_offset;
  uint32_t bytes;
};

FlashBlockLayout flash_block_layout(const NarmImageHeader &image)
{
  FlashBlockLayout layout = {};
  layout.prefer_offset =
      (uint32_t)align_up(image.sections[NARM_SECTION_CODE_FLASH].memory_bytes, 16u);
  layout.rodata_offset = (uint32_t)align_up(
      layout.prefer_offset + image.sections[NARM_SECTION_CODE_SRAM_PREFER].memory_bytes, 8u);
  layout.bytes = layout.rodata_offset + image.sections[NARM_SECTION_RODATA].memory_bytes;
  return layout;
}

bool section_in_store(const NativeProcess &process, uint8_t type)
{
  return type == NARM_SECTION_CODE_FLASH || type == NARM_SECTION_RODATA ||
         (type == NARM_SECTION_CODE_SRAM_PREFER &&
          process.section_base[type] >= process.flash_block.aligned &&
          process.section_base[type] < process.flash_block.aligned + process.flash_block.bytes);
}

// Builds a new block in a temporary PSRAM buffer, with the read-only data's
// relocations applied for the block's flash address.
struct FlashBlockSource
{
  const NarmReader *reader;
  const NarmImageHeader *image;
  FlashBlockLayout layout;
  NativeAllocation buffer;
};

// One writer reserves a LOADING slot. Only the prepared PSRAM bytes survive
// across polls. No filesystem handle or pointer to a stack reader escapes.
struct PendingInstall
{
  NarmStoreInstall job;
  FlashBlockSource source;
  NativeProcess *process;
  uint32_t started_ms;
  uint32_t parent_pid;
  bool background;
};
PendingInstall install = {};
NativeProcess *gpu_caller = nullptr;

bool flash_block_prepare(void *context, const uint8_t *block_address)
{
  FlashBlockSource &source = *(FlashBlockSource *)context;
  const NarmImageHeader &image = *source.image;
  if (!aligned_native_allocate(source.layout.bytes, 16u, nullptr, source.buffer)) return false;
  uint8_t *buffer = source.buffer.aligned;
  memset(buffer, 0, source.layout.bytes);
  const uint32_t offsets[3] = {0u, source.layout.prefer_offset, source.layout.rodata_offset};
  const uint8_t types[3] = {NARM_SECTION_CODE_FLASH, NARM_SECTION_CODE_SRAM_PREFER,
                            NARM_SECTION_RODATA};
  for (uint32_t i = 0; i < 3u; ++i)
  {
    const NarmSection &section = image.sections[types[i]];
    if (section.file_bytes &&
        !copy_from_reader(*source.reader, section.file_offset, buffer + offsets[i],
                          section.file_bytes))
    {
      return false;
    }
  }
  for (uint32_t i = 0; i < image.reloc_count; ++i)
  {
    NarmRelocation relocation = {};
    if (narm_read_relocation(*source.reader, image, i, relocation) != NARM_OK) return false;
    if (relocation.patch_section != NARM_SECTION_RODATA) continue;
    // narm_validate_image allows only flash code and read-only targets here.
    const uint32_t target = relocation.target_section == NARM_SECTION_CODE_FLASH
                                ? 0u
                                : source.layout.rodata_offset;
    uint32_t value = (uint32_t)(uintptr_t)block_address + target + relocation.target_addend;
    if (relocation.kind == NARM_RELOC_THUMB_FUNC) value |= 1u;
    memcpy(buffer + source.layout.rodata_offset + relocation.patch_offset, &value, sizeof(value));
  }
  return true;
}

bool flash_block_read(void *context, uint32_t offset, uint8_t *out, uint32_t bytes)
{
  FlashBlockSource &source = *(FlashBlockSource *)context;
  memcpy(out, source.buffer.aligned + offset, bytes);
  return true;
}

uint32_t store_progress_shown = 0u;

void store_progress(uint32_t done, uint32_t total)
{
  const uint32_t percent = done * 100u / total;
  if (percent >= store_progress_shown + 25u || done == total)
  {
    store_progress_shown = percent;
    Serial.print("NARM STORE: "); Serial.print(percent); Serial.println("%");
  }
}

const char *store_status_string(NarmStoreStatus status)
{
  switch (status)
  {
    case NARM_STORE_NO_SPACE: return "no room in the program store";
    case NARM_STORE_TOO_LARGE: return "larger than the program store";
    case NARM_STORE_FLASH_ERROR: return "flash write failed";
    case NARM_STORE_SOURCE_ERROR: return "could not read the program";
    case NARM_STORE_DIRECTORY_FULL: return "program store directory full";
    case NARM_STORE_UNAVAILABLE: return store_problem ? store_problem : "store unavailable";
    default: return "store error";
  }
}

// Finds the program's block in the store, installing it on first launch or
// after the image changed, and sets the flash section addresses.
NarmStatus install_flash_block(const NarmReader &reader, NativeProcess &process,
                               NarmDiagnostic &diagnostic)
{
  const FlashBlockLayout layout = flash_block_layout(process.image);
  NarmStoreKey key = {};
  key.image_crc = process.image.crc32;
  key.image_bytes = process.image.file_bytes;
  memcpy(key.build_id, process.image.build_id, sizeof(key.build_id));

  // The file was closed during the install. Never combine the installed
  // code with data or relocation records from a replacement image.
  const bool resuming = install.process == &process;
  if (resuming && memcmp(&key, &install.job.entry.key, sizeof(key)) != 0)
  {
    diagnostic.code = NARM_ERR_CRC;
    diagnostic.detail = key.image_crc;
    return NARM_ERR_CRC;
  }

  const uint8_t *block = nullptr;
  uint32_t block_bytes = 0u;
  NarmStoreStatus status = store_begin() ? narm_store_find(key, &block, &block_bytes)
                                         : NARM_STORE_UNAVAILABLE;
  if (status == NARM_STORE_OK && block_bytes != layout.bytes) status = NARM_STORE_NOT_FOUND;
  if (status == NARM_STORE_NOT_FOUND)
  {
    if (resuming) return NARM_ERR_CRC;
    if (!process.program_path[0]) return NARM_ERR_SIZE;
    char name[NARM_STORE_NAME_BYTES] = {};
    uint32_t name_bytes = process.image.name_bytes;
    if (name_bytes >= sizeof(name)) name_bytes = sizeof(name) - 1u;
    if (name_bytes) narm_read_exact(reader, process.image.name_file_offset, name, name_bytes);
    echo_message(String("=>Installing ") + (name[0] ? name : "program") + " in flash (" +
                 String((layout.bytes + 1023u) / 1024u) + " KB)...");
    install.started_ms = millis();
    FlashBlockSource &source = install.source;
    source = {&reader, &process.image, layout, {}};
    const NarmStoreSource store_source = {&source, flash_block_prepare, flash_block_read};
    store_progress_shown = 0u;
    status = narm_store_install_start(install.job, key, name, layout.bytes, store_source,
                                      store_block_in_use, nullptr);
    source.reader = nullptr;
    source.image = nullptr;
    if (status == NARM_STORE_PENDING)
    {
      install.process = &process;
      return NARM_INSTALL_PENDING;
    }
    release_allocation(source.buffer);
  }
  else if (status == NARM_STORE_OK && !resuming)
  {
    narm_store_touch(block);
  }
  if (status != NARM_STORE_OK)
  {
    diagnostic.code = NARM_ERR_NO_MEMORY;
    diagnostic.field_offset = 0x100u + NARM_SECTION_CODE_FLASH;
    diagnostic.detail = (uint32_t)(-(int32_t)status);
    Serial.print("NARM STORE: "); Serial.println(store_status_string(status));
    echo_message(String("=>NARM: ") + store_status_string(status));
    return NARM_ERR_NO_MEMORY;
  }

  process.flash_block = {};
  process.flash_block.aligned = (uint8_t *)block;
  process.flash_block.bytes = layout.bytes;
  process.flash_block.region_bytes = (uint32_t)align_up(layout.bytes, NARM_MPU_GRANULE);
  uint8_t **base = process.section_base;
  base[NARM_SECTION_CODE_FLASH] = process.flash_block.aligned;
  base[NARM_SECTION_RODATA] = process.flash_block.aligned + layout.rodata_offset;
  // allocate_process_memory() moves this to SRAM when it fits there.
  base[NARM_SECTION_CODE_SRAM_PREFER] = process.flash_block.aligned + layout.prefer_offset;
  return NARM_OK;
}

void print_store_diagnostics()
{
  if (!store_begin())
  {
    Serial.print("NARM-STORE UNAVAILABLE: "); Serial.println(store_problem);
    return;
  }
  Serial.print("NARM-STORE ENTRIES="); Serial.print(narm_store_entry_count());
  Serial.print(" FREE_KB="); Serial.print(narm_store_free_sectors() * 4u);
  Serial.print(" LARGEST_RUN_KB="); Serial.print(narm_store_largest_free_run() * 4u);
  Serial.print(" SEQUENCE="); Serial.println(narm_store_sequence());
  for (uint32_t i = 0; i < narm_store_entry_count(); ++i)
  {
    const NarmStoreEntry &entry = *narm_store_entry(i);
    Serial.print("NARM-STORE ");
    Serial.print(entry.name[0] ? entry.name : "<unnamed>");
    Serial.print(" AT=0x"); Serial.print(XIP_BASE + NARM_STORE_FLASH_OFFSET +
                                         entry.first_sector * NARM_STORE_SECTOR_BYTES, HEX);
    Serial.print(" BYTES="); Serial.print(entry.block_bytes);
    Serial.print(" LAUNCH="); Serial.println(entry.last_launch);
  }
}

// Gives every section the placement its image asks for. __sram sections get
// SRAM or the launch fails; __prefer_sram sections fall back (code to the
// store block, data to PSRAM); the rest goes to PSRAM. Flash sections go to the store.
NarmStatus allocate_process_memory(NativeProcess &process, NarmDiagnostic &diagnostic)
{
  const NarmSection *sections = process.image.sections;
  const NarmSection &sram = sections[NARM_SECTION_CODE_SRAM];
  const NarmSection &psram = sections[NARM_SECTION_CODE_PSRAM];
  const bool optional_sram = (sram.flags & NARM_SECTION_FLAG_OPTIONAL) != 0u;
  const bool optional_psram = (psram.flags & NARM_SECTION_FLAG_OPTIONAL) != 0u;
  uint32_t sram_code_bytes = sram.memory_bytes;
  const uint32_t prefer_code_bytes = sections[NARM_SECTION_CODE_SRAM_PREFER].memory_bytes;
  const NarmSection &fast = sections[NARM_SECTION_FAST_DATA];
  const bool fast_prefer = (fast.flags & NARM_SECTION_FLAG_PREFER) != 0u;

  auto no_sram = [&](uint32_t field, uint32_t requested) {
    diagnostic.code = NARM_ERR_NO_SRAM;
    diagnostic.field_offset = field;
    diagnostic.detail = native_arena_free_bytes(narm_fast_sram_arena);
    Serial.print("NARM SRAM: needs "); Serial.print(requested);
    Serial.print(" bytes, "); Serial.print(diagnostic.detail); Serial.println(" free");
    echo_message("NARM: needs " + String(requested) + " bytes of SRAM, " +
                 String(diagnostic.detail) + " free");
    return NARM_ERR_NO_SRAM;
  };

  // All SRAM code must occupy one MPU region. Each attempt is transactional.
  uint32_t prefer_in_sram_offset = 0;
  bool prefer_in_sram = false;
  uint32_t failed_section = 0;
  const auto place = [&](uint32_t code_bytes, bool allow_data_fallback) {
    // Both allocations use the same MPU alignment. Put the larger mandatory
    // range first so a small range cannot split the only hole large enough.
    const bool data_first = !allow_data_fallback && fast.memory_bytes > code_bytes;
    const auto code = [&]() {
      failed_section = NARM_SECTION_CODE_SRAM;
      return aligned_native_allocate(code_bytes, 16u, &narm_fast_sram_arena,
                                     process.sram_code, false);
    };
    const auto data = [&]() {
      failed_section = NARM_SECTION_FAST_DATA;
      return aligned_native_allocate(fast.memory_bytes, 8u, &narm_fast_sram_arena,
                                     process.fast_data, allow_data_fallback);
    };
    if (data_first ? (data() && code()) : (code() && data())) return true;
    release_allocation(process.sram_code);
    release_allocation(process.fast_data);
    return false;
  };
  const auto place_sram = [&](bool allow_data_fallback) {
    prefer_in_sram_offset = (uint32_t)align_up(sram_code_bytes, 16u);
    prefer_in_sram = prefer_code_bytes &&
        place(prefer_in_sram_offset + prefer_code_bytes, allow_data_fallback);
    return prefer_in_sram || place(sram_code_bytes, allow_data_fallback);
  };
  // An optional code reservation must not push fast data into PSRAM and
  // thereby crowd out the required data or stack. Retry without it first.
  bool placed = place_sram(fast_prefer && !optional_sram);
  if (!placed && optional_sram)
  {
    sram_code_bytes = 0;
    placed = place_sram(fast_prefer);
  }
  if (!placed)
  {
    if (!fast_prefer || failed_section == NARM_SECTION_CODE_SRAM)
      return no_sram(0x100u + failed_section,
                     sram_code_bytes + (fast_prefer ? 0u : fast.memory_bytes));
    diagnostic.code = NARM_ERR_NO_MEMORY;
    diagnostic.field_offset = 0x100u + NARM_SECTION_FAST_DATA;
    diagnostic.detail = native_arena_total_free_bytes();
    return NARM_ERR_NO_MEMORY;
  }

  process.heap_offset = (uint32_t)align_up(sections[NARM_SECTION_DATA].memory_bytes, 8u);
  if (!aligned_native_allocate(optional_psram ? 0u : psram.memory_bytes, 16u, nullptr,
                               process.psram_code) ||
      // The stack is the hottest region: generated calls and spills hit it
      // continuously, so it takes the small SRAM arena when it fits.
      !aligned_native_allocate(process.image.stack_bytes, 8u, &narm_sram_arena,
                               process.stack) ||
      !aligned_native_allocate(process.heap_offset + process.image.heap_bytes, 8u, nullptr,
                               process.data))
  {
    diagnostic.code = NARM_ERR_NO_MEMORY;
    diagnostic.field_offset = 0x14u;
    diagnostic.detail = native_arena_total_free_bytes();
    return NARM_ERR_NO_MEMORY;
  }

  // Only payload-free sections may be optional. Allocate them after all
  // required PSRAM users and leave their base null if no space remains.
  if (optional_psram)
    aligned_native_allocate(psram.memory_bytes, 16u, nullptr, process.psram_code);

  // The flash sections are placed by install_flash_block().
  uint8_t **base = process.section_base;
  base[NARM_SECTION_CODE_PSRAM] = process.psram_code.aligned;
  // Preferred functions can still occupy SRAM when the reservation was omitted.
  base[NARM_SECTION_CODE_SRAM] = sram_code_bytes ? process.sram_code.aligned : nullptr;
  // Otherwise the preferred code runs from the store block, as
  // install_flash_block() already set.
  if (prefer_in_sram)
  {
    base[NARM_SECTION_CODE_SRAM_PREFER] = process.sram_code.aligned + prefer_in_sram_offset;
  }
  base[NARM_SECTION_DATA] = process.data.aligned;
  base[NARM_SECTION_FAST_DATA] = process.fast_data.aligned;
  return NARM_OK;
}

// Copies each section's file bytes to its place; the rest of every block,
// bss and heap included, starts zeroed.
bool copy_sections(const NarmReader &reader, NativeProcess &process)
{
  const NativeAllocation *blocks[] = {&process.psram_code, &process.sram_code, &process.data,
                                      &process.fast_data};
  for (const NativeAllocation *block : blocks)
  {
    if (block->bytes) memset(block->aligned, 0, block->bytes);
  }
  memset(process.stack.aligned, NARM_STACK_FILL_BYTE, process.image.stack_bytes);
  for (uint8_t type = 1; type < NARM_SECTION_TYPE_COUNT; ++type)
  {
    const NarmSection &section = process.image.sections[type];
    // The store block holds these already.
    if (section_in_store(process, type)) continue;
    if (section.file_bytes &&
        !copy_from_reader(reader, section.file_offset, process.section_base[type],
                          section.file_bytes))
    {
      return false;
    }
  }
  return true;
}

NarmStatus load_process(const NarmReader &reader,
                        const String &source_path,
                        FileIoStorage source_storage,
                        NativeProcess *&loaded_process, NativeProcess *reserved)
{
  loaded_process = nullptr;
  native_scheduler_begin();
  if (!scheduler_selftest_passed) return NARM_ERR_FAULT;
  NativeProcess *process = reserved ? reserved : claim_process();
  if (!process)
  {
    return NARM_ERR_NO_PROCESS_SLOT;
  }

  NarmDiagnostic diagnostic = {};
  NarmValidationPolicy policy = narm_default_validation_policy();
  policy.service_supported = service_supported;
  policy.capabilities_low = (uint32_t)(NARM_CAP_KEYBOARD |
                                       NARM_CAP_AUDIO | NARM_CAP_FILE_IO |
                                       NARM_CAP_USB_STORAGE | NARM_CAP_MOUSE | NARM_CAP_GPU);
  NarmStatus status = narm_validate_image(reader,
                                          policy,
                                          process->image,
                                          &diagnostic);
  if (status != NARM_OK)
  {
    print_failure("VALIDATION", status, diagnostic, 0);
    release_process(*process);
    return status;
  }

  process->default_mode =
      (process->image.flags & NARM_FLAG_BACKGROUND_DEFAULT) != 0u
        ? NARM_RUN_MODE_BACKGROUND
        : NARM_RUN_MODE_FOREGROUND;

  const size_t source_bytes = source_path.length();
  const size_t prefix_bytes = source_path.startsWith("/") ? 0u : 1u;
  process->program_path[0] = '\0';
  if (source_bytes != 0u && source_bytes < sizeof(process->program_path) - prefix_bytes)
  {
    if (prefix_bytes) process->program_path[0] = '/';
    memcpy(process->program_path + prefix_bytes, source_path.c_str(), source_bytes + 1u);
  }
  process->program_storage = source_storage;

  // The store block first: installing it needs a temporary PSRAM buffer the
  // size of the block, freed before the process's own memory is allocated,
  // so a launch needs the larger of the two, not their sum.
  status = install_flash_block(reader, *process, diagnostic);
  if (status == NARM_INSTALL_PENDING) return status;
  if (status != NARM_OK)
  {
    print_failure("STORE", status, diagnostic, process->flash_block.bytes);
    release_process(*process);
    return status;
  }
  status = allocate_process_memory(*process, diagnostic);
  if (status != NARM_OK)
  {
    print_failure("ALLOCATION", status, diagnostic, process_memory_bytes(*process));
    release_process(*process);
    return status;
  }

  if (!copy_sections(reader, *process))
  {
    diagnostic.code = NARM_ERR_IO;
    diagnostic.field_offset = 0x24u;
    diagnostic.detail = 0;
    print_failure("COPY", NARM_ERR_IO, diagnostic, process_memory_bytes(*process));
    release_process(*process);
    return NARM_ERR_IO;
  }

  memset(process->name, 0, sizeof(process->name));
  uint32_t name_bytes = process->image.name_bytes;
  if (name_bytes >= sizeof(process->name))
  {
    name_bytes = sizeof(process->name) - 1u;
  }
  if (name_bytes && !narm_read_exact(reader,
                                     process->image.name_file_offset,
                                     process->name,
                                     name_bytes))
  {
    release_process(*process);
    return NARM_ERR_IO;
  }

  process->shared = &process_shared[process - processes];
  populate_process_shared(*process);

  if (!apply_relocations(reader, *process))
  {
    diagnostic.code = NARM_ERR_RELOCATION;
    diagnostic.field_offset = 0x2cu;
    diagnostic.detail = 0;
    print_failure("RELOCATION", NARM_ERR_RELOCATION, diagnostic,
                  process_memory_bytes(*process));
    release_process(*process);
    return NARM_ERR_RELOCATION;
  }
  // The store's flash writes already flushed the XIP cache.
  if (!synchronize_executable_text(process->psram_code) ||
      !synchronize_executable_text(process->sram_code))
  {
    diagnostic.code = NARM_ERR_CACHE;
    diagnostic.field_offset = 0x24u;
    diagnostic.detail = (uint32_t)(uintptr_t)process->flash_block.aligned;
    print_failure("CACHE", NARM_ERR_CACHE, diagnostic, process_memory_bytes(*process));
    release_process(*process);
    return NARM_ERR_CACHE;
  }

  process->entry = (uintptr_t)(process->section_base[NARM_SECTION_CODE_FLASH] +
                               process->image.entry_offset) | 1u;
  if (!initialize_process_context(*process))
  {
    release_process(*process);
    return NARM_ERR_LAYOUT;
  }
  process->state = NATIVE_PROCESS_READY;

  Serial.print("\nNARM START: ");
  Serial.print(process->name[0] ? process->name : "<unnamed>");
  Serial.print(" FLASH=0x");
  Serial.print((uint32_t)(uintptr_t)process->flash_block.aligned, HEX);
  if (process->sram_code.bytes)
  {
    Serial.print(" SRAM_CODE=0x");
    Serial.print((uint32_t)(uintptr_t)process->sram_code.aligned, HEX);
  }
  Serial.print(allocation_in_sram(process->data) ? " DATA(SRAM)=0x" : " DATA(PSRAM)=0x");
  Serial.print((uint32_t)(uintptr_t)process->data.aligned, HEX);
  Serial.print(allocation_in_sram(process->stack) ? " STACK(SRAM)=0x" : " STACK(PSRAM)=0x");
  Serial.println((uint32_t)(uintptr_t)(process->stack.aligned +
                                      process->image.stack_bytes), HEX);
  loaded_process = process;
  return NARM_OK;
}

bool sd_read_at(void *user, uint32_t offset, void *destination, uint32_t bytes)
{
  native_fault_checkpoint(NARM_PHASE_LOADER);
  // Hold the bus only for this loader read. A pending install owns no file.
  SdBusGuard sdBusGuard;
  FirmwareFile *file = (FirmwareFile *)user;
  const bool result = file->seekSet(offset) && file->read(destination, bytes) == (int)bytes;
  if (result) native_fault_heartbeat();
  return result;
}

bool fs_read_at(void *user, uint32_t offset, void *destination, uint32_t bytes)
{
  native_fault_checkpoint(NARM_PHASE_LOADER);
  File *file = (File *)user;
  const bool result = file->seek(offset) && file->read((uint8_t *)destination, bytes) == (int)bytes;
  if (result) native_fault_heartbeat();
  return result;
}

void set_process_focus(NativeProcess *next)
{
  NativeProcess *previous = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
  if (previous == next && terminal_has_focus == (next == nullptr)) return;
  gpu_display_client().change_display_owner();
  if (previous)
  {
    previous->focused = false;
    update_process_audio_pause(*previous);
    push_system_event(*previous, NARM_EVENT_FOCUS_LOST);
    if (effective_mode(*previous) == NARM_RUN_MODE_FOREGROUND &&
        previous->state == NATIVE_PROCESS_READY)
      previous->state = NATIVE_PROCESS_SUSPENDED;
  }
  __atomic_store_n(&focused_process, next, __ATOMIC_RELEASE);
  __atomic_store_n(&scheduler_focused_pid, next ? next->pid : 0u,
                   __ATOMIC_RELEASE);
  terminal_has_focus = next == nullptr;
  keyboard_clear_events();
  keyboard_set_focus(next ? KEYBOARD_FOCUS_NARM : KEYBOARD_FOCUS_TERMINAL);
  mouse_input_set_focus(next ? next->pid : 0u);
  if (next)
  {
    next->focused = true;
    update_process_audio_pause(*next);
    if (next->state == NATIVE_PROCESS_SUSPENDED)
      next->state = NATIVE_PROCESS_READY;
    push_system_event(*next, NARM_EVENT_FOCUS_GAINED);
    system_overlay_show_focus(next->pid, next->name, effective_mode(*next));
  }
  else system_overlay_show_focus(0u, "TERMINAL", NARM_RUN_MODE_FOREGROUND);
}

bool scheduler_timer_callback(repeating_timer_t *)
{
  ++scheduler_timer_ticks;
  scheduler_timer_core = get_core_num();
  // NARMCC emits safepoints which observe this flag. Keep that cooperative
  // path active even though PendSV normally provides lower-latency preemption;
  // it is the portable correctness path when an exception cannot safely cut
  // through the code currently executing on Core 0.
  uint32_t *control = __atomic_load_n(&scheduler_active_control_flags,
                                      __ATOMIC_ACQUIRE);
  if (control)
  {
    __atomic_fetch_or(control,
                      (uint32_t)NARM_CONTROL_YIELD_REQUESTED,
                      __ATOMIC_ACQ_REL);
  }
  if (get_core_num() == 0u &&
      __atomic_load_n(&narm_arch_current_context, __ATOMIC_ACQUIRE))
  {
    uintptr_t psp;
    __asm volatile ("mrs %0, psp" : "=r"(psp));
    if (psp >= scheduler_stack_begin && psp <= scheduler_stack_end &&
        psp < scheduler_lowest_hardware_psp)
      scheduler_lowest_hardware_psp = psp;
    if (psp >= scheduler_stack_begin && psp <= scheduler_stack_end &&
        scheduler_stack_end - psp >= 32u)
      native_fault_irq_sample(((const uint32_t *)psp)[6]);
    *(volatile uint32_t *)0xe000ed04u = 1u << 28;
    __dsb();
    __isb();
  }
  return true;
}

void scheduler_pend_context_switch()
{
  if (__atomic_load_n(&narm_arch_current_context, __ATOMIC_ACQUIRE))
  {
    *(volatile uint32_t *)0xe000ed04u = 1u << 28;
    __dsb();
    __isb();
  }
}

void scheduler_doorbell_irq()
{
  const int32_t doorbell = __atomic_load_n(&scheduler_doorbell,
                                            __ATOMIC_ACQUIRE);
  if (doorbell < 0 ||
      !multicore_doorbell_is_set_current_core((uint)doorbell))
  {
    return;
  }

  // Acknowledge first. The command bits remain latched until Core 0 consumes
  // them, so another key transition can safely ring the same doorbell again.
  multicore_doorbell_clear_current_core((uint)doorbell);
  scheduler_pend_context_switch();
}

void scheduler_signal_core0()
{
  const int32_t doorbell = __atomic_load_n(&scheduler_doorbell,
                                            __ATOMIC_ACQUIRE);
  if (doorbell < 0) return;

  if (get_core_num() == 0u)
  {
    scheduler_pend_context_switch();
  }
  else
  {
    multicore_doorbell_set_other_core((uint)doorbell);
  }
}

void scheduler_request_active_safepoint(uint32_t flags)
{
  // Publish only an address in the fixed SRAM array. Core 1 must not chase a
  // process record whose context can be cleared by Core 0 during termination.
  uint32_t *control = __atomic_load_n(&scheduler_active_control_flags,
                                      __ATOMIC_ACQUIRE);
  if (control) __atomic_fetch_or(control, flags, __ATOMIC_ACQ_REL);
}

bool scheduler_preemption_selftest()
{
  // The probe runs privileged (CONTROL.nPRIV clear) because it is firmware
  // code; it checks timer preemption and register save/restore, not the MPU.
  alignas(8) uint32_t stack[128] = {};
  bool passed = true;
  for (uint32_t attempt = 0; attempt < 2u && passed; ++attempt)
  {
    memset(stack, 0, sizeof(stack));
    uint32_t *hardware_frame = stack + 128u - 8u;
    hardware_frame[5] = (uint32_t)(gate_address(NARM_GATE_TASK_RETURN) | 1u);
    hardware_frame[6] = (uint32_t)(uintptr_t)narm_arch_probe_entry & ~1u;
    hardware_frame[7] = 0x01000000u;
    NativeArchContext probe = {};
    probe.saved_psp = hardware_frame;
    probe.exception_return = 0xfffffffdu;
    probe.control = 0u;
    probe.psplim = (uint32_t)(uintptr_t)stack + NARM_STACK_CONTEXT_RESERVE_BYTES;
    __atomic_store_n(&narm_arch_current_context, &probe, __ATOMIC_RELEASE);
    const uint32_t reason = narm_arch_resume(&probe);
    __atomic_store_n(&narm_arch_current_context,
                     (NativeArchContext *)nullptr, __ATOMIC_RELEASE);
    passed = reason == NARM_ARCH_SWITCH_TIMESLICE &&
             (probe.exception_return & 0x10u) == 0u;
    if (!passed) break;
    for (uint32_t reg = 0; reg < 8u; ++reg)
      passed = passed && probe.r4_r11[reg] == 0x44u + reg * 0x11u;
    // s16 and s31 were saved to firmware memory; s0 follows the eight core
    // words of the extended hardware frame on Armv8-M.
    passed = passed && probe.s16_s31[0] == 0x3f800000u &&
             probe.s16_s31[15] == 0x3f800000u &&
             probe.saved_psp[8] == 0x3f800000u;
  }
  narm_arch_switch_reason = NARM_ARCH_SWITCH_NONE;
  return passed && scheduler_timer_core == 0u;
}

bool process_runnable(NativeProcess &process)
{
  if (&process == gpu_caller) return false;
  if (install.parent_pid && process.pid == install.parent_pid) return false;
  if (process.service_retry && !process.close_requested &&
      (screenshot_busy() || gpu_display_busy())) return false;
  if (process.close_requested)
  {
    if (process.state == NATIVE_PROCESS_SUSPENDED ||
        process.state == NATIVE_PROCESS_WAITING)
      process.state = NATIVE_PROCESS_READY;
    return process.state == NATIVE_PROCESS_READY;
  }
  if (process.state == NATIVE_PROCESS_WAITING &&
      (int32_t)(millis() - process.wake_deadline_ms) >= 0)
    process.state = NATIVE_PROCESS_READY;
  if (process.state != NATIVE_PROCESS_READY) return false;
  return process.focused || effective_mode(process) == NARM_RUN_MODE_BACKGROUND;
}

bool process_is_live(const NativeProcess &process)
{
  return process.state == NATIVE_PROCESS_READY ||
         process.state == NATIVE_PROCESS_RUNNING ||
         process.state == NATIVE_PROCESS_WAITING ||
         process.state == NATIVE_PROCESS_SUSPENDED;
}

NativeProcess *find_process_by_pid(uint32_t pid)
{
  if (pid == 0u) return nullptr;
  for (uint32_t i = 0; i < NARM_MAX_PROCESSES; ++i)
    if (processes[i].pid == pid && process_is_live(processes[i]))
      return &processes[i];
  return nullptr;
}

NativeProcess *next_live_process(const NativeProcess *current)
{
  const uint32_t start = current ? (uint32_t)(current - processes) + 1u : 0u;
  for (uint32_t i = start; i < NARM_MAX_PROCESSES; ++i)
    if (process_is_live(processes[i]) && !processes[i].close_requested)
      return &processes[i];
  return nullptr;
}

void finish_process(NativeProcess &process, int32_t status)
{
  usb_storage_owner_exited(process.pid);
  process.exit_status = status;
  process.state = NATIVE_PROCESS_EXITED;
  last_exit_status = status;
  Serial.print("NARM EXIT PID=");
  Serial.print(process.pid);
  Serial.print(" STATUS=");
  Serial.println(status);
  const bool failed = status != 0 && status != NARM_EXIT_USER_TERMINATED &&
                      status != NARM_EXIT_CHAIN_EXEC;
  if (failed && status != NARM_EXIT_FAULT)
    echo_message(String("=>PID ") + String(process.pid) + " EXIT STATUS=" + String(status));

  if (process.focused)
  {
    NativeProcess *next = nullptr;
    // Keep access to terminal commands while USB storage owns the volume.
    if (!usb_storage_active())
    {
      next = find_process_by_pid(process.parent_pid);
      if (!next || next->close_requested) next = next_live_process(&process);
      if (!next) next = next_live_process(nullptr);
    }
    set_process_focus(next);
    if (next && failed) system_overlay_show_exit(process.pid, process.name, status);
  }
  release_process(process);
}

void print_native_memory_diagnostics(bool to_terminal)
{
  // Take the snapshot before constructing any display Strings. The periodic
  // serial trace itself uses Print directly and does not allocate Strings.
  const uint32_t heap_free = rp2040.getFreeHeap();
  const uint32_t psram_free = rp2040.getFreePSRAMHeap();
  const uint32_t firmware_stack_free = rp2040.getFreeStack();
  const uint32_t native_sram_free = native_arena_free_bytes(narm_sram_arena);
  const uint32_t native_psram_free = native_arena_free_bytes(narm_psram_arena);
  Serial.print("NARM-MEM MS="); Serial.print(millis());
  Serial.print(" HEAP_FREE="); Serial.print(heap_free);
  Serial.print(" PSRAM_HEAP_FREE="); Serial.print(psram_free);
  Serial.print(" FW_STACK_FREE="); Serial.print(firmware_stack_free);
  Serial.print(" NATIVE_SRAM_FREE="); Serial.print(native_sram_free);
  Serial.print(" NATIVE_PSRAM_FREE="); Serial.print(native_psram_free);
  Serial.print(" FAST_SRAM_FREE="); Serial.print(native_arena_free_bytes(narm_fast_sram_arena));
  print_largest_free_spans();
  const uint32_t psram_timing = qmi_hw->m[1].timing;
  Serial.print("NARM-QMI R5 SYS_HZ="); Serial.print(clock_get_hz(clk_sys));
  Serial.print(" FLASH_DIV=");
  Serial.print((qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB);
  Serial.print(" PSRAM_DIV=");
  Serial.print((psram_timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB);
  Serial.print(" RXDELAY=");
  Serial.print((psram_timing & QMI_M1_TIMING_RXDELAY_BITS) >> QMI_M1_TIMING_RXDELAY_LSB);
  Serial.print(" MIN_DESELECT=");
  Serial.print((psram_timing & QMI_M1_TIMING_MIN_DESELECT_BITS) >> QMI_M1_TIMING_MIN_DESELECT_LSB);
  Serial.print(" MAX_SELECT=");
  Serial.println((psram_timing & QMI_M1_TIMING_MAX_SELECT_BITS) >> QMI_M1_TIMING_MAX_SELECT_LSB);
  native_fault_print_report();
  if (to_terminal)
    echo_message(" MEM HEAP=" + String(heap_free) + " PSRAM=" + String(psram_free) +
                 " NATIVE=" + String(native_sram_free) + "/" + String(native_psram_free));

  const uint32_t core1_seen = __atomic_load_n(&core1_progress_last_ms, __ATOMIC_RELAXED);
  const uint32_t core1_loops = __atomic_load_n(&core1_progress_loops, __ATOMIC_RELAXED);
  Ps2KeyboardDiagnostics keyboard = {};
  ps2_keyboard_get_diagnostics(keyboard);
  Serial.print("NARM-LIVE R2 FOCUS="); Serial.print(native_focused_pid());
  Serial.print(" TERMINAL="); Serial.print(terminal_has_focus ? 1u : 0u);
  Serial.print(" TICKS="); Serial.print((uint32_t)scheduler_timer_ticks);
  Serial.print(" SLICES="); Serial.print(scheduler_timeslices);
  Serial.print(" YIELDS="); Serial.print(scheduler_yields);
  Serial.print(" COMMANDS="); Serial.print(scheduler_commands_applied);
  Serial.print(" FOCUS_QUEUED="); Serial.print(__atomic_load_n(&scheduler_focus_steps, __ATOMIC_ACQUIRE));
  Serial.print(" PENDING=0x"); Serial.print((uint32_t)__atomic_load_n(&narm_arch_scheduler_commands, __ATOMIC_ACQUIRE), HEX);
  Serial.print(" USB="); Serial.println(usb_storage_status());
  Serial.print("NARM-CORE1 LOOPS="); Serial.print(core1_loops);
  Serial.print(" AGE_MS="); Serial.print(core1_loops ? millis() - core1_seen : UINT32_MAX);
  Serial.print(" STAGE="); Serial.print(__atomic_load_n(&core1_progress_stage, __ATOMIC_RELAXED));
  Serial.print(" STACK_MIN="); Serial.println(__atomic_load_n(&core1_min_stack_free, __ATOMIC_RELAXED));
  Serial.print("NARM-KEY EDGES="); Serial.print(keyboard.clock_edges);
  Serial.print(" RX="); Serial.print(keyboard.received_bytes);
  Serial.print(" BAD="); Serial.print(keyboard.invalid_frames);
  Serial.print(" OVERRUN="); Serial.print(keyboard.queue_overflows);
  Serial.print(" POLLS="); Serial.print(keyboard.polls);
  Serial.print(" POLL_STAGE="); Serial.print(keyboard.poll_stage);
  Serial.print(" PARSED="); Serial.print(keyboard.parsed_bytes);
  Serial.print(" QUEUED="); Serial.print(keyboard.queue_pending);
  Serial.print(" RECOVERIES="); Serial.print(keyboard.recoveries);
  Serial.print(" LAST=0x"); Serial.print(keyboard.last_transition, HEX);
  Serial.print(" ALT_F2_F3_F4=");
  for (uint32_t key = 0u; key < 3u; ++key)
  {
    if (key) Serial.print('/');
    Serial.print(keyboard.shortcut_presses[key]);
  }
  Serial.println();

  Ps2PioDiagnostics input = {};
  ps2_pio_get_diagnostics(input);
  Serial.print("NARM-PS2 READY="); Serial.print(input.ready);
  Serial.print(" FLASH_PAUSED="); Serial.print(input.flash_paused);
  Serial.print(" CTRL=0x"); Serial.print(input.ctrl, HEX);
  Serial.print(" FDEBUG=0x"); Serial.print(input.fdebug, HEX);
  Serial.print(" IRQ_EN=0x"); Serial.print(input.irq_enable, HEX);
  Serial.print(" IRQ_PENDING=0x"); Serial.print(input.irq_pending, HEX);
  Serial.print(" PROGRAM="); Serial.println(input.program_offset);
  for(uint i = 0; i < 2; ++i)
  {
    const Ps2PioPortDiagnostics &d = input.port[i];
    Serial.print(i ? "NARM-PS2-MOUSE SM=" : "NARM-PS2-KEY SM="); Serial.print(d.sm);
    Serial.print(" PC="); Serial.print(d.pc);
    Serial.print(" FIFO="); Serial.print(d.rx_level);
    Serial.print(" CLKDIV=0x"); Serial.print(d.clkdiv, HEX);
    Serial.print(" EXEC=0x"); Serial.print(d.execctrl, HEX);
    Serial.print(" PINS=0x"); Serial.print(d.pinctrl, HEX);
    Serial.print(" CLK="); Serial.print(d.clock_pin); Serial.print('/');
    Serial.print(d.clock_high); Serial.print('/'); Serial.print(d.clock_output);
    Serial.print(" DATA="); Serial.print(d.data_pin); Serial.print('/');
    Serial.print(d.data_high); Serial.print('/'); Serial.print(d.data_output);
    Serial.print(" FUNC="); Serial.print(d.clock_function); Serial.print('/'); Serial.print(d.data_function);
    Serial.print(" TX="); Serial.print(d.transmitting);
    Serial.print(" RECOVERY="); Serial.println(d.recovering);
  }

  MouseTraceSnapshot mouse_trace = {};
  if(!mouse_runtime_get_trace(mouse_trace)) Serial.println("NARM-MOUSE TRACE_BUSY");
  else
  {
    Serial.print("NARM-MOUSE RX="); Serial.print(mouse_trace.received);
    Serial.print(" INVALID="); Serial.print(mouse_trace.invalid);
    Serial.print(" REPORTS="); Serial.println(mouse_trace.reports);
    for(uint32_t i = 0; i < mouse_trace.byte_count; ++i)
    {
      const MouseByteTrace &b = mouse_trace.bytes[i];
      Serial.print("NARM-MOUSE-RX T="); Serial.print(b.timestamp_us);
      Serial.print(" BYTE=0x"); Serial.print(b.value & 255u, HEX);
      Serial.print(" VALID="); Serial.print((b.value >> 8) & 1u);
      Serial.print(" POS="); Serial.print(b.status & 255u);
      Serial.print(" ID="); Serial.print((b.status >> 8) & 255u);
      Serial.print(" RESYNC="); Serial.print((b.status >> 16) & 1u);
      Serial.print(" STREAM="); Serial.print((b.status >> 17) & 1u);
      Serial.print(" GAP="); Serial.print((b.status >> 18) & 1u);
      Serial.print(" INIT="); Serial.println(b.status >> 24);
    }
    for(uint32_t i = 0; i < mouse_trace.packet_count; ++i)
    {
      const MousePacketTrace &p = mouse_trace.packets[i];
      Serial.print("NARM-MOUSE-PACKET T="); Serial.print(p.timestamp_us);
      Serial.print(" RAW=0x"); Serial.print(p.raw, HEX);
      Serial.print(" ID="); Serial.print(p.device_id);
      Serial.print(" DX="); Serial.print(p.dx);
      Serial.print(" DY="); Serial.print(p.dy);
      Serial.print(" WHEEL="); Serial.print(p.wheel);
      Serial.print(" X="); Serial.print(p.x);
      Serial.print(" Y="); Serial.println(p.y);
    }
  }

  for (uint32_t i = 0u; i < NARM_MAX_PROCESSES; ++i)
  {
    const NativeProcess &process = processes[i];
    if (process.state == NATIVE_PROCESS_EMPTY ||
        process.state == NATIVE_PROCESS_LOADING ||
        process.state == NATIVE_PROCESS_EXITED) continue;
    const uint32_t headroom = narm_stack_headroom(
        (uintptr_t)process.stack.aligned, process.stack.bytes,
        process.lowest_hardware_psp);
    const uint32_t untouched = narm_stack_untouched(process.stack.aligned,
                                                   process.stack.bytes);
    Serial.print("NARM-STACK PID="); Serial.print(process.pid);
    Serial.print(" BYTES="); Serial.print(process.stack.bytes);
    Serial.print(" DATA_BYTES="); Serial.print(process.data.bytes);
    Serial.print(" DATA_LOCATION=");
    Serial.print(allocation_in_sram(process.data) ? "SRAM" : "PSRAM");
    Serial.print(" PSP_HEADROOM="); Serial.print(headroom);
    Serial.print(" FILL_HEADROOM="); Serial.print(untouched);
    Serial.print(" STACK_LOCATION=");
    Serial.println(allocation_in_sram(process.stack) ? "SRAM" : "PSRAM");
    uint32_t pc = 0u;
    const bool pc_valid = narm_saved_pc(process.stack.aligned, process.stack.bytes,
                                      arch_of(process), pc);
    Serial.print("NARM-TASK PID="); Serial.print(process.pid);
    Serial.print(" STATE="); Serial.print((uint32_t)process.state);
    Serial.print(" FOCUSED="); Serial.print(process.focused ? 1u : 0u);
    Serial.print(" MODE="); Serial.print((uint32_t)effective_mode(process));
    Serial.print(" SLICES="); Serial.print(process.cpu_slices);
    Serial.print(" FLAGS=0x"); Serial.print(__atomic_load_n(&process_control_flags[i], __ATOMIC_ACQUIRE), HEX);
    Serial.print(" PC_VALID="); Serial.print(pc_valid ? 1u : 0u);
    Serial.print(" PC=0x"); Serial.print(pc, HEX);
    Serial.print(" FLASH_BASE=0x"); Serial.print((uintptr_t)process.flash_block.aligned, HEX);
    Serial.print(" FLASH_BYTES="); Serial.println(process.flash_block.bytes);
    if (process.psram_code.bytes || process.sram_code.bytes || process.fast_data.bytes)
    {
      Serial.print("NARM-PLACE PID="); Serial.print(process.pid);
      Serial.print(" PSRAM_CODE="); Serial.print(process.psram_code.bytes);
      Serial.print(" SRAM_CODE="); Serial.print(process.sram_code.bytes);
      Serial.print(" FAST_DATA="); Serial.print(process.fast_data.bytes);
      Serial.println(process.fast_data.bytes ? (allocation_in_sram(process.fast_data) ? " SRAM" : " PSRAM") : "");
    }
    if (to_terminal)
      echo_message(" PID " + String(process.pid) + " STACK=" + String(process.stack.bytes) +
                   " PSP_FREE=" + String(headroom) + " FILL_FREE=" + String(untouched));
  }
}

NarmMpuRegion allocation_region(const NativeAllocation &allocation, NarmMpuAccess access)
{
  return {(uintptr_t)allocation.aligned,
          allocation.aligned ? allocation.region_bytes : 0u,
          access};
}

// The complete set of memory a process may touch while it runs.
void process_regions(const NativeProcess &process,
                     NarmMpuRegion (&regions)[NARM_MPU_PROCESS_REGIONS])
{
  regions[0] = {(uintptr_t)process.shared, (uint32_t)sizeof(NativeProcessShared),
                NARM_MPU_READ_ONLY};
  regions[1] = allocation_region(process.flash_block, NARM_MPU_CODE);
  regions[2] = allocation_region(process.psram_code, NARM_MPU_CODE);
  regions[3] = allocation_region(process.sram_code, NARM_MPU_CODE);
  regions[4] = allocation_region(process.data, NARM_MPU_DATA);
  regions[5] = allocation_region(process.fast_data, NARM_MPU_DATA);
  regions[6] = allocation_region(process.stack, NARM_MPU_DATA);
}

enum DispatchOutcome : uint8_t
{
  DISPATCH_CONTINUE,
  DISPATCH_YIELD,
  DISPATCH_TIMESLICE,
  DISPATCH_FOCUS_BOUNDARY,
  DISPATCH_EXIT,
  DISPATCH_FAULT
};

// Run the service a process requested through an SVC gate. Called on the
// firmware stack with the process's MPU regions still loaded, so pointer
// checks see exactly what the process itself may access. In SRAM because it
// runs on every API call.
SRAM_HOT(narm_dispatch_service) DispatchOutcome dispatch_service(NativeProcess &process,
                                                                 int32_t &exit_status,
                                                                 const char *&fault)
{
  uint32_t *frame = arch_of(process).saved_psp;
  // The core stacked this frame using the process's own unprivileged rights.
  // Confirm that before the firmware reads arguments or writes the result.
  if (!narm_mpu_user_access(frame, 8u * sizeof(uint32_t), true))
  {
    fault = "SERVICE CALL WITH AN INVALID STACK";
    return DISPATCH_FAULT;
  }
  // The stacked PC follows the SVC instruction. Only the gate's own stubs may
  // request a service; an SVC anywhere else in the process is a fault.
  const uintptr_t gate = (uintptr_t)narm_gate_begin;
  const uintptr_t pc = frame[6];
  const uintptr_t offset = pc - gate;
  if (pc < gate || (offset % NARM_GATE_STUB_BYTES) != 2u ||
      offset / NARM_GATE_STUB_BYTES >= NARM_GATE_COUNT)
  {
    fault = "SVC OUTSIDE THE SERVICE GATE";
    return DISPATCH_FAULT;
  }
  const uint32_t gate_index = (uint32_t)(offset / NARM_GATE_STUB_BYTES);

  // The stop/close checks formerly made at every API entry.
  const uint32_t flags = __atomic_load_n(&control_flags_of(process), __ATOMIC_ACQUIRE);
  if ((flags & NARM_CONTROL_STOP_REQUESTED) != 0u ||
      (process.close_requested &&
       (int32_t)(millis() - process.close_deadline_ms) >= 0))
  {
    exit_status = NARM_EXIT_USER_TERMINATED;
    return DISPATCH_EXIT;
  }
  if (gate_index == NARM_GATE_TASK_RETURN)
  {
    exit_status = (int32_t)frame[0];
    return DISPATCH_EXIT;
  }

  // Only the process's own context page is accepted as the context argument;
  // anything else becomes nullptr and the service rejects it.
  NativeContextV1 *const own_context = &process.shared->context;
  NativeContextV1 *context =
      (NativeContextV1 *)(uintptr_t)frame[0] == own_context ? own_context : nullptr;
  const uint32_t a1 = frame[1];
  const uint32_t a2 = frame[2];
  const uint32_t a3 = frame[3];
  if (focus_switch_pending && process.focused && process.has_used_gpu &&
      gate_index == NARM_GATE_INVOKE && a1 == NARM_SERVICE_POLL_SYSTEM_EVENT &&
      a3 == 0u && context)
  {
    // Finish this poll when the app next runs, after the focus event is
    // available. Its original SVC frame stays parked with the process.
    process.focus_poll_deferred = true;
    return DISPATCH_FOCUS_BOUNDARY;
  }
  void *const p1 = (void *)(uintptr_t)a1;
  const uint32_t *const words2 = (const uint32_t *)(uintptr_t)a2;

  service_disposition = SERVICE_CONTINUE;
  bool has_result = true;
  int32_t result = 0;
  switch (gate_index)
  {
    case NARM_GATE_INVOKE: result = api_invoke(context, a1, words2, a3); break;
    case NARM_GATE_YIELD: api_yield(context, a1); has_result = false; break;
    case NARM_GATE_EXIT: api_exit(context, (int32_t)a1); has_result = false; break;
    case NARM_GATE_GET_INTERFACE:
    {
      const void *table = api_get_interface(context, a1, (uint16_t)a2, (uint16_t)a3);
      result = (int32_t)(uintptr_t)(table ? process_interface(process, table) : nullptr);
      break;
    }
    case NARM_GATE_KEY_DOWN: result = native_keyboard_key_down(context, a1); break;
    case NARM_GATE_KEY_POLL_EVENT:
      result = native_keyboard_poll_event(context, (NativeKeyboardEventV1 *)p1);
      break;
    case NARM_GATE_KEY_DROPPED_EVENTS:
      result = (int32_t)native_keyboard_dropped_events(context);
      break;
    case NARM_GATE_PS2_KEY_DOWN: result = native_keyboard_ps2_key_down(context, a1, a2); break;
    case NARM_GATE_MOUSE_GET_STATE:
      result = native_mouse_get_state(context, (NativeMouseStateV1 *)p1);
      break;
    case NARM_GATE_MOUSE_POLL_EVENT:
      result = native_mouse_poll_event(context, (NativeMouseEventV1 *)p1);
      break;
    case NARM_GATE_MOUSE_READ_MOTION:
      result = native_mouse_read_motion(context, (NativeMouseMotionV1 *)p1);
      break;
    case NARM_GATE_MOUSE_SET_CURSOR_VISIBLE:
      result = native_mouse_set_cursor_visible(context, a1);
      break;
    case NARM_GATE_MOUSE_SET_RELATIVE_MODE:
      result = native_mouse_set_relative_mode(context, a1);
      break;
    case NARM_GATE_MOUSE_DROPPED_EVENTS:
      result = (int32_t)native_mouse_dropped_events(context);
      break;
    case NARM_GATE_AUDIO_STATUS: result = (int32_t)native_audio_status(context); break;
    case NARM_GATE_AUDIO_VOICES:
      result = native_audio_voices(context, (NativeAudioVoiceV2 *)a1, a2);
      break;
    case NARM_GATE_AUDIO_UNDERRUNS: result = (int32_t)native_audio_underruns(context); break;
    case NARM_GATE_FILE_SUBMIT:
      result = native_file_submit(context, a1, words2, a3);
      if (process.service_retry) return DISPATCH_YIELD;
      break;
    case NARM_GATE_GPU_SUBMIT:
    {
      const bool was_busy = gpu_display_busy();
      result = native_gpu_submit(context, a1, words2, a3);
      if (process.service_retry) return DISPATCH_YIELD;
      if (result >= 0) process.has_used_gpu = true;
      if (!was_busy && result == NARM_SERVICE_OK && gpu_display_busy())
      {

        // This slot and any validated output range remain owned by the
        // sleeping caller until the checked reply or timeout arrives.
        gpu_caller = &process;
        return DISPATCH_YIELD;
      }
      break;
    }
    default:
      fault = "UNKNOWN SERVICE GATE";
      return DISPATCH_FAULT;
  }
  if (has_result) frame[0] = (uint32_t)result;

  if (service_disposition == SERVICE_EXIT)
  {
    exit_status = process.exit_status;
    return DISPATCH_EXIT;
  }
  if (service_disposition == SERVICE_END_SLICE) return DISPATCH_YIELD;
  // The timer marks the end of each 5 ms slice here while a service runs;
  // PendSV only preempts process code.
  if ((__atomic_load_n(&control_flags_of(process), __ATOMIC_ACQUIRE) &
       NARM_CONTROL_YIELD_REQUESTED) != 0u)
    return DISPATCH_TIMESLICE;
  return DISPATCH_CONTINUE;
}

// Resume the process until its slice ends. Services it requests through the
// gate run here, on the firmware stack, between resumes. In SRAM with
// dispatch_service and the trampoline, so each API call's round trip never
// fetches from flash.
SRAM_HOT(narm_run_slice) DispatchOutcome run_slice(NativeProcess &process,
                                                   int32_t &exit_status,
                                                   const char *&fault,
                                                   bool &cpu_fault)
{
  NativeArchContext &arch = arch_of(process);
  if (process.service_retry)
  {
    process.service_retry = false;
    const DispatchOutcome outcome = dispatch_service(process, exit_status, fault);
    if (outcome != DISPATCH_CONTINUE) return outcome;
  }
  if (process.focus_poll_deferred)
  {
    // The dispatcher checked this frame before parking the SVC. The app
    // has not run or changed its stack since then.
    arch.saved_psp[0] = pop_system_event(process);
    process.focus_poll_deferred = false;
  }
  for (;;)
  {
    native_fault_checkpoint(NARM_PHASE_NATIVE);
    narm_arch_switch_reason = NARM_ARCH_SWITCH_NONE;
    __atomic_store_n(&narm_arch_current_context, &arch, __ATOMIC_RELEASE);
    const uint32_t reason = narm_arch_resume(&arch);
    __atomic_store_n(&narm_arch_current_context,
                     (NativeArchContext *)nullptr, __ATOMIC_RELEASE);
    native_fault_checkpoint(NARM_PHASE_SCHEDULER);
    if (reason == NARM_ARCH_SWITCH_SVC)
    {
      if ((uintptr_t)arch.saved_psp < scheduler_lowest_hardware_psp &&
          (uintptr_t)arch.saved_psp >= scheduler_stack_begin)
        scheduler_lowest_hardware_psp = (uintptr_t)arch.saved_psp;
      const DispatchOutcome outcome = dispatch_service(process, exit_status, fault);
      if (outcome == DISPATCH_CONTINUE) continue;
      return outcome;
    }
    if (reason == NARM_ARCH_SWITCH_TIMESLICE) return DISPATCH_TIMESLICE;
    cpu_fault = reason == NARM_ARCH_SWITCH_FAULT;
    fault = "UNEXPECTED CONTEXT SWITCH";
    return DISPATCH_FAULT;
  }
}

const char *describe_cpu_fault(uint32_t cfsr, uint32_t hfsr)
{
  if (cfsr & (1u << 0)) return "EXECUTED OUTSIDE ITS CODE";
  if (cfsr & (1u << 1)) return "ACCESSED MEMORY OR A PERIPHERAL IT DOES NOT OWN";
  if (cfsr & ((1u << 3) | (1u << 4) | (1u << 5))) return "INVALID STACK POINTER";
  if (cfsr & (1u << 20)) return "STACK OVERFLOW";
  if (cfsr & (1u << 19)) return "USED A PRIVILEGED COPROCESSOR";
  if (cfsr & (1u << 16)) return "UNDEFINED INSTRUCTION";
  if (cfsr & ((1u << 17) | (1u << 18))) return "INVALID EXECUTION STATE";
  if (cfsr & (1u << 24)) return "UNALIGNED ACCESS";
  if (cfsr & (1u << 25)) return "DIVIDE BY ZERO";
  if (cfsr & 0xff00u) return "BUS ERROR";
  if (hfsr & (1u << 31)) return "BREAKPOINT";
  return "HARD FAULT";
}

// Report a crashed process. Runs while its MPU regions are still loaded so the
// stacked PC is read only if the process itself could read it.
void report_process_fault(NativeProcess &process, const char *what, bool cpu_fault)
{
  NativeArchFaultInfo info = {};
  if (cpu_fault)
  {
    info.cfsr = narm_arch_fault_info.cfsr;
    info.hfsr = narm_arch_fault_info.hfsr;
    info.mmfar = narm_arch_fault_info.mmfar;
    info.bfar = narm_arch_fault_info.bfar;
    info.psp = narm_arch_fault_info.psp;
    info.exc_return = narm_arch_fault_info.exc_return;
    what = describe_cpu_fault(info.cfsr, info.hfsr);
  }
  const uint32_t *frame = cpu_fault ? (const uint32_t *)(uintptr_t)info.psp
                                    : arch_of(process).saved_psp;
  const bool frame_valid = narm_mpu_user_access(frame, 8u * sizeof(uint32_t), false);
  const uint32_t pc = frame_valid ? frame[6] : 0u;

  Serial.print("\nNARM FAULT PID="); Serial.print(process.pid);
  Serial.print(" NAME="); Serial.print(process.name[0] ? process.name : "<unnamed>");
  Serial.print(" CAUSE="); Serial.print(what);
  Serial.print(" PC=");
  if (frame_valid) { Serial.print("0x"); Serial.print(pc, HEX); }
  else Serial.print("UNAVAILABLE");
  if (cpu_fault)
  {
    Serial.print(" CFSR=0x"); Serial.print(info.cfsr, HEX);
    Serial.print(" HFSR=0x"); Serial.print(info.hfsr, HEX);
    if (info.cfsr & (1u << 7)) { Serial.print(" MMFAR=0x"); Serial.print(info.mmfar, HEX); }
    if (info.cfsr & (1u << 15)) { Serial.print(" BFAR=0x"); Serial.print(info.bfar, HEX); }
    Serial.print(" PSP=0x"); Serial.print(info.psp, HEX);
  }
  Serial.print(" FLASH=0x"); Serial.println((uint32_t)(uintptr_t)process.flash_block.aligned, HEX);
  echo_message(String("=>PID ") + String(process.pid) + " " +
               (process.name[0] ? process.name : "PROGRAM") + " CRASHED: " + what);
}

} // namespace

bool native_serial_dispatch(const char *line)
{
  const NativeSerialCommand command = narm_serial_command(line);
  if (command == NARM_SERIAL_NONE) return false;
  native_fault_checkpoint(NARM_PHASE_SERIAL);
  if (command == NARM_SERIAL_DIAG)
  {
    print_native_memory_diagnostics(false);
    print_store_diagnostics();
  }
  else if (command == NARM_SERIAL_CAPTURE_TEST) native_fault_selftest();
  else if (command == NARM_SERIAL_FOCUS)
    Serial.println(native_request_focus_next() ? "NARM-SERIAL FOCUS queued" : "NARM-SERIAL FOCUS unavailable");
  else if (command == NARM_SERIAL_CLOSE)
    Serial.println(native_request_stop() ? "NARM-SERIAL CLOSE queued" : "NARM-SERIAL no focused task");
  else
    Serial.println("NARM-SERIAL commands: NARM DIAG | NARM FOCUS | NARM CLOSE | NARM HELP | NARM CAPTURE TEST (reboots; send newline)");
  return true;
}

bool native_audio_program(uint32_t index, uint32_t &pid, const char *&name,
                          uint32_t &voices, uint32_t &playing, uint32_t &volume)
{
  if (index >= NARM_MAX_PROCESSES) return false;
  NativeProcess &process = processes[index];
  if (process.state == NATIVE_PROCESS_EMPTY || !process.audio_registered) return false;
  pid = process.pid;
  name = process.name;
  voices = audio_table_voice_count((uint8_t)index);
  playing = audio_table_playing((uint8_t)index);
  volume = process.program_volume_percent;
  return true;
}

bool native_audio_set_program_volume(uint32_t pid, uint32_t percent)
{
  if (percent > 100u) return false;
  for (NativeProcess &process : processes)
  {
    if (process.state == NATIVE_PROCESS_EMPTY || process.pid != pid) continue;
    process.program_volume_percent = (uint8_t)percent;
    apply_process_volume(process);
    return true;
  }
  return false;
}

// Loads an image as a new process. With `focus` the new process takes screen
// and keyboard focus; without it focus stays where it is.
NarmStatus run_sd_image(const String &path, bool focus, NativeProcess *&loaded,
                        NativeProcess *reserved = nullptr)
{
  loaded = nullptr;
  if (usb_storage_active() || screenshot_busy() || install.process != reserved) return last_status = NARM_ERR_BUSY;
  FirmwareFile file;
  uint64_t size = 0;
  {
    SdBusGuard sdBusGuard;
    if (sdEnsureReady() != 1)
    {
      last_status = NARM_ERR_IO;
      return last_status;
    }

    file = SD.open(path.c_str(), FIRMWARE_FILE_READ);
    if (!file)
    {
      last_status = NARM_ERR_IO;
      return last_status;
    }

    size = file.fileSize();
    if (size > UINT32_MAX)
    {
      file.close();
      last_status = NARM_ERR_SIZE;
      return last_status;
    }
  }

  NarmReader reader = {&file, (uint32_t)size, sd_read_at};
  last_status = load_process(reader, path, FILE_IO_SD, loaded, reserved);
  {
    SdBusGuard sdBusGuard;
    file.close();
  }
  if (last_status != NARM_OK) loaded = nullptr;
  if (focus && loaded) set_process_focus(loaded);
  return last_status;
}

NarmStatus run_fs_image(const String &path, bool focus, NativeProcess *&loaded,
                        NativeProcess *reserved = nullptr)
{
  loaded = nullptr;
  if (usb_storage_active() || screenshot_busy() || install.process != reserved) return last_status = NARM_ERR_BUSY;
  if (!flash_storage_begin())
  {
    last_status = NARM_ERR_IO;
    return last_status;
  }
  String normalized = path;
  if (!normalized.startsWith("/"))
  {
    normalized = "/" + normalized;
  }

  File file = FatFS.open(normalized, "r");
  if (!file)
  {
    last_status = NARM_ERR_IO;
    return last_status;
  }

  size_t size = file.size();
  if (size > UINT32_MAX)
  {
    file.close();
    last_status = NARM_ERR_SIZE;
    return last_status;
  }

  NarmReader reader = {&file, (uint32_t)size, fs_read_at};
  last_status = load_process(reader, normalized, FILE_IO_FLASH, loaded, reserved);
  file.close();
  if (last_status != NARM_OK) loaded = nullptr;
  if (focus && loaded) set_process_focus(loaded);
  return last_status;
}

bool native_launch_pending() { return install.process != nullptr; }

static void complete_spawn(NativeProcess &parent, NativeProcess *child,
                           bool background, NarmStatus status)
{
  if (status == NARM_OK && child && child != &parent)
  {
    child->parent_pid = parent.pid;
    if (background)
    {
      child->selected_mode = NARM_RUN_MODE_BACKGROUND;
      update_process_audio_pause(*child);
    }
    parent.spawn_result = (int32_t)child->pid;
  }
  else parent.spawn_result = status == NARM_OK ? NARM_SERVICE_ERR_BUSY : (int32_t)status;
  // The parent has not run since its spawn call. Its saved service frame
  // was checked against its MPU regions when the call was dispatched.
  arch_of(parent).saved_psp[0] = (uint32_t)parent.spawn_result;
}

void native_install_poll()
{
  NativeProcess *reserved = install.process;
  if (!reserved) return;
  NativeProcess *parent = find_process_by_pid(install.parent_pid);
  const bool cancel = install.parent_pid && (!parent || parent->close_requested);
  const NarmStoreStatus step = cancel ? NARM_STORE_SOURCE_ERROR
                                     : narm_store_install_step(install.job, nullptr);
  // Reserve the final progress step for the directory commit.
  const uint32_t total = install.job.entry.sector_count + 1u;
  if (step == NARM_STORE_PENDING)
  {
    store_progress(install.job.done, total);
    return;
  }

  release_allocation(install.source.buffer);
  NativeProcess *child = nullptr;
  NarmStatus status = cancel ? NARM_ERR_BUSY : NARM_ERR_IO;
  if (step == NARM_STORE_OK)
  {
    store_progress(total, total);
    echo_message("=>Installed in " + String(millis() - install.started_ms) + " ms");
    const String path(reserved->program_path);
    const bool focus = !install.background && (!parent || parent->focused);
    status = reserved->program_storage == FILE_IO_SD
        ? run_sd_image(path, focus, child, reserved)
        : run_fs_image(path, focus, child, reserved);
  }
  else if (!cancel) echo_message(String("=>NARM: ") + store_status_string(step));

  if (reserved->state == NATIVE_PROCESS_LOADING) release_process(*reserved);
  if (parent) complete_spawn(*parent, child, install.background, status);
  else if (!cancel)
  {
    if (child) echo_message("=>NARM PROGRAM STARTED AS PID " + String(child->pid) + ".");
    else echo_message(String("=>NARM ERROR: ") + narm_status_string(status));
  }
  last_status = status;
  install = {};
}

NarmStatus native_run_sd(const String &path)
{
  NativeProcess *loaded = nullptr;
  return run_sd_image(path, true, loaded);
}

NarmStatus native_run_fs(const String &path)
{
  NativeProcess *loaded = nullptr;
  return run_fs_image(path, true, loaded);
}

NarmStatus native_last_status()
{
  return last_status;
}

int32_t native_last_exit_status()
{
  return last_exit_status;
}

uint32_t native_running_processes()
{
  if (!process_table_initialized)
  {
    return 0;
  }

  uint32_t count = 0;
  for (uint32_t i = 0; i < NARM_MAX_PROCESSES; ++i)
  {
    if (process_is_live(processes[i])) ++count;
  }
  return count;
}

bool native_request_stop()
{
  const uint32_t pid = __atomic_load_n(&scheduler_focused_pid, __ATOMIC_ACQUIRE);
  if (pid == 0u) return false;
  __atomic_fetch_add(&scheduler_command_requests[2], 1u, __ATOMIC_RELAXED);
  critical_section_enter_blocking(&scheduler_command_lock);
  scheduler_close_requested_pid = pid;
  __atomic_fetch_or(&narm_arch_scheduler_commands,
                    SCHEDULER_COMMAND_CLOSE_FOCUSED,
                    __ATOMIC_ACQ_REL);
  critical_section_exit(&scheduler_command_lock);
  scheduler_request_active_safepoint(NARM_CONTROL_YIELD_REQUESTED);
  scheduler_signal_core0();
  return true;
}

bool native_request_focus_next()
{
  __atomic_fetch_add(&scheduler_command_requests[0], 1u, __ATOMIC_RELAXED);
  __atomic_fetch_add(&scheduler_focus_steps, 1u, __ATOMIC_RELEASE);
  scheduler_request_active_safepoint(
      (uint32_t)NARM_CONTROL_YIELD_REQUESTED);
  scheduler_signal_core0();
  return true;
}

bool native_request_toggle_mode()
{
  __atomic_fetch_add(&scheduler_command_requests[1], 1u, __ATOMIC_RELAXED);
  const uint32_t pid = __atomic_load_n(&scheduler_focused_pid, __ATOMIC_ACQUIRE);
  if (pid == 0u) return false;
  critical_section_enter_blocking(&scheduler_command_lock);
  scheduler_mode_requested_pid = pid;
  __atomic_fetch_or(&narm_arch_scheduler_commands,
                    SCHEDULER_COMMAND_TOGGLE_MODE,
                    __ATOMIC_ACQ_REL);
  critical_section_exit(&scheduler_command_lock);
  scheduler_request_active_safepoint(
      (uint32_t)NARM_CONTROL_YIELD_REQUESTED);
  scheduler_signal_core0();
  return true;
}

bool native_request_volume_step(int direction)
{
  // Keyboard core. Steps accumulate, so fast repeats are not lost; Core 0
  // applies them to whichever program is focused when it next schedules.
  if (__atomic_load_n(&scheduler_focused_pid, __ATOMIC_ACQUIRE) == 0u) return false;
  __atomic_fetch_add(&scheduler_volume_steps, direction > 0 ? 1 : -1, __ATOMIC_ACQ_REL);
  __atomic_fetch_or(&narm_arch_scheduler_commands, SCHEDULER_COMMAND_VOLUME,
                    __ATOMIC_ACQ_REL);
  scheduler_request_active_safepoint((uint32_t)NARM_CONTROL_YIELD_REQUESTED);
  scheduler_signal_core0();
  return true;
}

void native_scheduler_begin()
{
  if (scheduler_initialized) return;
  initialize_process_table();
  native_fault_begin();
  scheduler_initialized = true;
  critical_section_init(&scheduler_command_lock);
  // PendSV must run after peripheral IRQ handlers return to Thread/PSP. At
  // reset priority zero it instead preempts the timer ISR on MSP, and the
  // trampoline correctly rejects that handler frame, losing every switch.
  exception_set_priority(PENDSV_EXCEPTION, PICO_LOWEST_EXCEPTION_PRIORITY);
  exception_set_priority(SVCALL_EXCEPTION, 0x80u);
  // Explicit eager FP stacking preserves s0-s15/FPSCR on every context switch
  // without leaving a lazy firmware MSP frame live while restoring an app.
  m33_hw->fpccr = (m33_hw->fpccr | M33_FPCCR_ASPEN_BITS) &
                  ~M33_FPCCR_LSPEN_BITS;
  __dsb();
  __isb();
  exception_set_exclusive_handler(SVCALL_EXCEPTION, narm_arch_svcall_handler);
  exception_set_exclusive_handler(PENDSV_EXCEPTION, narm_arch_pendsv_handler);

  const int32_t doorbell = multicore_doorbell_claim_unused(1u << 0, false);
  if (doorbell >= 0)
  {
    __atomic_store_n(&scheduler_doorbell, doorbell, __ATOMIC_RELEASE);
    irq_add_shared_handler(SIO_IRQ_BELL,
                           scheduler_doorbell_irq,
                           PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
    irq_set_enabled(SIO_IRQ_BELL, true);
  }
  scheduler_timer_started = add_repeating_timer_us(-5000,
                                                    scheduler_timer_callback,
                                                    nullptr,
                                                    &scheduler_timer);
  scheduler_selftest_passed = scheduler_timer_started &&
                              scheduler_preemption_selftest();
  const char *result = scheduler_selftest_passed ? "OK" : "FAILED";
  Serial.print("NARM MT-R3: scheduler self-test ");
  Serial.println(result);
  echo_message(String("=>NARM MT-R3: scheduler self-test ") + result);

  // Fail closed: without hardware isolation no NARM program is loaded.
  const bool isolated = narm_mpu_begin((uintptr_t)narm_gate_begin, (uintptr_t)narm_gate_end) &&
                        (uintptr_t)(narm_gate_end - narm_gate_begin) >=
                          NARM_GATE_COUNT * NARM_GATE_STUB_BYTES;
  scheduler_selftest_passed = scheduler_selftest_passed && isolated;
  Serial.print("NARM ISOLATION: ");
  Serial.print(isolated ? "MPU ON" : "UNAVAILABLE; NARM PROGRAMS DISABLED");
  Serial.print(" REGIONS="); Serial.print(narm_mpu_region_count());
  Serial.print(" GATE=0x"); Serial.println((uint32_t)(uintptr_t)narm_gate_begin, HEX);
  echo_message(isolated ? "=>NARM ISOLATION: MPU ON"
                        : "=>NARM ISOLATION UNAVAILABLE; PROGRAMS DISABLED");
  Serial.println("NARM LIVE-R2: core/input/task trace; serial NARM DIAG/FOCUS/CLOSE");
  Serial.println("NARM FAULT-R7: retained context; NARM CAPTURE TEST intentionally reboots");
  native_fault_print_report();
}

void apply_pending_focus_switch()
{
  __atomic_fetch_sub(&scheduler_focus_steps, 1u, __ATOMIC_ACQ_REL);
  focus_switch_pending = false;
  ++scheduler_commands_applied;
  native_focus_next();
}

void poll_focus_switch()
{
  if (__atomic_load_n(&scheduler_focus_steps, __ATOMIC_ACQUIRE) == 0u) return;
  if (!focus_switch_pending)
  {
    focus_switch_pending = true;
    focus_switch_deadline_ms = millis() + FOCUS_BOUNDARY_GRACE_MS;
  }
  const NativeProcess *outgoing = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
  // An overlapped present or a sleep can be in the middle of a prepared
  // frame. Prefer the app's system-event poll over either of those points.
  if (!outgoing || !outgoing->has_used_gpu || usb_storage_active() ||
      (int32_t)(millis() - focus_switch_deadline_ms) >= 0)
    apply_pending_focus_switch();
}

void native_gpu_poll()
{
  gpu_display_poll();
  if (gpu_caller && !gpu_display_busy())
  {
    arch_of(*gpu_caller).saved_psp[0] = gpu_display_succeeded()
        ? NARM_SERVICE_OK : NARM_SERVICE_ERR_DEVICE;
    gpu_caller = nullptr;
  }
}

void native_scheduler_poll()
{
  native_scheduler_begin();
  native_fault_heartbeat();
  if (memory_trace_enabled && Serial &&
      (int32_t)(millis() - memory_trace_deadline_ms) >= 0)
  {
    native_fault_checkpoint(NARM_PHASE_TRACE);
    print_native_memory_diagnostics(false);
    memory_trace_deadline_ms = millis() + 2000u;
  }
  native_fault_checkpoint(NARM_PHASE_SCHEDULER);
  critical_section_enter_blocking(&scheduler_command_lock);
  const uint32_t commands = __atomic_exchange_n(&narm_arch_scheduler_commands,
                                                 0u,
                                                 __ATOMIC_ACQ_REL);
  const uint32_t close_pid = scheduler_close_requested_pid;
  const uint32_t mode_pid = scheduler_mode_requested_pid;
  scheduler_close_requested_pid = scheduler_mode_requested_pid = 0u;
  critical_section_exit(&scheduler_command_lock);
  if (commands != 0u) ++scheduler_commands_applied;
  NanoGpu &gpu = gpu_display_client();
  poll_focus_switch();
  if ((commands & SCHEDULER_COMMAND_TOGGLE_MODE) != 0u)
  {
    NativeProcess *changing = find_process_by_pid(mode_pid);
    if (changing)
      native_task_set_mode(mode_pid,
          effective_mode(*changing) == NARM_RUN_MODE_BACKGROUND
            ? NARM_RUN_MODE_FOREGROUND : NARM_RUN_MODE_BACKGROUND);
  }
  if ((commands & SCHEDULER_COMMAND_CLOSE_FOCUSED) != 0u)
  {
    // Target the instance focused when F4 was pressed, even if an F2 command
    // was collected in the same scheduling boundary.
    NativeProcess *closing = find_process_by_pid(close_pid);
    if (closing)
    {
      if (!closing->close_requested)
      {
        closing->close_requested = true;
        closing->close_deadline_ms = millis() + 250u;
        push_system_event(*closing, NARM_EVENT_CLOSE_REQUESTED);
      }
    }
  }
  if ((commands & SCHEDULER_COMMAND_VOLUME) != 0u)
  {
    const int32_t steps = __atomic_exchange_n(&scheduler_volume_steps, 0, __ATOMIC_ACQ_REL);
    NativeProcess *target = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
    if (target && steps != 0)
    {
      int32_t percent = (int32_t)target->program_volume_percent +
                        steps * (int32_t)NARM_PROGRAM_VOLUME_STEP_PERCENT;
      if (percent < 0) percent = 0;
      if (percent > 100) percent = 100;
      target->program_volume_percent = (uint8_t)percent;
      apply_process_volume(*target);
      system_overlay_show_volume(target->pid, target->name, (uint32_t)percent,
                                 target->audio_registered);
    }
  }
  // The previous owner's swap can still have an unread reply. Keep polling
  // it while letting the terminal and background work continue; the newly
  // focused app starts only after the GPU reply stream is ready.
  const bool display_reserved = gpu_display_busy() || screenshot_busy();
  const bool display_handoff_busy = gpu.handoff_pending() &&
                                   (display_reserved || gpu.frame_ready() == NanoGpu::FrameBusy);
  // When the banner leaves, programs that redraw only changed areas would
  // otherwise keep its pixels. Ask the focused program for a full repaint.
  if (!display_reserved && system_overlay_poll())
  {
    NativeProcess *repaint = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
    if (repaint) push_system_event(*repaint, NARM_EVENT_REDRAW_REQUESTED);
  }
  NativeProcess *focused = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
  NativeProcess *selected = nullptr;
  const bool storage_mode = usb_storage_active();
  const uint32_t storage_owner = usb_storage_owner_pid();
  const auto storage_allows = [storage_mode, storage_owner](const NativeProcess &process)
  {
    return !storage_mode || (storage_owner != 0u && process.pid == storage_owner);
  };

  if (focused && !display_handoff_busy && storage_allows(*focused) &&
      process_runnable(*focused) &&
      foreground_budget < 4u)
  {
    selected = focused;
    ++foreground_budget;
  }
  else
  {
    foreground_budget = 0u;
    const bool background_due = focused != nullptr ||
                                time_us_64() >= terminal_background_due_us;
    for (uint32_t checked = 0; background_due && checked < NARM_MAX_PROCESSES; ++checked)
    {
      scheduler_cursor = (scheduler_cursor + 1u) % NARM_MAX_PROCESSES;
      NativeProcess &candidate = processes[scheduler_cursor];
      if (&candidate != focused && storage_allows(candidate) &&
          process_runnable(candidate) &&
          (candidate.close_requested ||
           effective_mode(candidate) == NARM_RUN_MODE_BACKGROUND))
      {
        selected = &candidate;
        break;
      }
    }
    if (!selected && focused && !display_handoff_busy &&
        storage_allows(*focused) && process_runnable(*focused)) selected = focused;
  }
  if (!selected) return;

  selected->state = NATIVE_PROCESS_RUNNING;
  uint32_t &control_flags = control_flags_of(*selected);
  // Start the slice with a clear timeslice bit; the timer sets it again
  // within 5 ms.
  __atomic_fetch_and(&control_flags, ~((uint32_t)NARM_CONTROL_YIELD_REQUESTED),
                     __ATOMIC_ACQ_REL);
  __atomic_store_n(&scheduler_active_control_flags, &control_flags,
                   __ATOMIC_RELEASE);
  __atomic_store_n(&active_process, selected, __ATOMIC_RELEASE);
  scheduler_stack_begin = (uintptr_t)selected->stack.aligned;
  scheduler_stack_end = scheduler_stack_begin + selected->stack.bytes;
  scheduler_lowest_hardware_psp = selected->lowest_hardware_psp;
  ++selected->cpu_slices;
  native_fault_process(selected->pid);

  NativeArchContext &arch = arch_of(*selected);
  NarmMpuRegion regions[NARM_MPU_PROCESS_REGIONS];
  process_regions(*selected, regions);
  DispatchOutcome outcome = DISPATCH_FAULT;
  int32_t exit_status = 0;
  const char *fault = "MPU REGIONS COULD NOT BE LOADED";
  bool cpu_fault = false;
  if (narm_mpu_load_process(regions, NARM_MPU_PROCESS_REGIONS))
    outcome = run_slice(*selected, exit_status, fault, cpu_fault);
  // Diagnose while the regions are loaded, then return the MPU to the
  // firmware-only map before any process memory can be released or reused.
  if (outcome == DISPATCH_FAULT) report_process_fault(*selected, fault, cpu_fault);
  narm_mpu_clear_process();
  native_fault_process(0u);
  __atomic_store_n(&scheduler_active_control_flags, (uint32_t *)nullptr,
                   __ATOMIC_RELEASE);
  __atomic_store_n(&active_process, (NativeProcess *)nullptr, __ATOMIC_RELEASE);
  if (outcome != DISPATCH_FAULT)
  {
    // saved_psp is the hardware frame itself; compare it with the timer's
    // PSP samples.
    const uintptr_t hardware_psp = (uintptr_t)arch.saved_psp;
    selected->lowest_hardware_psp = scheduler_lowest_hardware_psp;
    if (hardware_psp >= scheduler_stack_begin &&
        hardware_psp < selected->lowest_hardware_psp)
      selected->lowest_hardware_psp = hardware_psp;
  }
  if (outcome == DISPATCH_TIMESLICE) ++scheduler_timeslices;
  else if (outcome == DISPATCH_YIELD) ++scheduler_yields;

  if (!focused && selected != focused)
    terminal_background_due_us = time_us_64() + 20000u;

  if (outcome == DISPATCH_FAULT)
  {
    // Only this process ends; the firmware and every other process continue.
    finish_process(*selected, NARM_EXIT_FAULT);
    return;
  }
  if (outcome == DISPATCH_EXIT)
  {
    const bool chain = selected->launch_requested &&
                       exit_status == NARM_EXIT_CHAIN_EXEC;
    String chain_path;
    uint32_t chain_storage = 0u;
    if (chain)
    {
      chain_path = String(selected->launch_path);
      chain_storage = selected->launch_storage;
    }
    finish_process(*selected, exit_status);
    if (chain && chain_path.length() != 0u)
    {
      if (chain_storage == 1u) native_run_sd(chain_path);
      else native_run_fs(chain_path);
    }
    return;
  }
  if (selected != gpu_caller && selected->close_requested &&
      (int32_t)(millis() - selected->close_deadline_ms) >= 0)
  {
    finish_process(*selected, NARM_EXIT_USER_TERMINATED);
    return;
  }
  if (outcome == DISPATCH_FOCUS_BOUNDARY) apply_pending_focus_switch();
  if (selected->spawn_requested)
  {
    selected->spawn_requested = false;
    const bool background = selected->spawn_background;
    selected->spawn_background = false;
    NativeProcess *child = nullptr;
    const NarmStatus status = selected->launch_storage == 1u
        ? run_sd_image(String(selected->launch_path), !background, child)
        : run_fs_image(String(selected->launch_path), !background, child);
    if (status == NARM_INSTALL_PENDING)
    {
      install.parent_pid = selected->pid;
      install.background = background;
    }
    else complete_spawn(*selected, child, background, status);
  }
  if (selected->state == NATIVE_PROCESS_RUNNING)
    selected->state = (!selected->focused &&
                       effective_mode(*selected) == NARM_RUN_MODE_FOREGROUND)
                        ? NATIVE_PROCESS_SUSPENDED
                        : NATIVE_PROCESS_READY;
}

bool native_focus_next()
{
  if (usb_storage_active()) return false;
  NativeProcess *current = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
  NativeProcess *next = next_live_process(current);
  if (current || next) set_process_focus(next);
  else system_overlay_show_focus(0u, "TERMINAL", NARM_RUN_MODE_FOREGROUND);
  return true;
}

bool native_toggle_focused_mode()
{
  NativeProcess *process = __atomic_load_n(&focused_process, __ATOMIC_ACQUIRE);
  if (!process) return false;
  process->selected_mode = effective_mode(*process) == NARM_RUN_MODE_BACKGROUND
                             ? NARM_RUN_MODE_FOREGROUND
                             : NARM_RUN_MODE_BACKGROUND;
  update_process_audio_pause(*process);
  push_system_event(*process, NARM_EVENT_MODE_CHANGED);
  system_overlay_show_mode(process->pid, process->name,
                           process->selected_mode, effective_mode(*process));
  return true;
}

bool native_close_focused() { return native_request_stop(); }

uint32_t native_focused_pid()
{
  return __atomic_load_n(&scheduler_focused_pid, __ATOMIC_ACQUIRE);
}

bool native_terminal_has_focus() { return terminal_has_focus; }

void native_scheduler_print_diagnostics()
{
  const auto report = [](const String &line)
  {
    Serial.println(line);
    echo_message(line);
  };
  Ps2KeyboardDiagnostics keyboard = {};
  ps2_keyboard_get_diagnostics(keyboard);
  report(String("=>NARM MT-R3 SELFTEST=") +
         (scheduler_selftest_passed ? "OK" : "FAILED"));
  report(" TIMER=" + String(scheduler_timer_started ? "ON" : "OFF") +
         " CORE=" + String((uint32_t)scheduler_timer_core) +
         " TICKS=" + String((uint32_t)scheduler_timer_ticks) +
         " PENDSV=" + String(exception_get_priority(PENDSV_EXCEPTION)));
  report(" SLICES=" + String(scheduler_timeslices) +
         " YIELDS=" + String(scheduler_yields) +
         " COMMANDS=" + String(scheduler_commands_applied));
  report(" PS2 BYTES=" + String(keyboard.received_bytes) +
         " RECOVERIES=" + String(keyboard.recoveries) +
         " LAST=0x" + String(keyboard.last_transition, HEX));
  report(" ALT F2/F3/F4=" + String(keyboard.shortcut_presses[0]) + "/" +
         String(keyboard.shortcut_presses[1]) + "/" +
         String(keyboard.shortcut_presses[2]));
  report(" REQUESTS=" + String(__atomic_load_n(&scheduler_command_requests[0], __ATOMIC_ACQUIRE)) + "/" +
         String(__atomic_load_n(&scheduler_command_requests[1], __ATOMIC_ACQUIRE)) + "/" +
         String(__atomic_load_n(&scheduler_command_requests[2], __ATOMIC_ACQUIRE)) +
         " PENDING=0x" + String((uint32_t)__atomic_load_n(&narm_arch_scheduler_commands, __ATOMIC_ACQUIRE), HEX));
  print_native_memory_diagnostics(true);
}

void native_memory_trace_enable(bool enabled)
{
  native_fault_trace_enable(enabled);
  memory_trace_enabled = enabled;
  memory_trace_deadline_ms = millis();
}

void native_core1_checkpoint(NativeCore1Stage stage)
{
  // Only Core 1 writes these fixed SRAM words. Core 0 takes approximate,
  // lock-free diagnostic snapshots; no process pointer is shared here.
  __atomic_store_n(&core1_progress_stage, (uint32_t)stage, __ATOMIC_RELAXED);
  if (stage == NARM_CORE1_FLASH)
  {
    __atomic_store_n(&core1_progress_last_ms, millis(), __ATOMIC_RELAXED);
    __atomic_store_n(&core1_progress_loops,
                     __atomic_load_n(&core1_progress_loops, __ATOMIC_RELAXED) + 1u,
                     __ATOMIC_RELAXED);
  }
  const uint32_t free_stack = rp2040.getFreeStack();
  if (free_stack < __atomic_load_n(&core1_min_stack_free, __ATOMIC_RELAXED))
    __atomic_store_n(&core1_min_stack_free, free_stack, __ATOMIC_RELAXED);
}

uint32_t native_task_count() { return native_running_processes(); }

bool native_task_info(uint32_t index, NativeTaskInfo &info)
{
  uint32_t seen = 0;
  for (uint32_t i = 0; i < NARM_MAX_PROCESSES; ++i)
  {
    NativeProcess &process = processes[i];
    if (!process_is_live(process)) continue;
    if (seen++ != index) continue;
    info.pid = process.pid;
    info.state = process.state;
    info.selected_mode = process.selected_mode;
    info.effective_mode = effective_mode(process);
    info.focused = process.focused;
    info.flash_bytes = process.flash_block.bytes;
    info.psram_bytes = info.sram_bytes = 0u;
    const NativeAllocation *allocations[] = {&process.psram_code, &process.sram_code,
                                             &process.data, &process.fast_data, &process.stack};
    for (const NativeAllocation *allocation : allocations)
      (allocation_in_sram(*allocation) ? info.sram_bytes : info.psram_bytes) +=
          allocation->region_bytes;
    info.cpu_slices = process.cpu_slices;
    memcpy(info.name, process.name, sizeof(info.name));
    return true;
  }
  return false;
}

void native_memory_totals(NativeMemoryTotals &totals)
{
  totals = {};
  totals.psram_bytes = narm_psram_arena.bytes;
  totals.psram_free = native_arena_free_bytes(narm_psram_arena);
  totals.psram_used = totals.psram_bytes - totals.psram_free;
  totals.sram_bytes = narm_sram_arena.bytes + narm_fast_sram_arena.bytes;
  totals.sram_free = native_arena_free_bytes(narm_sram_arena) +
                     native_arena_free_bytes(narm_fast_sram_arena);
  totals.sram_used = totals.sram_bytes - totals.sram_free;
  totals.store_ready = store_begin();
  if (!totals.store_ready) return;
  const uint32_t sector = NARM_STORE_SECTOR_BYTES;
  const uint8_t *store = (const uint8_t *)(XIP_BASE + NARM_STORE_FLASH_OFFSET);
  totals.flash_unused = narm_store_free_sectors() * sector;
  for (uint32_t i = 0; i < narm_store_entry_count(); ++i)
  {
    const NarmStoreEntry &entry = *narm_store_entry(i);
    const uint32_t bytes = (entry.block_bytes + sector - 1u) / sector * sector;
    totals.flash_bytes += bytes;
    (store_block_in_use(nullptr, store + entry.first_sector * sector, entry.block_bytes)
         ? totals.flash_used : totals.flash_idle) += bytes;
  }
  totals.flash_bytes += totals.flash_unused;
}

bool native_task_set_mode(uint32_t pid, NativeRunMode mode)
{
  if (mode > NARM_RUN_MODE_BACKGROUND) return false;
  NativeProcess *process = find_process_by_pid(pid);
  if (!process) return false;
  process->selected_mode = mode;
  update_process_audio_pause(*process);
  push_system_event(*process, NARM_EVENT_MODE_CHANGED);
  system_overlay_show_mode(process->pid, process->name,
                           process->selected_mode, effective_mode(*process));
  if (!process->focused && effective_mode(*process) == NARM_RUN_MODE_FOREGROUND &&
      process->state == NATIVE_PROCESS_READY)
    process->state = NATIVE_PROCESS_SUSPENDED;
  else if (process->state == NATIVE_PROCESS_SUSPENDED)
    process->state = NATIVE_PROCESS_READY;
  return true;
}

bool native_task_focus(uint32_t pid)
{
  if (usb_storage_active()) return false;
  NativeProcess *process = find_process_by_pid(pid);
  if (!process) return false;
  set_process_focus(process);
  return true;
}

bool native_task_close(uint32_t pid)
{
  NativeProcess *process = find_process_by_pid(pid);
  if (!process) return false;
  if (!process->close_requested)
  {
    process->close_requested = true;
    process->close_deadline_ms = millis() + 250u;
    push_system_event(*process, NARM_EVENT_CLOSE_REQUESTED);
  }
  return true;
}
