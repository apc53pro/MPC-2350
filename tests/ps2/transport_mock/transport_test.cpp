#include <cassert>
#include <cstdio>
#include <vector>
#include "mock_hardware.h"

namespace mock {
constexpr uint8_t kMouseClock = 46, kMouseData = 45;
enum Mode { Normal, Absent, NoAck, StuckLow, ClockStops, AckClockLow, AckDataLow };
Mode mode;
uint32_t now;
bool output[NUM_BANK0_GPIOS], value[NUM_BANK0_GPIOS];
bool irq_enabled, irq_pending;
bool check_wait_irqs;
void (*handler)();
bool started, response_sent;
uint32_t first_fall, rise_delay;
constexpr uint32_t kHalfPeriod = 40;  // Nominal EM84510 clock, in microseconds.
constexpr uint32_t kBit = 2 * kHalfPeriod;
constexpr uint32_t kAck = 10 * kBit;
constexpr uint32_t kEnd = 11 * kBit;
std::vector<int> host_bits;
std::vector<uint8_t> received;
std::vector<bool> idle_markers;
int receive_errors;
bool device_clock() {
  if (mode == StuckLow || (started && now < first_fall - kHalfPeriod)) return false;
  if (started && mode == ClockStops && now >= first_fall + 4 * kBit) return true;
  if (started && mode == AckClockLow && now >= first_fall + kAck) return false;
  if (!started || now < first_fall || now >= first_fall + kEnd) return true;
  return ((now - first_fall) % kBit) >= kHalfPeriod;
}
bool device_data() {
  if (mode == NoAck || !started || now < first_fall + kAck) return true;
  return mode != AckDataLow && now >= first_fall + kEnd;
}
void pump_irq() {
  if (irq_enabled && irq_pending && handler) {
    irq_pending = false;
    handler();
  }
}
void advance(uint32_t duration) {
  if (check_wait_irqs && duration) assert(irq_enabled);
  for (uint32_t i = 0; i < duration; ++i) {
    ++now;
    // A device can recognize a request only if DATA is still low when CLK
    // actually rises. On a cable the rise can lag the direction change.
    if (started && now == first_fall - kHalfPeriod && !output[kMouseData])
      started = false;
    if (started && now >= first_fall && now < first_fall + kAck &&
        (now - first_fall) % kBit == kHalfPeriod) {
      host_bits.push_back(!(output[kMouseData] && !value[kMouseData]));
    }
  }
}
void enqueue(uint sm, uint8_t byte, bool after_idle = false) {
  const uint parity = 1 ^ (__builtin_parity((uint)byte));
  const uint frame = ((uint)byte << 1) | (parity << 9) | 1024;
  mock_pio.fifo[sm].push_back((frame << 20) | (after_idle ? 1u << 31 : 0u));
  irq_pending = true;
  pump_irq();
}
} // namespace mock

void gpio_init(uint8_t pin) { mock::output[pin] = false; mock::value[pin] = false; }
void gpio_pull_up(uint8_t) {}
void gpio_put(uint8_t pin, bool value) {
  // The real transport must never drive PS/2 HIGH.
  assert(!value);
  mock::value[pin] = value;
}
void gpio_set_dir(uint8_t pin, bool output) {
  const bool was_output = mock::output[pin];
  mock::output[pin] = output;
  if (pin == mock::kMouseClock && was_output && !output) {
    if (!mock::started && mock::output[mock::kMouseData] &&
        mock::mode != mock::Absent && mock::mode != mock::StuckLow) {
      mock::started = true;
      mock::first_fall = mock::now + mock::rise_delay + mock::kHalfPeriod;
    } else if (mock::started && mock::now >= mock::first_fall + mock::kEnd && !mock::response_sent) {
      // Deliver FA immediately at clock release to stress the receiver-arm race.
      assert(mock_pio.enabled[1]);
      mock::response_sent = true;
      mock::enqueue(1, 0xfa);
    }
  }
}
bool gpio_get(uint8_t pin) {
  if (mock::output[pin] && !mock::value[pin]) return false;
  if (pin == mock::kMouseClock) return mock::device_clock();
  if (pin == mock::kMouseData) return mock::device_data();
  return true;
}
uint32_t time_us_32() { return mock::now; }
bool gpio_get_dir(uint8_t pin) { return mock::output[pin]; }
uint32_t gpio_get_function(uint8_t) { return 5; } // GPIO_FUNC_SIO
void busy_wait_us_32(uint32_t us) { mock::advance(us); }
void tight_loop_contents() { mock::advance(1); }
uint32_t save_and_disable_interrupts() {
  const bool old = mock::irq_enabled;
  mock::irq_enabled = false;
  return old;
}
void restore_interrupts(uint32_t previous) { mock::irq_enabled = previous; mock::pump_irq(); }
void irq_set_exclusive_handler(uint, void (*handler)()) { mock::handler = handler; }
void irq_set_enabled(uint, bool enabled) { mock::irq_enabled = enabled; mock::pump_irq(); }

#include "ps2_pio_transport.cpp"

void callback(uint8_t byte, bool valid, bool after_idle) {
  if (valid) {
    mock::received.push_back(byte);
    mock::idle_markers.push_back(after_idle);
  } else ++mock::receive_errors;
}
void fresh(mock::Mode mode = mock::Normal, uint32_t rise_delay = 0) {
  mock::rise_delay = rise_delay;
  mock::mode = mode;
  mock::now = 0;
  for (uint i = 0; i < NUM_BANK0_GPIOS; ++i) mock::output[i] = mock::value[i] = false;
  mock::irq_enabled = mock::irq_pending = false;
  mock::check_wait_irqs = false;
  mock::handler = nullptr;
  mock::started = mock::response_sent = false;
  mock::host_bits.clear(); mock::received.clear(); mock::receive_errors = 0;
  mock::idle_markers.clear();
  mock_pio = PioMock{};
  ready = flash_paused = false;
  assert(ps2_pio_begin(28, 27, mock::kMouseClock, mock::kMouseData, callback, callback));
  assert(mock_pio.gpio_base == 16);
  assert(mock_pio.sm[0].execctrl == (12u << 24) && mock_pio.sm[0].pinctrl == (11u << 15));
  assert(mock_pio.sm[1].execctrl == (30u << 24) && mock_pio.sm[1].pinctrl == (29u << 15));
}

int main() {
  fresh();
  irq_set_enabled(PIO1_IRQ_0, false);
  mock::enqueue(1, 0x38, true);
  mock::enqueue(1, 0xff);
  mock::enqueue(1, 0x08, true);
  irq_set_enabled(PIO1_IRQ_0, true);
  assert((mock::received == std::vector<uint8_t>{0x38, 0xff, 0x08}));
  assert((mock::idle_markers == std::vector<bool>{true, false, true}));

  // Reset and enable reporting are the two commands used by BASIC.
  // Check the actual bits seen by the device, even if the host thought it got an ACK.
  for (uint byte : {0xffu, 0xf4u}) {
    fresh(mock::Normal, 1);
    const bool sent = ps2_pio_send_byte(Ps2Port::Mouse, (uint8_t)byte) == Ps2TxResult::Ok;
    unsigned sampled = 0;
    for (uint bit = 0; bit < 8 && bit < mock::host_bits.size(); ++bit)
      sampled |= mock::host_bits[bit] << bit;
    std::printf("CLK rise 1 us: sent %02X, device sampled %u bits, data %02X, host result %s\n",
                byte, (unsigned)mock::host_bits.size(), sampled, sent ? "ACK" : "timeout");
    assert(sent && mock::host_bits.size() == 10 && sampled == byte);
  }

  for (uint32_t rise_delay : {0u, 1u, 3u, 10u}) {
    for (uint byte = 0; byte < 256; ++byte) {
      fresh(mock::Normal, rise_delay);
      mock::check_wait_irqs = true;
      assert(ps2_pio_send_byte(Ps2Port::Mouse, (uint8_t)byte) == Ps2TxResult::Ok);
      assert(mock::host_bits.size() == 10); // Eight data, parity, stop.
      for (uint bit = 0; bit < 8; ++bit) assert(mock::host_bits[bit] == (int)((byte >> bit) & 1));
      assert(mock::host_bits[8] == (1 ^ __builtin_parity(byte)));
      assert(mock::host_bits[9] == 1);
      assert(mock::receive_errors == 0);
      assert(mock::received == std::vector<uint8_t>{0xfa});
      assert(mock::now < 20000);
      assert(!mock::output[mock::kMouseClock] && !mock::output[mock::kMouseData]);
    }
  }

  const struct { mock::Mode mode; Ps2TxResult result; } faults[] = {
    {mock::Absent, Ps2TxResult::NoDeviceClock}, {mock::NoAck, Ps2TxResult::NoAck},
    {mock::StuckLow, Ps2TxResult::ClockHeldLow}, {mock::ClockStops, Ps2TxResult::ClockStopped},
    {mock::AckClockLow, Ps2TxResult::AckClockHeldLow},
    {mock::AckDataLow, Ps2TxResult::AckDataHeldLow}
  };
  for (const auto &fault : faults) {
    fresh(fault.mode);
    mock::check_wait_irqs = true;
    assert(ps2_pio_send_byte(Ps2Port::Mouse, 0xf4) == fault.result);
    assert(mock::now >= 20000 && mock::now <= 20001);
    assert(mock::receive_errors == 1);
    const auto refused_at = mock::now;
    assert(ps2_pio_send_byte(Ps2Port::Mouse, 0xf4) == Ps2TxResult::Unavailable);
    assert(mock::now == refused_at);
    assert(mock::output[mock::kMouseClock]);
    mock::advance(151);
    ps2_pio_poll();
    assert(!ports[1].recovering && !mock::output[mock::kMouseClock]);
  }

  fresh();
  ps2_pio_flash_pause();
  assert(mock::output[28] && mock::output[mock::kMouseClock]);
  assert(!mock_pio.enabled[0] && !mock_pio.enabled[1]);
  assert(mock::now >= 150);
  Ps2PioDiagnostics input;
  ps2_pio_get_diagnostics(input);
  assert(input.ready && input.flash_paused && !(input.ctrl & 3u));
  assert(input.port[0].clock_output && input.port[1].clock_output);
  assert(!input.port[0].clock_high && !input.port[1].clock_high);
  assert(ps2_pio_send_byte(Ps2Port::Mouse, 0xf4) == Ps2TxResult::Unavailable);
  mock::advance(50000);
  ps2_pio_flash_resume();
  assert(!mock::output[28] && !mock::output[mock::kMouseClock]);
  assert(mock_pio.enabled[0] && mock_pio.enabled[1]);
  assert(mock::receive_errors == 2);
  ps2_pio_get_diagnostics(input);
  assert(!input.flash_paused && (input.ctrl & 3u) == 3u);
  assert(!input.port[0].clock_output && !input.port[1].clock_output);

  // Diagnostics must report a disabled/stopped SM without altering it, and
  // report FIFO contents without draining away the evidence of a freeze.
  pio_sm_set_enabled(pio1, 0, false);
  mock_pio.sm[0].pc = 3;
  mock_pio.sm[0].clkdiv = 0x1980000;
  mock_pio.fifo[0].push_back(0x12345678);
  const auto errors = mock::receive_errors;
  ps2_pio_get_diagnostics(input);
  assert(!(input.ctrl & 1u) && input.port[0].pc == 3 && input.port[0].rx_level == 1);
  assert(input.port[0].clkdiv == 0x1980000 && input.port[0].clock_function == 5);
  assert(mock_pio.fifo[0].size() == 1 && !mock_pio.enabled[0]);
  assert(mock::receive_errors == errors);

  fresh();
  mock_pio.fdebug.value = 1u << ports[1].sm;
  ps2_pio_poll();
  assert(ports[1].recovering && mock::output[mock::kMouseClock]);
  assert(mock::receive_errors == 1);
  mock::advance(151);
  ps2_pio_poll();
  assert(!ports[1].recovering && !mock::output[mock::kMouseClock]);

  std::puts("Actual transport host mock: GPIO46/45, 256 TX bytes/parity/stop at 4 rise delays, immediate FA, missing device/ACK deadlines, recovery refusal, FIFO stall, flash inhibit passed");
}
