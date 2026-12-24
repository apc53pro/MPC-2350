#ifndef NATIVE_RUNTIME_H
#define NATIVE_RUNTIME_H

#include <Arduino.h>

#include "native_image.h"

static const uint32_t NARM_MAX_PROCESSES = 4u;
// The target Waveshare board has 8 MiB PSRAM; GPU display storage no longer
// occupies it. The remaining 64 KiB holds the process table, terminal grid,
// store scratch sector, screenshot row, alignment gaps and pmalloc heap.
// build_firmware.ps1 selects psram=8mb so the
// linker rejects any layout that no longer fits the chip.
static const uint32_t NARM_PSRAM_ARENA_BYTES = 8u * 1024u * 1024u - 64u * 1024u;
// Keep this deliberately bounded: the audio and filesystem stacks still need
// ordinary internal heap at run time. 32 KiB gives four typical 8 KiB native
// stacks guaranteed low-latency storage.
static const uint32_t NARM_SRAM_ARENA_BYTES = 32u * 1024u;
// Separate from the stack/data arena and the Arduino heap. Fills the SRAM left
// after firmware code and data, except about 40 KiB kept as heap: the firmware
// itself used under 10 KiB of heap with a program running (2026-12-02 board log).
// Recheck the remaining heap in the linker report before raising it.
#ifndef NARM_FAST_SRAM_BYTES
#define NARM_FAST_SRAM_BYTES (364u * 1024u)
#endif

enum NativeProcessState : uint8_t
{
  NATIVE_PROCESS_EMPTY = 0,
  NATIVE_PROCESS_LOADING,
  NATIVE_PROCESS_READY,
  NATIVE_PROCESS_RUNNING,
  NATIVE_PROCESS_WAITING,
  NATIVE_PROCESS_SUSPENDED,
  NATIVE_PROCESS_EXITED,
  NATIVE_PROCESS_FAULTED
};

struct NativeTaskInfo
{
  uint32_t pid;
  NativeProcessState state;
  NativeRunMode selected_mode;
  NativeRunMode effective_mode;
  bool focused;
  // Memory the process holds in each space: its block in the flash program
  // store (shared with another process running the same image), and its
  // PSRAM and on-chip SRAM allocations (whole MPU granules).
  uint32_t flash_bytes;
  uint32_t psram_bytes;
  uint32_t sram_bytes;
  uint32_t cpu_slices;
  char name[64];
};

NarmStatus native_run_sd(const String &path);
NarmStatus native_run_fs(const String &path);
bool native_launch_pending();
void native_install_poll();

NarmStatus native_last_status();
int32_t native_last_exit_status();
uint32_t native_running_processes();
// Process slot `index` if it has a registered voice table: its PID, name,
// voices, voices playing and volume (0..100 %).
bool native_audio_program(uint32_t index, uint32_t &pid, const char *&name,
                          uint32_t &voices, uint32_t &playing, uint32_t &volume);
// A program's volume, 0..100 %. Only the firmware controls it (Alt+F5/F6,
// AUDIO_VOLUME). Returns false for an unknown PID.
bool native_audio_set_program_volume(uint32_t pid, uint32_t percent);
static const uint32_t NARM_PROGRAM_VOLUME_STEP_PERCENT = 1u;
bool native_request_stop();
bool native_request_focus_next();
bool native_request_toggle_mode();
// Alt+F5 (-1) / Alt+F6 (+1) from the keyboard core: step the focused
// program's firmware volume by NARM_PROGRAM_VOLUME_STEP_PERCENT.
bool native_request_volume_step(int direction);
void native_scheduler_begin();
void native_scheduler_poll();
void native_gpu_poll();
bool native_serial_dispatch(const char *line);
void native_scheduler_print_diagnostics();
void native_memory_trace_enable(bool enabled);
enum NativeCore1Stage : uint32_t
{
  NARM_CORE1_FLASH = 1u, NARM_CORE1_KEYBOARD = 2u,
  NARM_CORE1_AUDIO_BEGIN = 3u, NARM_CORE1_AUDIO_FIRST = 4u,
  NARM_CORE1_GRAPHICS = 5u, NARM_CORE1_AUDIO_LAST = 6u,
  NARM_CORE1_IDLE = 7u
};
void native_core1_checkpoint(NativeCore1Stage stage);
bool native_focus_next();
bool native_toggle_focused_mode();
bool native_close_focused();
uint32_t native_focused_pid();
bool native_terminal_has_focus();
uint32_t native_task_count();
bool native_task_info(uint32_t index, NativeTaskInfo &info);

// NARM memory in each space. The flash store's free space is its unused
// sectors plus the blocks of installed programs that are not running, which
// are evicted when a launch needs room. In use counts a shared block once.
struct NativeMemoryTotals
{
  bool store_ready;
  uint32_t flash_bytes, flash_used, flash_unused, flash_idle;
  uint32_t psram_bytes, psram_used, psram_free;
  uint32_t sram_bytes, sram_used, sram_free;
};
void native_memory_totals(NativeMemoryTotals &totals);
bool native_task_set_mode(uint32_t pid, NativeRunMode mode);
bool native_task_focus(uint32_t pid);
bool native_task_close(uint32_t pid);

#endif
