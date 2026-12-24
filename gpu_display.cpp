#include "gpu_display.h"
#include "gpu_bus.pio.h"
#include "gpu_ui.h"
#include "nano_gpu.h"
#include "sram_hot.h"
#include "globals.h"
#include "font.h"
#include "audio_runtime.h"
#include "usb_storage_mode.h"
#include <Arduino.h>
#include <hardware/clocks.h>
#include <hardware/gpio.h>
#include <initializer_list>
// DMA-fed packet writes (see dma_bytes). To compare with, or fall back to,
// the CPU-fed byte loop, define GPU_BUS_DMA as 0 before this point.
// The host tests compile this file against mock PIO headers without DMA;
// they keep exercising the CPU-fed write path.
#ifndef GPU_BUS_DMA
#if __has_include(<hardware/dma.h>)
#define GPU_BUS_DMA 1
#else
#define GPU_BUS_DMA 0
#endif
#endif
#if GPU_BUS_DMA
#include <hardware/dma.h>
#endif

namespace {
constexpr unsigned kClock = 16, kWrite = 17, kData = 18;
constexpr unsigned kAbort = 35, kReset = 36, kAddress = 37, kRead = 38;
constexpr unsigned kReady = 39, kValid = 40;
constexpr uint32_t kTimeoutUs = 250000;
constexpr uint32_t kConfigurationWaitMs = 1000;
// A cold power-up can configure the FPGA after the fixed allowance. Startup
// keeps re-checking the capability fingerprint until this deadline.
constexpr uint32_t kConfigurationDeadlineMs = 10000;
constexpr uint32_t kConfigurationRetryMs = 100;
// Preserve the startup rate. Use the terminal's GPU_CLOCK command to trial
// another rate after boot, with rollback if initialization fails.
constexpr uint32_t kHostClockHz = 18750000;
uint32_t active_host_clock_hz = kHostClockHz;
constexpr uint32_t kMinTrialHostClockHz = 250000;
constexpr uint32_t kMaxHostClockHz = 25000000;
static_assert(kHostClockHz >= kMinTrialHostClockHz && kHostClockHz <= kMaxHostClockHz,
              "GPU HCLK must be between 250 kHz and 25 MHz");
// GPIO-only reset and diagnostic pulses use whole microseconds per phase.
constexpr uint32_t kDiagnosticPhaseUs = (500000u + kHostClockHz - 1) / kHostClockHz;
constexpr uint64_t kIdlePins = (1ull << kWrite) | (1ull << kAddress) | (1ull << kRead);
constexpr uint64_t kControlPins = kIdlePins | (1ull << kClock);
constexpr uint64_t kBusPins = kControlPins | (0xffull << kData);
PIO const kPio = pio2;
static_assert(__GPIOCNT > kValid, "Select RP2350B: GPU handshakes require GPIO39/40");
static_assert(PICO_PIO_USE_GPIO_BASE, "GPU PIO requires the RP2350B GPIO base support");
static_assert(kValid - kData == gpu_bus_valid_bit, "GPU PIO data/valid pin layout changed");
NanoGpu gpu;
int pio_sm = -1;
uint pio_offset = 0;
bool pio_active = false;
int selected_address = -1;
unsigned service_counter = 0;
uint8_t address_sent = 0, address_sensed = 0;
uint8_t data_pins = 0;
bool read_held = false;
// GPU_DRIVE holds an address phase (ALE_N/WR_N LOW, HCLK LOW) without an edge.
bool drive_held = false;
// Last read handshake: RVALID before the first read edge, and the number of
// HCLK rising edges until RVALID was sampled HIGH (1 = the first edge).
bool read_pre_valid = false;
unsigned read_edges = 0;

#if GPU_BUS_DMA
// DMA-fed write bursts (gpu_bus.pio). write_block() copies a block of packet
// bytes into one of two SRAM buffers, queues the burst header, and starts a
// DMA channel that feeds the bytes into the TX FIFO, one byte-wide write each.
// It returns as soon as the transfer starts, so the CPU encodes the next
// packet while this one is on the wire. Each burst returns one completion
// word. One block is in flight at most; every other bus operation first waits
// for it (dma_finish), and a transfer that stops progressing for kTimeoutUs
// fails that next operation.
constexpr uint32_t kDmaBytes = 1040; // A 16-byte header or a 1024-byte packet.
uint8_t dma_bytes[2][kDmaBytes];
int dma_tx = -1;
unsigned dma_next = 0;
bool dma_busy = false;

void dma_abort() {
  if (!dma_busy) return;
  dma_channel_abort((uint)dma_tx);
  dma_busy = false;
}
#endif

uint8_t read_data_pins() {
  uint8_t byte = 0;
  for (unsigned bit = 0; bit < 8; ++bit)
    byte |= (uint8_t)((digitalRead(kData + bit) == HIGH) << bit);
  return byte;
}

SRAM_HOT(bus_service) void service() {
  if ((++service_counter & 31u) == 0) { usb_storage_poll(); }
}
void low() { digitalWrite(kClock, LOW); delayMicroseconds(kDiagnosticPhaseUs); }
void high() { digitalWrite(kClock, HIGH); delayMicroseconds(kDiagnosticPhaseUs); }
void release_data() {
  for (unsigned bit = 0; bit < 8; ++bit) pinMode(kData + bit, INPUT);
}
void write_data(uint8_t byte) {
  for (unsigned bit = 0; bit < 8; ++bit) {
    // Arduino-Pico pinMode(OUTPUT) clears the output latch. Set the mode
    // before writing each bit, with both bus strobes still inactive.
    pinMode(kData + bit, OUTPUT);
    digitalWrite(kData + bit, (byte & (1u << bit)) ? HIGH : LOW);
  }
}
void release_bus() {
#if GPU_BUS_DMA
  dma_abort(); // Stop feeding the state machine before disabling it.
#endif
  if (pio_active) {
    pio_sm_set_enabled(kPio, (uint)pio_sm, false);
    pio_active = false;
    // A timeout can interrupt a high phase. Allow a full target period.
    if (digitalRead(kClock) == HIGH)
      delayMicroseconds((1000000u + active_host_clock_hz - 1) / active_host_clock_hz);
  }
  // Preload the SIO latches before switching away from PIO. Raise the
  // strobes first so an interrupted transfer cannot cause contention.
  gpio_put_masked64(kControlPins, kIdlePins);
  gpio_set_dir_masked64(kBusPins, kControlPins);
  for (unsigned pin : {kWrite, kRead, kAddress, kClock}) gpio_set_function(pin, GPIO_FUNC_SIO);
  for (unsigned bit = 0; bit < 8; ++bit) gpio_set_function(kData + bit, GPIO_FUNC_SIO);
  // Keep scanout alive for diagnosis. Only explicit initialization and the
  // GPU_LATCHTEST command assert GPU_RESET_N; a failed/partial packet is never
  // retried in this session.
  digitalWrite(kReset, HIGH);
  selected_address = -1;
  read_held = false; drive_held = false;
}

bool claim_pio() {
  // PIO1 belongs to PS/2. start_reset() reserves PIO2 before audio starts.
  for (uint sm = 0; sm < NUM_PIO_STATE_MACHINES; ++sm) {
    if (pio_sm_is_claimed(kPio, sm)) return false;
  }
  const uint old_base = pio_get_gpio_base(kPio);
  const int sm = pio_claim_unused_sm(kPio, false);
  if (sm < 0) return false;
  if (pio_set_gpio_base(kPio, 16) != 0) {
    pio_sm_unclaim(kPio, (uint)sm);
    return false;
  }
  const int offset = pio_add_program(kPio, &gpu_bus_program);
  if (offset < 0) {
    pio_set_gpio_base(kPio, old_base);
    pio_sm_unclaim(kPio, (uint)sm);
    return false;
  }
  pio_sm = sm;
  pio_offset = (uint)offset;
  return true;
}

constexpr uint32_t pio_divider_for_hclk(uint32_t system_hz, uint32_t host_hz) {
  // Round the burst period up to whole system ticks before deriving the
  // 16.8 divider so fractional pulse widths cannot exceed the target rate.
  const uint64_t ticks = ((uint64_t)system_hz + host_hz - 1) / host_hz;
  if (ticks < gpu_bus_clock_cycles) return 256; // Minimum SM divider is 1.
  const uint64_t divider = (ticks * 256 + gpu_bus_clock_cycles - 1) / gpu_bus_clock_cycles;
  return divider <= 0xffffffu ? (uint32_t)divider : 0;
}

constexpr uint32_t actual_hclk_hz(uint32_t system_hz, uint32_t divider) {
  return divider ? (uint64_t)system_hz * 256u / (divider * gpu_bus_clock_cycles) : 0u;
}

SRAM_HOT(bus_enable_pio) bool enable_pio() {
  if (pio_active) return true;
  const uint32_t divider = pio_divider_for_hclk(clock_get_hz(clk_sys), active_host_clock_hz);
  if (!divider) {
    Serial.println("GPU PIO: HCLK target is below the divider range.");
    return false;
  }
  if (pio_sm < 0 && !claim_pio()) {
    Serial.println("GPU PIO: PIO2 unavailable.");
    return false;
  }
  pio_sm_config config = gpu_bus_program_get_default_config(pio_offset);
  sm_config_set_sideset_pins(&config, kClock);
  sm_config_set_set_pins(&config, kAddress, 2);
  sm_config_set_out_pins(&config, kData, 8);
  sm_config_set_out_shift(&config, true, false, 32);
  sm_config_set_in_pins(&config, kData);
  sm_config_set_in_pin_count(&config, kValid - kData + 1);
  sm_config_set_in_shift(&config, false, false, 32);
  sm_config_set_jmp_pin(&config, kReady);
  sm_config_set_clkdiv_int_frac8(&config, divider >> 8, (uint8_t)divider);
  const uint sm = (uint)pio_sm;
  if (pio_sm_init(kPio, sm, pio_offset, &config) != 0) {
    Serial.println("GPU PIO: state machine configuration failed.");
    return false;
  }
  // Set idle levels before giving PIO control of the pads. WREADY and
  // RVALID remain SIO inputs; PIO samples them without changing the mux.
  pio_sm_set_pins_with_mask64(kPio, sm, kIdlePins, kBusPins);
  pio_sm_set_pindirs_with_mask64(kPio, sm, kControlPins, kBusPins);
  for (unsigned pin : {kWrite, kRead, kAddress, kClock}) pio_gpio_init(kPio, pin);
  for (unsigned bit = 0; bit < 8; ++bit) pio_gpio_init(kPio, kData + bit);
  pio_sm_set_enabled(kPio, sm, true);
  pio_active = true;
  return true;
}

SRAM_HOT(bus_receive_word) bool receive_word(uint32_t &word, uint32_t start) {
  while (pio_sm_is_rx_fifo_empty(kPio, (uint)pio_sm)) {
    if ((uint32_t)(micros() - start) >= kTimeoutUs) return false;
  }
  word = pio_sm_get(kPio, (uint)pio_sm);
  return true;
}

// First TX word of a transaction (gpu_bus.pio): the absolute entry address
// and, for a write burst, its byte count minus one.
uint32_t bus_header(uint entry, uint32_t count) {
  return (pio_offset + entry) | ((count - 1u) << gpu_bus_count_shift);
}

// Queue one TX word. The deadline runs while the FIFO stays full, i.e. from
// the last byte the FPGA accepted.
SRAM_HOT(bus_put_word) bool put_word(uint32_t word) {
  const uint32_t start = micros();
  while (pio_sm_is_tx_fifo_full(kPio, (uint)pio_sm))
    if ((uint32_t)(micros() - start) >= kTimeoutUs) return false;
  pio_sm_put(kPio, (uint)pio_sm, word);
  return true;
}

// Wait for the DMA-fed burst in flight, if any. Its failure surfaces here,
// in the next bus operation after the write_block() that started it.
SRAM_HOT(bus_dma_finish) bool dma_finish() {
#if GPU_BUS_DMA
  if (!dma_busy) return true;
  uint32_t left = dma_channel_hw_addr((uint)dma_tx)->transfer_count;
  uint32_t since = micros();
  unsigned polls = 0;
  while (dma_channel_is_busy((uint)dma_tx)) {
    const uint32_t now_left = dma_channel_hw_addr((uint)dma_tx)->transfer_count;
    if (now_left != left) {
      left = now_left;
      since = micros();
    } else if ((uint32_t)(micros() - since) >= kTimeoutUs) {
      release_bus(); // WREADY stayed LOW: abort, as the CPU-fed path does.
      return false;
    }
    if ((++polls & 1023u) == 0) { usb_storage_poll(); }
  }
  dma_busy = false;
  // The last bytes leave the FIFO, then the burst's completion word arrives.
  uint32_t pads;
  if (!receive_word(pads, micros())) {
    release_bus();
    return false;
  }
#endif
  return true;
}

SRAM_HOT(bus_write_cycle) bool write_cycle(uint8_t byte, bool address) {
  if (!dma_finish() || !enable_pio()) return false;
  if (address) address_sent = byte;
  // A one-byte burst: an address-select write or a single data byte.
  const uint32_t start = micros();
  const uint entry = address ? gpu_bus_offset_address_write : gpu_bus_offset_data_write;
  uint32_t pads;
  if (!put_word(bus_header(entry, 1)) || !put_word(byte) || !receive_word(pads, start)) {
    if (address) address_sensed = read_data_pins();
    release_bus();
    return false;
  }
  if (address) address_sensed = (uint8_t)pads;
  service();
  return true;
}

SRAM_HOT(bus_select) bool select(unsigned address) {
  if ((int)address == selected_address) return true;
  if (!write_cycle((uint8_t)address, true)) return false;
  selected_address = (int)address; return true;
}
SRAM_HOT(bus_write_byte) bool write_byte(void *, uint8_t byte) {
  return select(0) && write_cycle(byte, false);
}
// Data-register bytes as write bursts (gpu_bus.pio): WR_N stays LOW and the
// FPGA takes one byte per HCLK edge, with WREADY still sampled before every
// edge. On the board the bytes go by DMA (see dma_bytes); without DMA the CPU
// feeds the same bursts. Either way the deadline runs from the last progress.
SRAM_HOT(bus_write_block) bool write_block(void *, const uint8_t *data, uint32_t count) {
  if (!count) return true;
#if GPU_BUS_DMA
  if (count <= kDmaBytes) {
    if (dma_tx < 0) dma_tx = dma_claim_unused_channel(false);
    if (dma_tx >= 0) {
      // Copy into the idle buffer while the previous burst may still be on
      // the wire, then wait for it.
      uint8_t *bytes = dma_bytes[dma_next];
      memcpy(bytes, data, count);
      if (!dma_finish() || !select(0) || !enable_pio()) return false;
      const uint sm = (uint)pio_sm;
      // The state machine is idle, so the TX FIFO has room for the header.
      pio_sm_put(kPio, sm, bus_header(gpu_bus_offset_data_write, count));
      dma_channel_config tx = dma_channel_get_default_config((uint)dma_tx);
      channel_config_set_transfer_data_size(&tx, DMA_SIZE_8);
      channel_config_set_read_increment(&tx, true);
      channel_config_set_write_increment(&tx, false);
      channel_config_set_dreq(&tx, pio_get_dreq(kPio, sm, true));
      dma_channel_configure((uint)dma_tx, &tx, &kPio->txf[sm], bytes, count, true);
      dma_busy = true;
      dma_next ^= 1u;
      return true;
    }
  }
  if (!dma_finish()) return false;
#endif
  if (!select(0) || !enable_pio()) return false;
  while (count) {
    const uint32_t burst = count > 1024u ? 1024u : count;
    const uint32_t start = micros();
    if (!put_word(bus_header(gpu_bus_offset_data_write, burst))) { release_bus(); return false; }
    for (uint32_t i = 0; i < burst; ++i) {
      if (!put_word(data[i])) { release_bus(); return false; }
      service();
    }
    uint32_t pads;
    if (!receive_word(pads, start)) { release_bus(); return false; }
    data += burst;
    count -= burst;
  }
  return true;
}
SRAM_HOT(bus_read_at) bool read_at(unsigned address, uint8_t *out) {
  if (!dma_finish() || !select(address)) return false;
  const uint32_t start = micros();
  pio_sm_put(kPio, (uint)pio_sm, bus_header(gpu_bus_offset_read, 1));
  uint32_t pre, result;
  if (!receive_word(pre, start) || !receive_word(result, start)) {
    release_bus();
    return false;
  }
  read_pre_valid = (pre & (1u << gpu_bus_valid_bit)) != 0;
  read_edges = (0u - result) & ((1u << gpu_bus_edge_bits) - 1u);
  data_pins = (uint8_t)(result >> gpu_bus_edge_bits);
  *out = data_pins;
  service();
  return true;
}
SRAM_HOT(bus_read_byte) bool read_byte(void *, uint8_t *out) { return read_at(0, out); }
// Offline diagnostics never run while the client is online or a hold is active.
bool refuse_diagnostic(const char *name) {
  if (gpu.ready()) {
    Serial.print(name); Serial.println(" is for an offline link; use GPU_STATUS."); return true;
  }
  if (read_held) { Serial.println("GPU_HOLD active; use GPU_RELEASE or GPU_RESET first."); return true; }
  if (drive_held) { Serial.println("GPU_DRIVE active; use GPU_RELEASE or GPU_RESET first."); return true; }
  return false;
}
// Hard-reset GPU logic exactly as startup does, after its configuration wait.
void pulse_gpu_reset() {
  digitalWrite(kReset, LOW);
  for (unsigned i = 0; i < 32; ++i) { high(); low(); }
  digitalWrite(kReset, HIGH);
  for (unsigned i = 0; i < 64; ++i) { high(); low(); }
}
SRAM_HOT(bus_read_register) bool read_register(void *, uint8_t address, uint8_t *out) { return read_at(address, out); }
SRAM_HOT(bus_now_ms) uint32_t now_ms(void *) { return millis(); }
// The immutable sideband prefix answers only from the configured GPU image.
// An unconfigured FPGA reads back pulled levels (all FF) or times out.
bool configured_fingerprint() {
  constexpr uint8_t prefix[4] = {NanoGpu::kProtocolMajor, NanoGpu::kProtocolMinor, 8, 32};
  for (unsigned i = 0; i < 4; ++i) {
    uint8_t byte;
    if (!read_at(64 + i, &byte) || byte != prefix[i]) return false;
  }
  return true;
}
enum class DisplayStep { Idle, Configure, Begin, Initialize, VerifySwap, Abort, Probe };
DisplayStep step = DisplayStep::Idle;
uint32_t reset_ms, retry_ms, previous_hz;
bool restoring, last_success, terminal_recovery_attempted;
bool recover_terminal_gpu();
bool regs_pending;
uint32_t regs_ms;
uint8_t regs_first[64];
void poll_regs();

bool draw_terminal_frame() {
  gpu_ui_prepare_terminal(gpu);
  return gpu.terminal_present(gridBuffer_char, char_grid_buffer_V_draw_offset, true);
}

void start_reset() {
  gpu.set_cooperative();
  regs_pending = false;
  // Reserve PIO2 now, not at the first transfer a second later: once setup()
  // releases Core 1, the I2S driver takes the highest free PIO block. With
  // PIO2's GPIO base already 16, that search skips it. If the claim fails,
  // enable_pio() retries and reports it.
  if (pio_sm < 0) claim_pio();

  // Assert reset first: pinMode(OUTPUT_12MA) initially drives LOW. Keep GPU
  // logic reset while the other control outputs are configured.
  if (pio_active || read_held || drive_held) release_bus();
  pinMode(kReset, OUTPUT_12MA); digitalWrite(kReset, LOW);
  delayMicroseconds(1);
  for (unsigned pin : {kClock, kWrite, kAbort, kAddress, kRead}) {
    pinMode(pin, OUTPUT_12MA);
    digitalWrite(pin, (pin == kWrite || pin == kAddress || pin == kRead) ? HIGH : LOW);
  }
  for (unsigned pin : {kReady, kValid}) pinMode(pin, INPUT);
  release_data(); selected_address = -1;
  address_sent = 0; address_sensed = 0;
  data_pins = 0;
  // Flash configuration can take several hundred milliseconds. Keep GPU
  // logic reset asserted and the bus released before attempting any transfer.
  // After this minimum allowance, poll the capability fingerprint: a cold
  // power-up can need longer than the allowance to finish configuring.
  reset_ms = millis();
  retry_ms = reset_ms + kConfigurationWaitMs;
  step = DisplayStep::Configure;
}
}

bool gpu_display_busy() { return step != DisplayStep::Idle || gpu.busy(); }
bool gpu_display_succeeded() { return last_success; }

bool gpu_display_begin() {
  if (gpu_display_busy()) return false;
  previous_hz = 0;
  restoring = false;
  terminal_recovery_attempted = false;
  start_reset();
  return true;
}

bool gpu_display_trial_clock(uint32_t requested_hz) {
  if (gpu_display_busy()) return false;

  if (requested_hz < kMinTrialHostClockHz || requested_hz > kMaxHostClockHz ||
      !pio_divider_for_hclk(clock_get_hz(clk_sys), requested_hz)) {
    Serial.println("GPU CLOCK: enter a rate from 250000 to 25000000 Hz.");
    return false;
  }
  if (requested_hz == active_host_clock_hz && gpu.ready()) return last_success = true;
  previous_hz = active_host_clock_hz;
  restoring = false;
  release_bus();
  active_host_clock_hz = requested_hz;
  start_reset();
  return true;
}

void gpu_display_poll() {
  if (step == DisplayStep::Probe) {
    // Complete the offline startup diagnostic before releasing the bus to
    // later commands such as a manual register snapshot or a clock trial.
    gpu_display_probe();
    step = DisplayStep::Idle;
    return;
  }
  if (step == DisplayStep::Configure) {
    if ((int32_t)(millis() - retry_ms) < 0) return;
    pulse_gpu_reset();
    if (!configured_fingerprint()) {
      release_bus();
      if (pio_sm >= 0 && millis() - reset_ms < kConfigurationDeadlineMs) {
        retry_ms = millis() + kConfigurationRetryMs;
        return;
      }
    }
    step = DisplayStep::Begin;
    return;
  }
  if (step == DisplayStep::Begin) {
    step = DisplayStep::Initialize;
    gpu.begin({nullptr, write_byte, read_byte, read_register, now_ms, write_block}, font);
  } else if (gpu.busy()) {
    gpu.poll();
  } else if (step == DisplayStep::Idle) {
    poll_regs();
    return;
  }
  if (gpu.busy()) return;
  last_success = gpu.ready();
  if (!last_success) {
    release_bus();
    gpu_display_diagnostics();
  }
  if (step == DisplayStep::Idle) return;
  if (step == DisplayStep::Abort) {
    Serial.println(last_success ? "GPU: abort recovered the command link." :
                                  "GPU: abort recovery failed.");
    step = DisplayStep::Idle;
    return;
  }
  if (step == DisplayStep::Initialize && last_success) {
    gpu_display_diagnostics();
    if (previous_hz) {
      // A trial must pass both the upload fence and a complete terminal swap.
      step = DisplayStep::VerifySwap;
      last_success = draw_terminal_frame();
      if (gpu.busy()) return;
    }
  }
  step = step == DisplayStep::Initialize && !last_success ? DisplayStep::Probe : DisplayStep::Idle;
  if (!previous_hz) return;
  if (!restoring && !last_success) {
    Serial.print("GPU CLOCK: trial failed ("); Serial.print(gpu.error());
    Serial.print("); restoring "); Serial.print(previous_hz); Serial.println(" Hz.");
    release_bus();
    active_host_clock_hz = previous_hz;
    restoring = true;
    start_reset();
    return;
  }
  if (restoring) {
    Serial.println(last_success ? "GPU CLOCK: previous rate restored." :
                                  "GPU CLOCK: previous rate also failed.");
    last_success = false;
  } else Serial.println("GPU CLOCK: trial passed through the first terminal swap.");
  previous_hz = 0;
}

void gpu_display_present() {
  if (gpu_display_busy()) return;
  if (!gpu.ready()) { recover_terminal_gpu(); return; }
  if ((gpu.present_pending() || gpu.handoff_pending()) &&
      gpu.frame_ready() != NanoGpu::FrameReady) return;
  if (draw_terminal_frame()) terminal_recovery_attempted = false;
  else {
    release_bus(); gpu_display_diagnostics(); gpu_display_regs();
  }
}


SRAM_HOT(bus_client) NanoGpu &gpu_display_client() { return gpu; }

bool gpu_display_abort() {
  if (gpu_display_busy() || !gpu.can_resume()) return false;
  release_bus();
  digitalWrite(kAbort, HIGH);
  for (unsigned i = 0; i < 4; ++i) { high(); low(); }
  digitalWrite(kAbort, LOW);
  if (gpu.resume_after_abort()) { step = DisplayStep::Abort; return true; }
  release_bus();
  return false;
}

namespace {
uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
// One coherent status snapshot: register 1 requests it, 2..63 read the same copy.
bool read_status_snapshot(uint8_t status[64]) {
  status[0] = 0;
  for (unsigned address = 1; address < 64; ++address)
    if (!read_at(address, status + address)) {
      Serial.print("GPU REGS: timeout at register "); Serial.println(address); return false;
    }
  return true;
}
void print_status_snapshot(const char *label, const uint8_t s[64]) {
  const uint8_t f = s[1];
  Serial.print("GPU REGS "); Serial.print(label); Serial.print(": flags=0x"); Serial.print(f, HEX);
  Serial.print(" [");
  Serial.print((f & 0x01) ? "ready " : ""); Serial.print((f & 0x02) ? "busy " : "");
  Serial.print((f & 0x04) ? "sealed " : ""); Serial.print((f & 0x08) ? "core-fault " : "");
  Serial.print((f & 0x10) ? "reply-available " : ""); Serial.print((f & 0x20) ? "queue-full " : "");
  Serial.print((f & 0x40) ? "rx-full " : ""); Serial.print((f & 0x80) ? "transport-fault" : "");
  Serial.print("]; epoch="); Serial.print(le32(s + 2));
  Serial.print("; completed="); Serial.print(le32(s + 6));
  Serial.print("; fence="); Serial.print(le32(s + 10));
  Serial.print("; front="); Serial.print(s[14]);
  Serial.print("; cycles="); Serial.print(le32(s + 16));
  Serial.print("; core_fault="); Serial.print(le32(s + 32));
  Serial.print("; present="); Serial.print(le32(s + 36));
  Serial.print("; link_fault="); Serial.println(s[56]);
}

bool recover_terminal_gpu() {
  if (terminal_recovery_attempted || !gpu.can_resume() || read_held || drive_held) return false;
  terminal_recovery_attempted = true;
  uint8_t status[64];
  if (!read_status_snapshot(status) || !(status[1] & 0x88u)) {
    release_bus();
    return false;
  }

  // Preserve the live failure details before the abort clears the GPU latches.
  print_status_snapshot("before terminal recovery", status);
  return gpu_display_abort();
}
}

bool gpu_display_link_status(uint8_t out[64]) {
  return !read_held && !drive_held && read_status_snapshot(out);
}

void gpu_display_regs() {
  if (read_held) { Serial.println("GPU_HOLD active; use GPU_RELEASE or GPU_RESET first."); return; }
  if (drive_held) { Serial.println("GPU_DRIVE active; use GPU_RELEASE or GPU_RESET first."); return; }
  // Sideband status reads only: no packet is sent and no reply byte is consumed.
  Serial.print("GPU CLIENT: last_sent="); Serial.print(gpu.last_sequence());
  Serial.print("; awaited_opcode="); Serial.print(gpu.awaited_opcode());
  Serial.print("; awaited_sequence="); Serial.println(gpu.awaited_sequence());
  if (!read_status_snapshot(regs_first)) return;
  print_status_snapshot("t0", regs_first);
  regs_ms = millis();
  regs_pending = true;
  release_bus();
}

namespace {
void poll_regs() {
  if (!regs_pending || millis() - regs_ms < 500u) return;
  regs_pending = false;
  if (read_held || drive_held) return;
  const uint8_t *first = regs_first;
  uint8_t second[64];

  if (!read_status_snapshot(second)) return;
  print_status_snapshot("t+500ms", second);
  Serial.print("GPU REGS delta: cycles=+"); Serial.print(le32(second + 16) - le32(first + 16));
  Serial.print("; completed=+"); Serial.println(le32(second + 6) - le32(first + 6));
  release_bus();
}

} // namespace

void gpu_display_diagnostics() {
  if (read_held || drive_held) data_pins = read_data_pins();
  Serial.print("NANO GPU: "); Serial.print(gpu.ready() ? "READY" : "OFFLINE");
  Serial.print("; "); Serial.print(gpu.error());
  Serial.print("; presents="); Serial.print(gpu.presents());
  Serial.print("; fps="); Serial.print(gpu.frames_per_second());
  const uint32_t system_hz = clock_get_hz(clk_sys);
  const uint32_t divider = pio_divider_for_hclk(system_hz, active_host_clock_hz);
  Serial.print("; hclk_target_hz="); Serial.print(active_host_clock_hz);
  Serial.print("; hclk_burst_hz="); Serial.print(actual_hclk_hz(system_hz, divider));
  Serial.print("; reply_wait_ms="); Serial.print(gpu.last_reply_wait_ms());
  Serial.print("/"); Serial.print(gpu.max_reply_wait_ms());
  Serial.print("; RESET_N="); Serial.print(digitalRead(kReset));
  Serial.print("; WREADY="); Serial.print(digitalRead(kReady));
  Serial.print("; RVALID="); Serial.println(digitalRead(kValid));
  const uint8_t *status = gpu.boot_status();
  const uint32_t core_fault = (uint32_t)status[32] | ((uint32_t)status[33] << 8) |
      ((uint32_t)status[34] << 16) | ((uint32_t)status[35] << 24);
  Serial.print("GPU BOOT: flags=0x"); Serial.print(status[1], HEX);
  Serial.print("; core_fault="); Serial.print(core_fault);
  Serial.print("; link_fault="); Serial.println(status[56]);
  Serial.print("GPU ADDRESS: sent=0x"); Serial.print(address_sent, HEX);
  Serial.print("; sensed=0x"); Serial.println(address_sensed, HEX);
  Serial.print("GPU DATA: pins=0x"); Serial.print(data_pins, HEX);
  Serial.println("");
  Serial.print("GPU BUS: held="); Serial.print(read_held ? 1 : 0);
  Serial.print("; drive="); Serial.print(drive_held ? 1 : 0);
  Serial.print("; HCLK="); Serial.print(digitalRead(kClock));
  Serial.print("; WR_N="); Serial.print(digitalRead(kWrite));
  Serial.print("; RD_N="); Serial.print(digitalRead(kRead));
  Serial.print("; ALE_N="); Serial.print(digitalRead(kAddress));
  Serial.print("; ABORT="); Serial.println(digitalRead(kAbort));
}

void gpu_display_probe() {
  if (refuse_diagnostic("GPU_PROBE")) return;
  // Read immutable sideband capabilities without submitting or retrying a
  // packet. Even a core fault must leave these registers accessible.
  Serial.print("GPU CAPS:");
  for (unsigned address = 64; address < 80; ++address) {
    uint8_t value;
    if (!read_at(address, &value)) {
      Serial.print(" timeout at register "); Serial.println(address); return;
    }
    Serial.print(" "); Serial.print(value, HEX);
  }
  Serial.println("");
  release_bus();
  gpu_display_swaptest();
  gpu_display_diagnostics();
}

void gpu_display_swaptest() {
  if (refuse_diagnostic("GPU_SWAPTEST")) return;
  release_bus();
  // Refresh the status snapshot, then compare status and capability aliases.
  // These are sideband register reads, never command packets or a remap.
  // Edge counts tell a real FPGA handshake from a clock-linked RVALID: only
  // register 0x01 waits for a core-clock snapshot (several HCLK edges).
  const uint8_t addresses[] = {1, 2, 0x21, 0x23};
  uint8_t values[4];
  unsigned edges[4];
  bool pre[4];
  for (unsigned i = 0; i < 4; ++i) {
    if (!read_at(addresses[i], values + i)) {
      Serial.print("GPU SWAPTEST: timeout at register 0x");
      Serial.println(addresses[i], HEX);
      return; // read_at already released the bus on timeout.
    }
    edges[i] = read_edges; pre[i] = read_pre_valid;
  }
  Serial.print("GPU SWAPTEST:");
  for (unsigned i = 1; i < 4; ++i) {
    Serial.print(" "); Serial.print(values[i], HEX);
  }
  Serial.print("; flags=0x"); Serial.print(values[0], HEX);
  Serial.print("; edges=");
  for (unsigned i = 0; i < 4; ++i) { if (i) Serial.print(" "); Serial.print(edges[i]); }
  Serial.print("; pre=");
  for (unsigned i = 0; i < 4; ++i) { if (i) Serial.print(" "); Serial.print(pre[i] ? 1 : 0); }
  Serial.println("");
  release_bus();
}

void gpu_display_latchtest() {
  if (refuse_diagnostic("GPU_LATCHTEST")) return;
  release_bus();
  // Fresh GPU reset, then capability reads that never start at 0x40. Each
  // address differs from the previous one, so every read writes a new latch.
  pulse_gpu_reset();
  const uint8_t addresses[] = {0x41, 0x42, 0x43, 0x41};
  uint8_t values[4];
  unsigned edges[4];
  for (unsigned i = 0; i < 4; ++i) {
    if (!read_at(addresses[i], values + i)) {
      Serial.print("GPU LATCHTEST: timeout at register 0x");
      Serial.println(addresses[i], HEX);
      return; // read_at already released the bus on timeout.
    }
    edges[i] = read_edges;
  }
  Serial.print("GPU LATCHTEST:");
  for (unsigned i = 0; i < 4; ++i) { Serial.print(" "); Serial.print(values[i], HEX); }
  Serial.print("; edges=");
  for (unsigned i = 0; i < 4; ++i) { if (i) Serial.print(" "); Serial.print(edges[i]); }
  Serial.print("; expected="); Serial.print(NanoGpu::kProtocolMinor, HEX);
  Serial.print(" 8 20 "); Serial.println(NanoGpu::kProtocolMinor, HEX);
  release_bus();
}

void gpu_display_drive(uint8_t byte) {
  if (gpu.ready()) { Serial.println("GPU_DRIVE is for an offline link; use GPU_STATUS."); return; }
  // Start from released strobes with HCLK LOW, then stop an address write
  // before its rising edge. No edge occurs, so the GPU latches nothing; RD_N
  // stays HIGH, so the GPU does not drive the data pins.
  release_bus();
  write_data(byte);
  digitalWrite(kAddress, LOW); digitalWrite(kWrite, LOW);
  delayMicroseconds(kDiagnosticPhaseUs);
  drive_held = true;
  Serial.print("GPU DRIVE: address phase held with 0x"); Serial.print(byte, HEX);
  Serial.println("; HCLK LOW, no clock edge; use GPU_RELEASE to end.");
  gpu_display_diagnostics();
}

void gpu_display_hold() {
  if (gpu.ready()) { Serial.println("GPU_HOLD is for an offline link; use GPU_STATUS."); return; }
  release_bus();
  // RVALID must stay LOW with RD_N HIGH, regardless of HCLK. This also
  // distinguishes a real read handshake from a clock-linked input.
  low();
  const int idle_low = digitalRead(kValid);
  high();
  const int idle_high = digitalRead(kValid);
  low();
  Serial.print("GPU IDLE: RVALID_LOWCLK="); Serial.print(idle_low);
  Serial.print("; RVALID_HIGHCLK="); Serial.print(idle_high);
  Serial.println("; expected=0/0");
  // Force a fresh address latch. This is a sideband read, never a packet.
  if (!select(65)) { Serial.println("GPU HOLD: address timeout; bus released."); return; }
  // PIO completed the address latch. Keep that FPGA address while returning
  // the pads to SIO for the manual read hold.
  release_bus();
  digitalWrite(kWrite, HIGH); digitalWrite(kRead, HIGH); release_data(); low();
  digitalWrite(kAddress, HIGH); digitalWrite(kRead, LOW); delayMicroseconds(kDiagnosticPhaseUs);
  const uint32_t start = micros();
  bool valid;
  for (;;) {
    high();
    valid = digitalRead(kValid) == HIGH;
    if (valid || (uint32_t)(micros() - start) >= kTimeoutUs) break;
    low();
  }
  // Deliberately keep the read active, even for bad data or missing RVALID,
  // so a meter can measure stable control/data levels at both boards.
  read_held = true;
  Serial.print("GPU HOLD: register=0x41; expected=0x0");
  Serial.print(NanoGpu::kProtocolMinor, HEX); Serial.print("; ");
  Serial.println(valid ? "read held; use GPU_RELEASE to end." :
                         "RVALID timeout; read held; use GPU_RELEASE to end.");
  gpu_display_diagnostics();
}

void gpu_display_release() {
  if (!read_held && !drive_held) { Serial.println("GPU RELEASE: no hold active."); return; }
  // release_bus raises WR_N/ALE_N/RD_N before releasing data; HCLK is already
  // LOW for a drive hold, so ending it adds no rising edge.
  release_bus();
  Serial.println("GPU RELEASE: bus released; client remains offline.");
}
