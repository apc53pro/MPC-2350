// demo9_native.ino - demo_3d_engine9 (timing build) as native RP2350 firmware.
//
// Purpose: measure how much of the demo's frame time is the cost of running
// it as a NARM program. Everything except the execution model is the same as
// demo_3d_engine9_timing.narm under the MPC-2350 OS:
//   - the same demo, timing and SDK source (demo9_program.c includes it);
//   - the same GPU client and PIO bus driver (nano_gpu.cpp, gpu_display.cpp,
//     gpu_bus.pio.h, copied unmodified from the firmware by the build script);
//   - the same 375 MHz clock and QMI timings (copied below from
//     MPC-2350_Firmware.ino) and the same Arduino-Pico board options;
//   - the same frame loop and on-screen UPD/CPU/BUS/GPU/VBL statistics.
// What differs: the demo runs as GCC-compiled Cortex-M33 code from flash and
// SRAM, instead of NARMCC code from PSRAM through the 16 KB XIP cache with a
// firmware service call per built-in.
//
// Build with programs/build_demo9_native.ps1. Flashing this replaces the OS
// firmware until you flash MPC-2350_Firmware again.
// USB serial (115200): statistics every 2 s; keys w a s d q e f r v, space,
// arrows and Esc control the demo (see demo9_narm_shim.cpp).

#include "pico/stdlib.h"
#include <hardware/clocks.h>
#include <hardware/vreg.h>
#include <hardware/regs/qmi.h>
#include <hardware/structs/qmi.h>
#include "pico/platform.h"
#include "hardware/sync.h"
#include "hardware/structs/xip_ctrl.h"
#include "rp2350_qmi_timing.h"
#include "gpu_display.h"
#include "nano_gpu.h"

extern "C" int demo9_timing_main(void);

// ===== Copied from MPC-2350_Firmware.ino: RP2350 clock / external bus =====
#define RP2350_TEST_CPU_MHZ 375
// Flash 93.75 MHz, PSRAM 125 MHz.
#define RP2350_FLASH_QMI_DIV 4u
#define RP2350_PSRAM_QMI_DIV 3u
#define RP2350_CPU_HZ  (RP2350_TEST_CPU_MHZ * 1000000UL)
#define RP2350_FLASH_SAFE_QMI_DIV 4u
#define RP2350_PSRAM_SAFE_QMI_DIV 10u
#define RP2350_PSRAM_RXDELAY 5u
#define RP2350_QMI_DIRECT_DIV 20u
#define RP2350_VREG_TARGET VREG_VOLTAGE_1_35

#ifndef XIP_BASE
  #ifdef XIP_MAIN_BASE
    #define XIP_BASE XIP_MAIN_BASE
  #else
    #define XIP_BASE 0x10000000u
  #endif
#endif

#ifndef QMI_M0_TIMING_RXDELAY_BITS
  #define QMI_M0_TIMING_RXDELAY_LSB 8u
  #define QMI_M0_TIMING_RXDELAY_BITS (0x7u << QMI_M0_TIMING_RXDELAY_LSB)
#endif

static inline void __not_in_flash_func(rp2350_clock_barrier)(void)
{
  __asm volatile ("dsb sy" ::: "memory");
  __asm volatile ("isb sy" ::: "memory");
}

static constexpr uint32_t qmi_psram_cs_fields(Rp2350PsramCsTiming timing)
{
  return (timing.max_select << QMI_M1_TIMING_MAX_SELECT_LSB) |
         (timing.min_deselect << QMI_M1_TIMING_MIN_DESELECT_LSB);
}

static void __no_inline_not_in_flash_func(qmi_apply_timing)(uint32_t psram_div,
                                                           uint32_t cs_fields,
                                                           uint32_t flash_div)
{
  // Only CLKDIV may change during an active memory transfer. Before changing
  // RXDELAY or CS timings, block new XIP requests and drain the current one.
  // Core 1 is not started by this sketch (no setup1/loop1).
  const uint32_t irq_state = save_and_disable_interrupts();
  const uint32_t direct_csr =
      (qmi_hw->direct_csr & ~QMI_DIRECT_CSR_CLKDIV_BITS) |
      (RP2350_QMI_DIRECT_DIV << QMI_DIRECT_CSR_CLKDIV_LSB);
  qmi_hw->direct_csr = direct_csr | QMI_DIRECT_CSR_EN_BITS;
  while (qmi_hw->direct_csr & QMI_DIRECT_CSR_BUSY_BITS)
    __asm volatile ("nop");

  qmi_hw->m[0].timing =
      (qmi_hw->m[0].timing & ~QMI_M0_TIMING_CLKDIV_BITS) |
      (flash_div << QMI_M0_TIMING_CLKDIV_LSB);
  qmi_hw->m[1].timing =
      (qmi_hw->m[1].timing & ~(QMI_M1_TIMING_CLKDIV_BITS |
                               QMI_M1_TIMING_RXDELAY_BITS |
                               QMI_M1_TIMING_MAX_SELECT_BITS |
                               QMI_M1_TIMING_MIN_DESELECT_BITS)) |
      (psram_div << QMI_M1_TIMING_CLKDIV_LSB) |
      (RP2350_PSRAM_RXDELAY << QMI_M1_TIMING_RXDELAY_LSB) | cs_fields;

  // No flash/PSRAM access or non-SRAM function call while direct mode is on.
  rp2350_clock_barrier();
  qmi_hw->direct_csr = direct_csr & ~QMI_DIRECT_CSR_EN_BITS;
  rp2350_clock_barrier();
  // Bypass the XIP cache: a cached read cannot prove the new divider latched.
  const volatile uint32_t flash_dummy =
      *(volatile uint32_t *)XIP_NOCACHE_NOALLOC_BASE;
  (void)flash_dummy;
  rp2350_clock_barrier();

  #if defined(XIP_CTRL_WRITABLE_M1_BITS)
  xip_ctrl_hw->ctrl |= XIP_CTRL_WRITABLE_M1_BITS;
  #endif
  rp2350_clock_barrier();
  restore_interrupts(irq_state);
}

static void __not_in_flash_func(rp2350_apply_clock_stage)(uint32_t sys_hz,
                                                          uint32_t vco_hz,
                                                          uint32_t postdiv1,
                                                          uint32_t postdiv2,
                                                          uint32_t psram_div)
{
  const uint32_t old_hz = clock_get_hz(clk_sys);
  const uint32_t before_fields = qmi_psram_cs_fields(
      rp2350_psram_cs_transition(old_hz, sys_hz, psram_div));
  const uint32_t after_fields = qmi_psram_cs_fields(
      rp2350_psram_cs_timing(sys_hz, psram_div));
  uint32_t irq_state = save_and_disable_interrupts();

  qmi_apply_timing(psram_div, before_fields, RP2350_FLASH_SAFE_QMI_DIV);
  set_sys_clock_pll(vco_hz, postdiv1, postdiv2);
  qmi_apply_timing(psram_div, after_fields, RP2350_FLASH_SAFE_QMI_DIV);

  clock_configure(clk_peri,
                  0,
                  CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS,
                  sys_hz,
                  sys_hz);

  restore_interrupts(irq_state);
}

static bool __not_in_flash_func(apply_clock_profile)(void)
{
  // Refuse an unsupported startup clock instead of disabling the CS limit.
  if (!rp2350_psram_cs_timing(clock_get_hz(clk_sys),
                             RP2350_PSRAM_SAFE_QMI_DIV).valid()) return false;
  vreg_disable_voltage_limit();
  vreg_set_voltage(RP2350_VREG_TARGET);

  // Keep both bus dividers conservative until the PLL reaches the test clock.
  rp2350_apply_clock_stage(RP2350_CPU_HZ, 1500000000u, 4u, 1u, RP2350_PSRAM_SAFE_QMI_DIV);
  qmi_apply_timing(RP2350_PSRAM_QMI_DIV,
                   qmi_psram_cs_fields(rp2350_psram_cs_timing(
                       RP2350_CPU_HZ, RP2350_PSRAM_QMI_DIV)),
                   RP2350_FLASH_QMI_DIV);
  return true;
}
// ============================================================================

static bool demo_started = false;
static int demo_exit = 0;

void setup()
{
  // Same early sign of life as the OS firmware.
  pinMode(0, OUTPUT);
  digitalWrite(0, HIGH);

  const bool clock_applied = apply_clock_profile();
  Serial.begin(115200);
  // Give a serial monitor a moment to attach, without requiring one.
  const uint32_t wait_start = millis();
  while (!Serial && (uint32_t)(millis() - wait_start) < 2000u) delay(10);

  Serial.println("DEMO9 NATIVE: demo_3d_engine9 timing build, native code");
  Serial.print("SYS_HZ="); Serial.print(clock_get_hz(clk_sys));
  Serial.print(clock_applied ? " (375 MHz profile applied)" : " (clock profile NOT applied)");
  Serial.print(" M1_TIMING=0x"); Serial.println(qmi_hw->m[1].timing, HEX);
  // build_demo9_native.ps1 -CodeInSram links the demo and driver into SRAM.
  const uintptr_t code = (uintptr_t)&demo9_timing_main;
  Serial.print("DEMO9 CODE: 0x"); Serial.print(code, HEX);
  Serial.println(code >= 0x20000000u ? " (SRAM)" : " (flash)");

  // The PIO divider for HCLK is derived from clk_sys: start the GPU after the
  // clock change, as the OS does. This waits for the FPGA to configure.
  if (!gpu_display_begin()) {
    Serial.print("DEMO9 NATIVE: GPU initialization failed: ");
    Serial.println(gpu_display_client().error());
    return;
  }
  Serial.println("DEMO9 NATIVE: GPU ready; starting the demo.");
  demo_started = true;
  demo_exit = demo9_timing_main(); // Runs until the demo exits or faults.
  Serial.print("DEMO9 NATIVE: demo returned "); Serial.println(demo_exit);
  gpu_display_diagnostics();
}

void loop()
{
  static uint32_t last = 0;
  if ((uint32_t)(millis() - last) >= 5000u) {
    last = millis();
    if (!demo_started) {
      Serial.print("DEMO9 NATIVE: GPU offline: ");
      Serial.println(gpu_display_client().error());
    } else {
      Serial.print("DEMO9 NATIVE: stopped, exit code ");
      Serial.println(demo_exit);
    }
  }
}
