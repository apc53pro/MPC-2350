#ifndef NATIVE_SCHEDULER_ARCH_H
#define NATIVE_SCHEDULER_ARCH_H

#include <stddef.h>
#include <stdint.h>

// Saved state of a suspended process. It lives in firmware SRAM, which the
// process cannot address: PendSV/SVC/fault entry store r4-r11 and s16-s31 here,
// never on the process stack. Only the hardware exception frame (r0-r3, r12,
// lr, pc, xPSR and optionally s0-s15/FPSCR) stays on the process stack, where
// the core itself stacked it with unprivileged MPU checks.
struct NativeArchContext
{
  uint32_t *saved_psp;       // Hardware exception frame.
  uint32_t exception_return;
  uint32_t control;
  uint32_t psplim;
  uint32_t r4_r11[8];
  uint32_t s16_s31[16];
};

enum NativeArchSwitchReason : uint32_t
{
  NARM_ARCH_SWITCH_NONE = 0,
  NARM_ARCH_SWITCH_TIMESLICE = 1,
  // A process executed SVC. The firmware decodes the gate from the stacked PC.
  NARM_ARCH_SWITCH_SVC = 4,
  // An unprivileged process faulted. Its state is abandoned.
  NARM_ARCH_SWITCH_FAULT = 5
};

// Gate stubs, in the order they appear in native_trampoline.S. Each stub is
// "svc #index; bx lr" (4 bytes) inside the 32-byte-aligned gate page.
enum NativeGate : uint32_t
{
  NARM_GATE_TASK_RETURN = 0,
  NARM_GATE_INVOKE,
  NARM_GATE_YIELD,
  NARM_GATE_EXIT,
  NARM_GATE_GET_INTERFACE,
  NARM_GATE_KEY_DOWN,
  NARM_GATE_KEY_POLL_EVENT,
  NARM_GATE_KEY_DROPPED_EVENTS,
  NARM_GATE_PS2_KEY_DOWN,
  NARM_GATE_MOUSE_GET_STATE,
  NARM_GATE_MOUSE_POLL_EVENT,
  NARM_GATE_MOUSE_READ_MOTION,
  NARM_GATE_MOUSE_SET_CURSOR_VISIBLE,
  NARM_GATE_MOUSE_SET_RELATIVE_MODE,
  NARM_GATE_MOUSE_DROPPED_EVENTS,
  NARM_GATE_AUDIO_STATUS,
  NARM_GATE_AUDIO_VOICES,
  NARM_GATE_AUDIO_UNDERRUNS,
  NARM_GATE_FILE_SUBMIT,
  NARM_GATE_GPU_SUBMIT,
  NARM_GATE_COUNT
};
static const uint32_t NARM_GATE_STUB_BYTES = 4u;

// Fault registers captured by the HardFault handler for a process fault.
struct NativeArchFaultInfo
{
  uint32_t cfsr;
  uint32_t hfsr;
  uint32_t mmfar;
  uint32_t bfar;
  uint32_t psp;
  uint32_t exc_return;
};

#if defined(__cplusplus) && UINTPTR_MAX == 0xffffffffu
static_assert(offsetof(NativeArchContext, saved_psp) == 0, "saved_psp offset drift");
static_assert(offsetof(NativeArchContext, exception_return) == 4, "exception_return offset drift");
static_assert(offsetof(NativeArchContext, control) == 8, "control offset drift");
static_assert(offsetof(NativeArchContext, psplim) == 12, "psplim offset drift");
static_assert(offsetof(NativeArchContext, r4_r11) == 16, "r4_r11 offset drift");
static_assert(offsetof(NativeArchContext, s16_s31) == 48, "s16_s31 offset drift");
static_assert(sizeof(NativeArchContext) == 112, "NativeArchContext layout drift");
static_assert(sizeof(NativeArchFaultInfo) == 24, "NativeArchFaultInfo layout drift");
#endif

extern "C" uint32_t narm_arch_resume(NativeArchContext *context);
extern "C" void narm_arch_svcall_handler();
extern "C" void narm_arch_pendsv_handler();
extern "C" void narm_arch_hardfault_handler();
extern "C" void narm_arch_probe_entry();
extern "C" const uint8_t narm_arch_probe_end[];
extern "C" const uint8_t narm_gate_begin[];
extern "C" const uint8_t narm_gate_end[];
// Firmware HardFault handler that runs for anything other than a process fault.
extern "C" void (*volatile narm_arch_chained_hardfault)();
extern "C" volatile NativeArchFaultInfo narm_arch_fault_info;

#endif
