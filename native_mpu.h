#ifndef NATIVE_MPU_H
#define NATIVE_MPU_H

#include <stdint.h>

// Hardware isolation for NARM processes on Core 0's Cortex-M33 MPU.
//
// The MPU runs with PRIVDEFENA, so privileged firmware keeps the default
// memory map. Unprivileged code may only touch addresses covered by a region,
// and only the running process's regions are ever loaded:
//
//   0  gate page    read-only, executable   (shared, always loaded)
//   1  context page read-only, no execute   (NativeContextV1 + API tables)
//   2+ flash block, PSRAM code, SRAM code, data, fast data, stack
//      (empty allocations are skipped).
//
// Everything else faults for the process: firmware SRAM and flash, other
// processes, PSRAM outside its allocations, the bootrom, every peripheral,
// SIO and DMA. The core always keeps the private peripheral bus (SCB, MPU,
// NVIC) privileged-only.

enum NarmMpuAccess : uint8_t
{
  NARM_MPU_CODE,       // read + execute
  NARM_MPU_READ_ONLY,  // read, no execute
  NARM_MPU_DATA        // read + write, no execute
};

struct NarmMpuRegion
{
  uintptr_t begin;   // 32-byte aligned
  uint32_t bytes;    // multiple of 32; zero leaves the slot disabled
  NarmMpuAccess access;
};

static const uint32_t NARM_MPU_PROCESS_REGIONS = 7u;
static const uint32_t NARM_MPU_GRANULE = 32u;

// Core 0 only. Enables the MPU with the gate region and restricts the GPIO,
// double-precision and redundancy coprocessors to privileged code. Returns
// false (and leaves the MPU disabled) when the hardware cannot isolate.
bool narm_mpu_begin(uintptr_t gate_begin, uintptr_t gate_end);
bool narm_mpu_ready();
uint32_t narm_mpu_region_count();

// Replace the process regions. Regions must not overlap one another.
bool narm_mpu_load_process(const NarmMpuRegion *regions, uint32_t count);
void narm_mpu_clear_process();

// True when unprivileged code could access every byte of the range under
// the regions currently loaded, as reported by the core's TTT instruction.
// The whole range must lie in one region. Firmware services use this before
// touching memory on a process's behalf.
bool narm_mpu_user_access(const void *address, uint32_t bytes, bool write);

// SVC dispatcher only, after checking the owner's private code and source.
bool narm_mpu_publish(uint32_t *to, const uint32_t *from, uint32_t bytes);

#endif
