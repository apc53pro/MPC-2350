#include "mouse_runtime.h"
#include "mouse_protocol.h"
#include "ps2_pio_transport.h"
#include "mouse_input_state.h"

#include "hardware/sync.h"
#include "pico/platform.h"
#include "pico/time.h"

namespace
{
constexpr uint8_t kResponseQueueSize = 16;
constexpr uint8_t kResponseQueueMask = kResponseQueueSize - 1;
constexpr uint32_t kRetryUs = 2000000;
constexpr uint32_t kAckTimeoutUs = 500000;
constexpr uint32_t kSelfTestTimeoutUs = 1500000;
constexpr uint32_t kCommandTurnaroundUs = 200;
constexpr uint8_t kMaxResetAttempts = 3;
// Keyboard pointer: one pixel on press; after the delay, 100 steps a second
// from 2 pixels, one more every 50 ms, up to 12 (1200 pixels a second).
constexpr uint32_t kKeyRepeatDelayUs = 250000;
constexpr uint32_t kKeyStepUs = 10000;
constexpr uint32_t kKeyRampUs = 50000;
constexpr int32_t kKeyMinStep = 2;
constexpr int32_t kKeyMaxStep = 12;

enum class InitState : uint8_t { RetryWait, Quiet, NeedSend, AwaitAck, AwaitBat, AwaitId, AwaitWheelId, Ready };
enum class Command : uint8_t {
  Reset = 0xff, SetRate = 0xf3, RateValue = 0, ReadId = 0xf2, Enable = 0xf4
};
constexpr uint8_t kWheelRates[] = {200, 100, 80};

// Streaming writes occur only on Core 1. Foreground state changes mask its IRQs
// briefly, so there is always a single snapshot writer. All shared fields are
// atomics: the sequence check does not rely on racing ordinary C++ accesses.
struct PublishedState
{
  uint32_t sequence = 0;
  int32_t x = 320;
  int32_t y = 240;
  uint32_t buttons = 0;
  int32_t wheel = 0;
  uint32_t reports = 0;
  uint32_t connected = 0;
} g_published;

MouseState g_state = {320, 240, 0, 0, 0, false};
ps2mouse::Decoder g_decoder;
uint8_t g_streaming = 0;
struct ReceivedByte
{
  uint8_t data;
  bool after_idle;
};
ReceivedByte g_responses[kResponseQueueSize] = {};
uint8_t g_response_head = 0;
uint8_t g_response_tail = 0;
uint8_t g_response_error = 0;
uint8_t g_reconnect_requested = 0;
uint32_t g_reconnect_count = 0;
uint32_t g_last_rx_us = 0;
bool g_initialized = false;
bool g_polling = false;
InitState g_init_state = InitState::RetryWait;
Command g_command = Command::Reset;
uint8_t g_command_resends = 0;
uint8_t g_reset_attempts = 0;
bool g_wake_bat_pending = false;
uint32_t g_wake_deadline_us = 0;
uint32_t g_deadline_us = 0;
bool g_skip_wheel_probe = false;
bool g_wheel_retry_used = false;
uint8_t g_wheel_rate_step = 0;
MouseInputState g_input;
MouseTraceBuffer g_trace;
uint32_t g_input_lock = 0;
// Keyboard pointer state; Core 1 only (keyboard decoder and poll).
uint8_t g_key_directions = 0;
uint32_t g_key_buttons = 0;
bool g_key_pointer = false;
uint32_t g_key_held_since_us = 0;
uint32_t g_key_next_us = 0;

class InputGuard
{
public:
  InputGuard() : irq_(save_and_disable_interrupts())
  {
    uint32_t expected = 0;
    while(!__atomic_compare_exchange_n(&g_input_lock, &expected, 1u, false,
                                       __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) expected = 0;
  }
  ~InputGuard()
  {
    __atomic_store_n(&g_input_lock, 0u, __ATOMIC_RELEASE);
    restore_interrupts(irq_);
  }
  InputGuard(const InputGuard &) = delete;
  InputGuard &operator=(const InputGuard &) = delete;
private:
  uint32_t irq_;
};

static void __not_in_flash_func(publish_state_locked)(const NativeMouseMotionV1 &motion,
                                                       uint32_t timestamp)
{
  const bool connected = g_state.connected || g_key_pointer;
  const uint32_t buttons = g_state.buttons | g_key_buttons;
  g_input.report(g_state.x, g_state.y, buttons, connected, motion, timestamp);
  __atomic_fetch_add(&g_published.sequence, 1u, __ATOMIC_SEQ_CST);
  __atomic_store_n(&g_published.x, g_state.x, __ATOMIC_RELAXED);
  __atomic_store_n(&g_published.y, g_state.y, __ATOMIC_RELAXED);
  __atomic_store_n(&g_published.buttons, buttons, __ATOMIC_RELAXED);
  __atomic_store_n(&g_published.wheel, g_state.wheel, __ATOMIC_RELAXED);
  __atomic_store_n(&g_published.reports, g_state.reports, __ATOMIC_RELAXED);
  __atomic_store_n(&g_published.connected, connected ? 1u : 0u, __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_published.sequence, 1u, __ATOMIC_RELEASE);
}

static void publish_state()
{
  InputGuard guard;
  publish_state_locked({}, time_us_32());
}

static void __not_in_flash_func(process_stream_byte)(ReceivedByte received)
{
  InputGuard guard;
  const uint32_t now = time_us_32();
  NativeMouseMotionV1 motion = {};
  if(g_decoder.feed(received.data, received.after_idle, g_state, &motion, !g_input.relative_mode()))
  {
    uint32_t raw = (uint32_t)g_decoder.bytes[0] | ((uint32_t)g_decoder.bytes[1] << 8) |
                   ((uint32_t)g_decoder.bytes[2] << 16);
    if(g_decoder.device_id == 3 || g_decoder.device_id == 4) raw |= (uint32_t)g_decoder.bytes[3] << 24;
    g_trace.record_packet({now, raw, g_decoder.device_id,
                           motion.dx, motion.dy, motion.wheel, g_state.x, g_state.y});
    publish_state_locked(motion, now);
  }
}

// Moves the pointer like a mouse report with this motion and no button change.
void key_pointer_step(uint8_t directions, int32_t pixels)
{
  const int32_t dx = ((directions & MOUSE_KEY_RIGHT) ? pixels : 0) -
                     ((directions & MOUSE_KEY_LEFT) ? pixels : 0);
  const int32_t dy = ((directions & MOUSE_KEY_DOWN) ? pixels : 0) -
                     ((directions & MOUSE_KEY_UP) ? pixels : 0);
  if(!dx && !dy) return;
  InputGuard guard;
  g_key_pointer = true;
  if(!g_input.relative_mode())
  {
    g_state.x = ps2mouse::clamp_coordinate(g_state.x + dx, ps2mouse::kScreenWidth);
    g_state.y = ps2mouse::clamp_coordinate(g_state.y + dy, ps2mouse::kScreenHeight);
  }
  ++g_state.reports;
  publish_state_locked({dx, dy, 0}, time_us_32());
}

// Runs on every pass of loop1(): kept in SRAM (see loop1()).
void __not_in_flash_func(key_pointer_poll)(uint32_t now_us)
{
  if(!g_key_directions || (int32_t)(now_us - g_key_next_us) < 0) return;
  const uint32_t held = now_us - g_key_held_since_us - kKeyRepeatDelayUs;
  int32_t pixels = kKeyMinStep + (int32_t)(held / kKeyRampUs);
  if(pixels > kKeyMaxStep) pixels = kKeyMaxStep;
  key_pointer_step(g_key_directions, pixels);
  g_key_next_us = now_us + kKeyStepUs;
}

void discard_responses()
{
  const uint32_t irq_state = save_and_disable_interrupts();
  __atomic_store_n(&g_response_tail, __atomic_load_n(&g_response_head, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
  __atomic_store_n(&g_response_error, 0u, __ATOMIC_RELEASE);
  restore_interrupts(irq_state);
}

bool __not_in_flash_func(pop_response)(ReceivedByte &byte)
{
  const uint8_t tail = __atomic_load_n(&g_response_tail, __ATOMIC_RELAXED);
  if(tail == __atomic_load_n(&g_response_head, __ATOMIC_ACQUIRE)) return false;
  byte = g_responses[tail];
  __atomic_store_n(&g_response_tail, (uint8_t)((tail + 1u) & kResponseQueueMask), __ATOMIC_RELEASE);
  return true;
}

uint8_t command_byte()
{
  return g_command == Command::RateValue ? kWheelRates[g_wheel_rate_step] : (uint8_t)g_command;
}

// Setup failure record for MOUSE_RECONNECT; written on Core 1, read on Core 0.
uint32_t g_fail_count = 0;
uint8_t g_fail_reason = MOUSE_FAIL_NONE, g_fail_command = 0, g_fail_reply = 0;

void retry_later(uint32_t now_us, MouseFailReason reason = MOUSE_FAIL_NONE, uint8_t reply = 0)
{
  if(reason != MOUSE_FAIL_NONE)
  {
    __atomic_store_n(&g_fail_reason, (uint8_t)reason, __ATOMIC_RELAXED);
    __atomic_store_n(&g_fail_command, command_byte(), __ATOMIC_RELAXED);
    __atomic_store_n(&g_fail_reply, reply, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_fail_count, 1u, __ATOMIC_RELEASE);
  }
  // The rate sequence can change packet length even if its ID reply is lost.
  // Reset before retrying the probe or falling back to the reset-time format.
  if(!g_skip_wheel_probe && g_command != Command::Reset)
  {
    g_reset_attempts = 0;
    g_skip_wheel_probe = g_wheel_retry_used;
    g_wheel_retry_used = true;
  }
  g_wheel_rate_step = 0;
  const uint32_t irq_state = save_and_disable_interrupts();
  __atomic_store_n(&g_streaming, 0u, __ATOMIC_RELEASE);
  g_decoder.reset();
  g_state.connected = false;
  g_state.buttons = 0;
  publish_state();
  restore_interrupts(irq_state);
  discard_responses();
  g_command = Command::Reset;
  g_command_resends = 0;
  // An absent mouse must not take 20 ms out of Core 1 every two seconds
  // forever. After a few attempts, only a new power-on BAT/ID or an explicit
  // reconnect request rearms command transmission.
  g_init_state = g_reset_attempts >= kMaxResetAttempts ? InitState::Quiet : InitState::RetryWait;
  g_wake_bat_pending = false;
  g_deadline_us = now_us + kRetryUs;
}

void next_command(Command command)
{
  g_command = command;
  g_command_resends = 0;
  g_init_state = InitState::NeedSend;
}

void enable_streaming()
{
  const uint32_t irq_state = save_and_disable_interrupts();
  g_decoder.reset();
  g_state.buttons = 0;
  g_state.connected = true;
  publish_state();
  restore_interrupts(irq_state);
  g_reset_attempts = 0;
  g_init_state = InitState::Ready;
}

bool is_mouse_id(uint8_t byte)
{
  return byte == 0 || byte == 3 || byte == 4;
}

void configure_after_self_test(uint8_t id)
{
  g_decoder.set_device_id(id);
  // A successful self-test already selected stream mode and disabled reporting.
  g_wheel_rate_step = 0;
  next_command(g_skip_wheel_probe ? Command::Enable : Command::SetRate);
}

void process_response(uint8_t byte, uint32_t now_us)
{
  if(g_init_state == InitState::RetryWait || g_init_state == InitState::Quiet)
  {
    if(byte == 0xaau)
    {
      g_wake_bat_pending = true;
      g_wake_deadline_us = now_us + kAckTimeoutUs;
    }
    else if(g_wake_bat_pending && (int32_t)(now_us - g_wake_deadline_us) < 0 &&
            is_mouse_id(byte))
    {
      if(g_init_state == InitState::Quiet)
      {
        g_skip_wheel_probe = false;
        g_wheel_retry_used = false;
      }
      g_wake_bat_pending = false;
      g_reset_attempts = 0;
      configure_after_self_test(byte);
    }
    else g_wake_bat_pending = false;
  }
  else if(g_init_state == InitState::AwaitWheelId ||
          (g_init_state == InitState::AwaitAck && g_command == Command::ReadId && is_mouse_id(byte)))
  {
    // Some mice reply to Get ID with the ID byte alone.
    if(is_mouse_id(byte))
    {
      g_decoder.set_device_id(byte);
      next_command(Command::Enable);
    }
    else retry_later(now_us, MOUSE_FAIL_UNEXPECTED, byte);
  }
  else if(g_init_state == InitState::AwaitAck)
  {
    if(g_command == Command::Reset && byte == 0xaau)
    {
      g_init_state = InitState::AwaitId;
      g_deadline_us = now_us + kAckTimeoutUs;
    }
    else if(byte == 0xfeu)
    {
      if(g_command_resends++ < 2) g_init_state = InitState::NeedSend;
      else retry_later(now_us, MOUSE_FAIL_REFUSED, byte);
    }
    else if(byte == 0xfcu || byte == 0xfdu)
    {
      retry_later(now_us, MOUSE_FAIL_REFUSED, byte);
    }
    else if(byte == 0xfau)
    {
      switch(g_command)
      {
        case Command::Reset:
          g_init_state = InitState::AwaitBat;
          g_deadline_us = now_us + kSelfTestTimeoutUs;
          break;
        case Command::SetRate: next_command(Command::RateValue); break;
        case Command::RateValue:
          if(++g_wheel_rate_step < sizeof(kWheelRates)) next_command(Command::SetRate);
          else next_command(Command::ReadId);
          break;
        case Command::ReadId:
          g_init_state = InitState::AwaitWheelId;
          g_deadline_us = now_us + kAckTimeoutUs;
          break;
        case Command::Enable: enable_streaming(); break;
      }
    }
  }
  else if(g_init_state == InitState::AwaitBat)
  {
    if(byte == 0xaau)
    {
      g_init_state = InitState::AwaitId;
      g_deadline_us = now_us + kAckTimeoutUs;
    }
    else if(byte == 0xfcu || byte == 0xfdu) retry_later(now_us, MOUSE_FAIL_REFUSED, byte);
  }
  else if(g_init_state == InitState::AwaitId)
  {
    if(is_mouse_id(byte)) configure_after_self_test(byte);
    else retry_later(now_us, MOUSE_FAIL_UNEXPECTED, byte);
  }
}
}

void mouse_runtime_init()
{
  const uint32_t irq_state = save_and_disable_interrupts();
  { InputGuard guard; g_input.reset(); }
  g_trace.reset();
  __atomic_store_n(&g_streaming, 0u, __ATOMIC_RELEASE);
  g_state = {320, 240, 0, 0, 0, false};
  g_decoder.set_device_id(0);
  g_response_head = g_response_tail = g_response_error = 0;
  g_command = Command::Reset;
  g_command_resends = 0;
  g_reset_attempts = 0;
  g_wake_bat_pending = false;
  g_skip_wheel_probe = g_wheel_retry_used = false;
  g_wheel_rate_step = 0;
  g_key_directions = 0;
  g_key_buttons = 0;
  g_key_pointer = false;
  g_init_state = InitState::RetryWait;
  // Allow the mouse's power-on self-test before requesting a known reset.
  g_last_rx_us = time_us_32();
  g_deadline_us = g_last_rx_us + 500000u;
  g_initialized = true;
  publish_state();
  restore_interrupts(irq_state);
}

void mouse_runtime_set_key_motion(uint8_t directions)
{
  directions &= MOUSE_KEY_UP | MOUSE_KEY_DOWN | MOUSE_KEY_LEFT | MOUSE_KEY_RIGHT;
  const uint8_t added = (uint8_t)(directions & ~g_key_directions);
  const uint32_t now = time_us_32();
  if(!g_key_directions && directions)
  {
    g_key_held_since_us = now;
    g_key_next_us = now + kKeyRepeatDelayUs;
  }
  g_key_directions = directions;
  if(added) key_pointer_step(added, 1);
}

void mouse_runtime_set_key_buttons(uint32_t buttons)
{
  if(buttons == g_key_buttons) return;
  InputGuard guard;
  g_key_buttons = buttons;
  g_key_pointer = true;
  ++g_state.reports;
  publish_state_locked({}, time_us_32());
}

void mouse_runtime_key_wheel(int32_t steps)
{
  if(!steps) return;
  InputGuard guard;
  g_key_pointer = true;
  g_state.wheel += steps;
  ++g_state.reports;
  publish_state_locked({0, 0, steps}, time_us_32());
}

void mouse_runtime_get_setup_status(MouseSetupStatus &status)
{
  status.reconnect_count = __atomic_load_n(&g_reconnect_count, __ATOMIC_ACQUIRE);
  status.failures = __atomic_load_n(&g_fail_count, __ATOMIC_ACQUIRE);
  status.reason = __atomic_load_n(&g_fail_reason, __ATOMIC_RELAXED);
  status.command = __atomic_load_n(&g_fail_command, __ATOMIC_RELAXED);
  status.reply = __atomic_load_n(&g_fail_reply, __ATOMIC_RELAXED);
  status.streaming = __atomic_load_n(&g_streaming, __ATOMIC_ACQUIRE) != 0;
  status.device_id = g_decoder.device_id;
}

void mouse_runtime_reconnect(bool basic)
{
  __atomic_store_n(&g_reconnect_requested, basic ? 2u : 1u, __ATOMIC_RELEASE);
}

void __not_in_flash_func(mouse_runtime_receive)(uint8_t byte, bool valid, bool after_idle)
{
  const uint32_t now = time_us_32();
  __atomic_store_n(&g_last_rx_us, now, __ATOMIC_RELAXED);
  const uint32_t trace_status = (uint32_t)g_decoder.count | ((uint32_t)g_decoder.device_id << 8) |
      (g_decoder.recovering ? 1u << 16 : 0u) |
      (__atomic_load_n(&g_streaming, __ATOMIC_ACQUIRE) ? 1u << 17 : 0u) |
      (after_idle ? 1u << 18 : 0u) |
      ((uint32_t)g_init_state << 24);
  g_trace.record_byte(now, byte, valid, trace_status);
  if(!valid)
  {
    if(__atomic_load_n(&g_streaming, __ATOMIC_ACQUIRE))
    {
      g_decoder.invalidate();
      // A lost button-release packet must not leave a button latched down.
      g_state.buttons = 0;
      publish_state();
    }
    else
    {
      g_decoder.reset();
      __atomic_store_n(&g_response_error, 1u, __ATOMIC_RELEASE);
    }
    return;
  }

  if(__atomic_load_n(&g_streaming, __ATOMIC_ACQUIRE))
  {
    process_stream_byte({byte, after_idle});
    return;
  }

  const uint8_t head = __atomic_load_n(&g_response_head, __ATOMIC_RELAXED);
  const uint8_t next = (uint8_t)((head + 1u) & kResponseQueueMask);
  if(next == __atomic_load_n(&g_response_tail, __ATOMIC_ACQUIRE))
  {
    __atomic_store_n(&g_response_error, 1u, __ATOMIC_RELEASE);
    return;
  }
  g_responses[head] = {byte, after_idle};
  __atomic_store_n(&g_response_head, next, __ATOMIC_RELEASE);
}

// Runs on every pass of loop1(): kept in SRAM (see loop1()).
void __not_in_flash_func(mouse_runtime_poll)()
{
  if(!g_initialized || g_polling) return;
  g_polling = true;
  const uint32_t now_us = time_us_32();
  key_pointer_poll(now_us);
  const uint8_t reconnect = __atomic_exchange_n(&g_reconnect_requested, 0u, __ATOMIC_ACQ_REL);
  if(reconnect)
  {
    retry_later(now_us);
    g_reset_attempts = 0;
    g_skip_wheel_probe = reconnect == 2u;
    g_wheel_retry_used = false;
    next_command(Command::Reset);
    __atomic_add_fetch(&g_reconnect_count, 1u, __ATOMIC_RELEASE);
  }
  if(__atomic_exchange_n(&g_response_error, 0u, __ATOMIC_ACQ_REL))
    retry_later(now_us, MOUSE_FAIL_BAD_FRAME);

  ReceivedByte byte;
  for(uint8_t budget = 0; budget < kResponseQueueSize &&
      g_init_state != InitState::Ready && pop_response(byte); ++budget)
    process_response(byte.data, now_us);

  if(g_init_state == InitState::Ready && !__atomic_load_n(&g_streaming, __ATOMIC_ACQUIRE))
  {
    // Bytes queued after F4's ACK are mouse reports. Drain them in order
    // before the IRQ can send a newer byte directly to the decoder.
    const uint32_t irq_state = save_and_disable_interrupts();
    if(__atomic_exchange_n(&g_response_error, 0u, __ATOMIC_ACQ_REL))
      retry_later(now_us, MOUSE_FAIL_BAD_FRAME);
    else
    {
      while(pop_response(byte)) process_stream_byte(byte);
      __atomic_store_n(&g_streaming, 1u, __ATOMIC_RELEASE);
    }
    restore_interrupts(irq_state);
  }

  const bool waiting_for_power_on_id = g_wake_bat_pending &&
      (int32_t)(now_us - g_wake_deadline_us) < 0;
  if(g_init_state == InitState::RetryWait && !waiting_for_power_on_id &&
     (int32_t)(now_us - g_deadline_us) >= 0)
  {
    g_wake_bat_pending = false;
    discard_responses();
    next_command(Command::Reset);
  }
  else if((g_init_state == InitState::AwaitAck || g_init_state == InitState::AwaitBat ||
           g_init_state == InitState::AwaitId || g_init_state == InitState::AwaitWheelId) &&
          (int32_t)(now_us - g_deadline_us) >= 0)
  {
    retry_later(now_us, MOUSE_FAIL_NO_REPLY);
  }

  // PIO delivers the byte at the falling edge of its stop bit. Give the
  // mouse time to finish that clock before asserting the next host inhibit.
  const uint32_t last_rx = __atomic_load_n(&g_last_rx_us, __ATOMIC_RELAXED);
  if(g_init_state == InitState::NeedSend &&
     (uint32_t)(time_us_32() - last_rx) >= kCommandTurnaroundUs)
  {
    if(g_command == Command::Reset && !g_command_resends) ++g_reset_attempts;
    g_init_state = InitState::AwaitAck;
    g_deadline_us = time_us_32() + kAckTimeoutUs;
    const Ps2TxResult result = ps2_pio_send_byte(Ps2Port::Mouse, command_byte());
    if(result != Ps2TxResult::Ok)
      retry_later(time_us_32(), MOUSE_FAIL_TX, (uint8_t)result);
  }
  g_polling = false;
}

void mouse_runtime_get_state(MouseState &state)
{
  uint32_t before;
  do
  {
    before = __atomic_load_n(&g_published.sequence, __ATOMIC_ACQUIRE);
    if(before & 1u) continue;
    state.x = __atomic_load_n(&g_published.x, __ATOMIC_RELAXED);
    state.y = __atomic_load_n(&g_published.y, __ATOMIC_RELAXED);
    state.buttons = __atomic_load_n(&g_published.buttons, __ATOMIC_RELAXED);
    state.wheel = __atomic_load_n(&g_published.wheel, __ATOMIC_RELAXED);
    state.reports = __atomic_load_n(&g_published.reports, __ATOMIC_RELAXED);
    state.connected = __atomic_load_n(&g_published.connected, __ATOMIC_RELAXED) != 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
  }
  while((before & 1u) || before != __atomic_load_n(&g_published.sequence, __ATOMIC_ACQUIRE));
}

void mouse_input_set_focus(uint32_t pid)
{
  InputGuard guard;
  g_input.focus(pid);
}

bool mouse_runtime_get_trace(MouseTraceSnapshot &trace)
{
  return g_trace.snapshot(trace);
}

void mouse_input_release(uint32_t pid)
{
  InputGuard guard;
  g_input.release(pid);
}

void mouse_input_get_state(uint32_t pid, NativeMouseStateV1 &state)
{
  InputGuard guard;
  g_input.state(pid, state);
}

bool mouse_input_poll_event(uint32_t pid, NativeMouseEventV1 &event)
{
  InputGuard guard;
  return g_input.poll(pid, event);
}

void mouse_input_read_motion(uint32_t pid, NativeMouseMotionV1 &motion)
{
  InputGuard guard;
  g_input.read_motion(pid, motion);
}

bool mouse_input_set_cursor_visible(uint32_t pid, bool visible)
{
  InputGuard guard;
  const bool allowed = g_input.set_cursor(pid, visible);
  return allowed;
}

bool mouse_input_set_relative_mode(uint32_t pid, bool enabled)
{
  InputGuard guard;
  const bool allowed = g_input.set_relative(pid, enabled);
  return allowed;
}

uint32_t mouse_input_dropped_events(uint32_t pid)
{
  InputGuard guard;
  return g_input.dropped(pid);
}
