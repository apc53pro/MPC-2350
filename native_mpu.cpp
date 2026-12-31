#include "native_mpu.h"
#include "native_code_write.h"
#include "sram_hot.h"

#include <Arduino.h>
#include <hardware/structs/m33.h>
#include <hardware/structs/mpu.h>
#include <hardware/sync.h>
#include <pico/platform.h>

namespace
{
// Region 0 is the gate page; the process regions follow it.
const uint32_t kGateRegion = 0u;
const uint32_t kFirstProcessRegion = 1u;
const uint32_t kRequiredRegions = kFirstProcessRegion + NARM_MPU_PROCESS_REGIONS;

// MAIR attribute 0 matches the default map for SRAM (Normal, write-back
// write-allocate). Attribute 1 matches the default map for the XIP/PSRAM
// "Code" region (Normal, write-through read-allocate). The RP2350 core has no
// data cache; these only keep the bus attributes identical to the
// unprotected default map.
const uint32_t kAttrSram = 0u;
const uint32_t kAttrXip = 1u;
const uint32_t kMair0 = (0xffu << (kAttrSram * 8u)) | (0xaau << (kAttrXip * 8u));

// RBAR.AP: 0b01 read/write at any privilege, 0b11 read-only at any privilege.
// Armv8-M has no "privileged RW, unprivileged RO" encoding; the firmware
// changes a code region to privileged-only RW, XN before publishing.
const uint32_t kApReadWriteAny = 1u;
const uint32_t kApReadOnlyAny = 3u;

// TT response fields (Armv8-M).
const uint32_t kTtRegionMask = 0xffu;
const uint32_t kTtRegionValid = 1u << 16;
const uint32_t kTtRead = 1u << 18;
const uint32_t kTtReadWrite = 1u << 19;

bool mpu_ready = false;
uint32_t mpu_regions = 0u;

uint32_t region_rbar(const NarmMpuRegion &region)
{
  const uint32_t ap = region.access == NARM_MPU_DATA ? kApReadWriteAny : kApReadOnlyAny;
  const uint32_t xn = region.access == NARM_MPU_CODE ? 0u : 1u;
  return ((uint32_t)region.begin & M33_MPU_RBAR_BASE_BITS) |
         (ap << M33_MPU_RBAR_AP_LSB) | (xn << M33_MPU_RBAR_XN_LSB);
}

uint32_t region_rlar(const NarmMpuRegion &region)
{
  const uint32_t limit = (uint32_t)(region.begin + region.bytes - 1u) & M33_MPU_RLAR_LIMIT_BITS;
  const uint32_t attr = region.begin >= 0x20000000u ? kAttrSram : kAttrXip;
  return limit | (attr << M33_MPU_RLAR_ATTRINDX_LSB) | M33_MPU_RLAR_EN_BITS;
}

bool region_valid(const NarmMpuRegion &region)
{
  return region.bytes != 0u &&
         (region.begin & (NARM_MPU_GRANULE - 1u)) == 0u &&
         (region.bytes & (NARM_MPU_GRANULE - 1u)) == 0u &&
         region.begin + region.bytes > region.begin;
}

SRAM_HOT(narm_mpu_disable_process_regions) void disable_process_regions()
{
  for (uint32_t slot = kFirstProcessRegion; slot < kRequiredRegions; ++slot)
  {
    mpu_hw->rnr = slot;
    mpu_hw->rlar = 0u;
  }
}

// Limit a coprocessor that is currently enabled to privileged code. A field
// that is already zero (no access) stays zero.
uint32_t restrict_coprocessor(uint32_t cpacr, uint32_t coprocessor)
{
  const uint32_t shift = coprocessor * 2u;
  if (((cpacr >> shift) & 3u) == 0u) return cpacr;
  return (cpacr & ~(3u << shift)) | (1u << shift);
}

SRAM_HOT(narm_mpu_tt) uint32_t tt_unprivileged(uintptr_t address)
{
  uint32_t result;
  __asm volatile ("ttt %0, %1" : "=r"(result) : "r"(address));
  return result;
}
}

bool narm_mpu_begin(uintptr_t gate_begin, uintptr_t gate_end)
{
  if (mpu_ready) return true;
  if (get_core_num() != 0u) return false;

  mpu_regions = (mpu_hw->type & M33_MPU_TYPE_DREGION_BITS) >> M33_MPU_TYPE_DREGION_LSB;
  const NarmMpuRegion gate = {gate_begin, (uint32_t)(gate_end - gate_begin), NARM_MPU_CODE};
  if (mpu_regions < kRequiredRegions || !region_valid(gate) ||
      (mpu_hw->ctrl & M33_MPU_CTRL_ENABLE_BITS) != 0u)
    return false;

  // GPIO coprocessor (CP0) writes pins directly, bypassing the bus the MPU
  // guards. The double coprocessor (CP4) holds state the firmware's double
  // routines rely on, and the redundancy coprocessor (CP7) can force a
  // system fault. NARMCC emits none of them; only the FPU stays unprivileged.
  uint32_t cpacr = m33_hw->cpacr;
  cpacr = restrict_coprocessor(cpacr, 0u);
  cpacr = restrict_coprocessor(cpacr, 4u);
  cpacr = restrict_coprocessor(cpacr, 7u);
  m33_hw->cpacr = cpacr;

  const uint32_t saved = save_and_disable_interrupts();
  mpu_hw->ctrl = 0u;
  __dsb();
  __isb();
  mpu_hw->mair[0] = kMair0;
  mpu_hw->mair[1] = 0u;
  for (uint32_t slot = 0u; slot < mpu_regions; ++slot)
  {
    mpu_hw->rnr = slot;
    mpu_hw->rlar = 0u;
    mpu_hw->rbar = 0u;
  }
  mpu_hw->rnr = kGateRegion;
  mpu_hw->rbar = region_rbar(gate);
  mpu_hw->rlar = region_rlar(gate);
  // PRIVDEFENA keeps the default map for privileged firmware. HFNMIENA is
  // clear, so the HardFault handler runs with the MPU bypassed.
  mpu_hw->ctrl = M33_MPU_CTRL_PRIVDEFENA_BITS | M33_MPU_CTRL_ENABLE_BITS;
  __dsb();
  __isb();
  restore_interrupts(saved);
  mpu_ready = true;
  return true;
}

bool narm_mpu_ready()
{
  return mpu_ready;
}

uint32_t narm_mpu_region_count()
{
  return mpu_regions;
}

SRAM_HOT(narm_mpu_load_process) bool narm_mpu_load_process(const NarmMpuRegion *regions,
                                                            uint32_t count)
{
  if (!mpu_ready || count > NARM_MPU_PROCESS_REGIONS) return false;
  for (uint32_t i = 0u; i < count; ++i)
  {
    if (regions[i].bytes != 0u && !region_valid(regions[i])) return false;
  }

  // Disable every process slot before programming new ones so no transient
  // overlap exists. Overlapping regions fault even for privileged accesses.
  disable_process_regions();
  uint32_t slot = kFirstProcessRegion;
  for (uint32_t i = 0u; i < count; ++i)
  {
    if (regions[i].bytes == 0u) continue;
    mpu_hw->rnr = slot++;
    mpu_hw->rbar = region_rbar(regions[i]);
    mpu_hw->rlar = region_rlar(regions[i]);
  }
  __dsb();
  __isb();
  return true;
}

SRAM_HOT(narm_mpu_clear_process) void narm_mpu_clear_process()
{
  if (!mpu_ready) return;
  disable_process_regions();
  __dsb();
  __isb();
}

SRAM_HOT(narm_mpu_user_access) bool narm_mpu_user_access(const void *address,
                                                         uint32_t bytes,
                                                         bool write)
{
  if (!mpu_ready || bytes == 0u) return false;
  const uintptr_t begin = (uintptr_t)address;
  const uintptr_t last = begin + bytes - 1u;
  if (last < begin) return false;
  const uint32_t first_response = tt_unprivileged(begin);
  const uint32_t last_response = tt_unprivileged(last);
  const uint32_t needed = write ? kTtReadWrite : kTtRead;
  // Regions are contiguous, so one region containing both ends contains the
  // whole range.
  return (first_response & kTtRegionValid) != 0u &&
         (last_response & kTtRegionValid) != 0u &&
         (first_response & kTtRegionMask) == (last_response & kTtRegionMask) &&
         (first_response & needed) != 0u && (last_response & needed) != 0u;
}

// Core 0, privileged dispatcher stack, process suspended. Never disable
// the MPU or the gate. Only the matched code slot changes. Keep the
// masked interval short even if the source is slow PSRAM.
SRAM_HOT(narm_mpu_publish) bool narm_mpu_publish(uint32_t *to, const uint32_t *from,
                                                 uint32_t bytes)
{
  if (!bytes || bytes > NARM_CODE_CHUNK || (((uintptr_t)to | (uintptr_t)from | bytes) & 3u) ||
      !narm_mpu_user_access(to, bytes, false) || !narm_mpu_user_access(from, bytes, true))
    return false;
  const uint32_t slot = tt_unprivileged((uintptr_t)to) & kTtRegionMask;
  if (slot < kFirstProcessRegion || slot >= kRequiredRegions) return false;
  for (uint32_t first = 0; first < bytes / 4u; )
  {
    const uint32_t saved = save_and_disable_interrupts();
    const uint32_t previous = mpu_hw->rnr;
    mpu_hw->rnr = slot;
    const uint32_t rx = mpu_hw->rbar;
    const uint32_t permissions = M33_MPU_RBAR_AP_BITS | M33_MPU_RBAR_XN_BITS;
    if ((rx & permissions) != (kApReadOnlyAny << M33_MPU_RBAR_AP_LSB))
    {
      mpu_hw->rnr = previous;
      restore_interrupts(saved);
      return false;
    }
    // AP=00 denies all unprivileged accesses. XN also excludes execution
    // by privileged code. This function itself lives in firmware SRAM.
    __dsb();
    mpu_hw->rbar = (rx & ~permissions) | M33_MPU_RBAR_XN_BITS;
    __dsb();
    __isb();
    const uint32_t end = first + 32u < bytes / 4u ? first + 32u : bytes / 4u;
    for (; first < end; ++first)
      ((volatile uint32_t *)to)[first] = ((const volatile uint32_t *)from)[first];
    __dsb();
    mpu_hw->rbar = rx;
    mpu_hw->rnr = previous;
    __dsb();
    __isb();
    restore_interrupts(saved);
  }
  return true;
}
