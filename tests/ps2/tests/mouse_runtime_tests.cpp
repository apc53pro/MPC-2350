#include "mouse_runtime.h"
#include "ps2_pio_transport.h"
#include <assert.h>
#include <stdio.h>
#include <vector>

static uint32_t fake_now;
static uint32_t irq_depth;
static bool wire_ok = true;
static std::vector<uint8_t> sent;

uint32_t time_us_32() { return fake_now; }
uint32_t save_and_disable_interrupts() { return irq_depth++; }
void restore_interrupts(uint32_t state) { assert(irq_depth == state + 1); irq_depth = state; }
Ps2TxResult ps2_pio_send_byte(Ps2Port port, uint8_t byte)
{
  assert(port == Ps2Port::Mouse);
  assert(irq_depth == 0); // Command waits must never mask Core 1's interrupts.
  sent.push_back(byte);
  return wire_ok ? Ps2TxResult::Ok : Ps2TxResult::NoDeviceClock;
}
static MouseState snapshot()
{
  MouseState state;
  mouse_runtime_get_state(state);
  return state;
}
static void poll_at(uint32_t timestamp)
{
  fake_now = timestamp;
  mouse_runtime_poll();
  assert(irq_depth == 0);
}
static void receive(uint8_t byte, bool after_idle = false)
{
  fake_now += 700;
  mouse_runtime_receive(byte, true, after_idle);
}
static void reset_runtime(uint32_t now)
{
  fake_now = now;
  sent.clear();
  wire_ok = true;
  mouse_runtime_init();
  assert(!snapshot().connected);
  assert(!snapshot().connected && snapshot().x == 320 && snapshot().y == 240);
}
static void poll_after_response()
{
  const auto count = sent.size();
  mouse_runtime_poll();
  assert(sent.size() == count);
  poll_at(fake_now + 199u);
  assert(sent.size() == count);
  poll_at(fake_now + 1u);
}
static void ack_expect(uint8_t next)
{
  const auto count = sent.size();
  receive(0xfa); poll_after_response();
  assert(sent.size() == count + 1 && sent.back() == next);
}
static void negotiate_to_read_id()
{
  const auto count = sent.size();
  receive(0xfa); receive(0xaa); receive(0x00);
  poll_after_response();
  assert(sent.size() == count + 1 && sent.back() == 0xf3);
  for(uint8_t command : {200, 0xf3, 100, 0xf3, 80, 0xf2}) ack_expect(command);
}
static void initialize_to_read_id()
{
  reset_runtime(0);
  poll_at(499999);
  assert(sent.empty());
  poll_at(500000);
  assert(sent.size() == 1 && sent.back() == 0xff);
  negotiate_to_read_id();
}
static void reply_with_id(uint8_t id, bool acknowledge = true)
{
  const auto count = sent.size();
  if(acknowledge) receive(0xfa);
  receive(id); poll_after_response();
  assert(sent.size() == count + 1 && sent.back() == 0xf4);
}
static void initialize_to_enable(uint8_t id = 0)
{
  initialize_to_read_id();
  reply_with_id(id);
}
static void retry_reset()
{
  assert(!snapshot().connected);
  wire_ok = true;
  const auto count = sent.size();
  poll_at(fake_now + 2000000u);
  assert(sent.size() == count + 1 && sent.back() == 0xff);
}
static void finish_basic_fallback()
{
  retry_reset();
  receive(0xfa); receive(0xaa); receive(0); poll_after_response();
  assert(sent.back() == 0xf4); // No optional commands this attempt.
  receive(0xfa); mouse_runtime_poll();
  assert(snapshot().connected);
  const int32_t before_x = snapshot().x;
  receive(0x08); receive(1); receive(0);
  assert(snapshot().x == (before_x < 639 ? before_x + 1 : 639));
}

int main()
{
  initialize_to_enable();
  // A complete movement report can follow F4's ACK before loop1 runs again.
  receive(0xfa); receive(0x09); receive(200); receive(5);
  assert(!snapshot().connected);
  mouse_runtime_poll();
  MouseState state = snapshot();
  assert(state.connected && state.x == 520 && state.y == 235);
  assert(state.buttons == 1 && state.reports == 1);
  assert(snapshot().connected && snapshot().x == 520 && snapshot().y == 235);
  // During streaming the receive handler updates state without poll/render.
  receive(0x38); receive(56); receive(251);
  state = snapshot();
  assert(state.x == 320 && state.y == 240 && state.reports == 2);
  assert(state.buttons == 0 && state.x == 320 && state.y == 240);
  receive(0x0f); receive(0); receive(0);
  assert(snapshot().buttons == 7);
  mouse_runtime_receive(0, false, false);
  assert(snapshot().buttons == 0 && snapshot().connected);
  fake_now += 6000; // Fresh report after the damaged packet's remainder.
  receive(0x08, true); receive(1); receive(1);
  assert(snapshot().x == 321 && snapshot().y == 239);

  // Exercise the public NARM-facing API against the actual IRQ receiver.
  mouse_input_set_focus(7);
  receive(0x09); receive(200); receive(0);
  receive(0x08); receive(200); receive(0);
  assert(snapshot().x == 639); // Raw movement must still retain all 400 counts.
  NativeMouseStateV1 app_state;
  NativeMouseMotionV1 motion;
  NativeMouseEventV1 event;
  mouse_input_get_state(7, app_state);
  assert(app_state.x == 639 && app_state.buttons == 0);
  mouse_input_read_motion(8, motion);
  assert(motion.dx == 0);
  mouse_input_read_motion(7, motion);
  assert(motion.dx == 400 && motion.dy == 0);
  assert(mouse_input_poll_event(7, event) && (event.type & NARM_MOUSE_EVENT_PRESS));
  assert(mouse_input_poll_event(7, event) && (event.type & NARM_MOUSE_EVENT_RELEASE));
  assert(!mouse_input_poll_event(7, event));
  assert(mouse_input_set_relative_mode(7, true));
  receive(0x38); receive(156); receive(251); // -100, +5 screen delta.
  assert(snapshot().x == 639 && snapshot().y == 239);
  mouse_input_read_motion(7, motion);
  assert(motion.dx == -100 && motion.dy == 5);
  assert(!mouse_input_set_cursor_visible(8, false));
  mouse_input_set_focus(8);
  assert(snapshot().connected && snapshot().x == 639 && snapshot().y == 239);
  mouse_input_get_state(7, app_state);
  assert(app_state.x == 0 && app_state.buttons == 0 && app_state.flags == NARM_MOUSE_CONNECTED);
  assert(mouse_input_set_cursor_visible(8, false));
  mouse_input_release(8);

  // The reset ID is zero, but negotiation selects four-byte wheel packets.
  initialize_to_enable(3);
  mouse_input_set_focus(7);
  receive(0xfa); receive(0x09); receive(1); receive(2); receive(0xff);
  mouse_runtime_poll(); // Includes F4 ACK and the first report in one batch.
  state = snapshot();
  assert(state.connected && state.x == 321 && state.y == 238 && state.wheel == -1);
  assert(state.buttons == 1 && state.reports == 1);
  mouse_input_read_motion(7, motion);
  assert(motion.dx == 1 && motion.dy == -2 && motion.wheel == -1);
  bool wheel_event = false;
  while(mouse_input_poll_event(7, event))
    if(event.type & NARM_MOUSE_EVENT_WHEEL)
    { assert(event.wheel == -1 && event.x == 321 && event.y == 238); wheel_event = true; }
  assert(wheel_event);
  receive(0x39); receive(0); receive(0); receive(1);
  state = snapshot();
  assert(state.x == 321 && state.y == 238 && state.wheel == 0); // Negative-zero axes stay still.
  mouse_input_read_motion(7, motion);
  assert(motion.dx == 0 && motion.dy == 0 && motion.wheel == 1);
  assert(mouse_input_poll_event(7, event) && event.type == NARM_MOUSE_EVENT_WHEEL && event.wheel == 1);
  MouseTraceSnapshot trace = {};
  assert(mouse_runtime_get_trace(trace) && trace.reports == 2 && trace.invalid == 0);
  const MousePacketTrace &last = trace.packets[trace.packet_count - 1];
  assert(last.raw == 0x01000039u && last.device_id == 3 && last.dx == 0 && last.dy == 0);
  assert(last.wheel == 1 && last.x == 321 && last.y == 238);
  const MouseByteTrace &wire = trace.bytes[trace.byte_count - 1];
  assert((wire.value & 511u) == 257u && (wire.status & 255u) == 3u);
  assert(((wire.status >> 8) & 255u) == 3u && (wire.status & (1u << 17)));
  // A lost frame used to let 0x08/0xff payload bytes become false headers.
  receive(0x08); receive(120);
  mouse_runtime_receive(0, false, false);
  receive(0x08); receive(0xff); // Remainder/noise: discard until a report gap.
  assert(snapshot().reports == 2 && snapshot().x == 321 && snapshot().y == 238);
  fake_now += 6000;
  receive(0x08, true); receive(3); receive(4); receive(0xff);
  assert(snapshot().x == 324 && snapshot().y == 234 && snapshot().wheel == -1);
  assert(mouse_runtime_get_trace(trace) && trace.reports == 3 && trace.invalid == 1);
  bool saw_error = false;
  for(uint32_t i = 0; i < trace.byte_count; ++i) if(!(trace.bytes[i].value & 256u)) saw_error = true;
  assert(saw_error);

  // A new wire report can follow an incomplete one in the same F4 batch.
  initialize_to_enable();
  receive(0xfa); receive(0x38, true); receive(0xff);
  receive(0x08, true); receive(1); receive(2);
  mouse_runtime_poll();
  state = snapshot();
  assert(state.connected && state.reports == 1 && state.x == 321 && state.y == 238);

  initialize_to_enable(4);
  receive(0xfa); mouse_runtime_poll();
  receive(0x08); receive(0); receive(0); receive(0x3f);
  assert(snapshot().wheel == -1 && snapshot().buttons == (8u | 16u));

  // A missing ID triggers another wheel probe after reset.
  initialize_to_read_id();
  receive(0xfa); mouse_runtime_poll();
  poll_at(fake_now + 500000u);
  retry_reset();
  negotiate_to_read_id();
  // A valid ID can arrive without the separate command ACK.
  reply_with_id(3, false);
  mouse_input_set_focus(7);
  receive(0xfa); mouse_runtime_poll();
  receive(0x08, true); receive(0); receive(0); receive(0xff);
  assert(snapshot().connected && snapshot().wheel == -1);
  mouse_input_read_motion(7, motion);
  assert(motion.dx == 0 && motion.dy == 0 && motion.wheel == -1);

  // Two unknown IDs trigger fallback in the reset-time packet format.
  initialize_to_read_id();
  receive(0xfa); receive(0x7f); mouse_runtime_poll();
  retry_reset();
  negotiate_to_read_id();
  receive(0xfa); receive(0x7f); mouse_runtime_poll();
  finish_basic_fallback();

  // RESEND repeats the parameter itself, with bounded retries and fallback.
  initialize_to_read_id();
  receive(0xfe); poll_after_response(); assert(sent.back() == 0xf2);
  receive(0xfe); poll_after_response(); assert(sent.back() == 0xf2);
  receive(0xfe); mouse_runtime_poll();
  retry_reset();
  negotiate_to_read_id();
  receive(0xfc); mouse_runtime_poll();
  finish_basic_fallback();
  // Reconnect rearms wheel detection for a newly attached wheel mouse.
  mouse_runtime_reconnect();
  poll_at(fake_now + 200u);
  assert(sent.back() == 0xff);
  receive(0xfa); receive(0xaa); receive(0); poll_after_response();
  assert(sent.back() == 0xf3);
  ack_expect(200);
  receive(0xfe); poll_after_response(); assert(sent.back() == 200);
  ack_expect(0xf3); // The rate index advances only after ACK.
  receive(0xfc); mouse_runtime_poll();
  retry_reset();
  negotiate_to_read_id();
  receive(0xfc); mouse_runtime_poll();
  finish_basic_fallback();

  // A wire failure enabling reports must renegotiate before giving up the wheel.
  initialize_to_read_id();
  receive(0xfa); receive(3); wire_ok = false; poll_after_response();
  assert(sent.back() == 0xf4);
  retry_reset();
  negotiate_to_read_id();
  reply_with_id(4);
  receive(0xfa); mouse_runtime_poll();
  receive(0x08, true); receive(0); receive(0); receive(0x11);
  assert(snapshot().connected && snapshot().wheel == 1 && snapshot().buttons == 8u);

  reset_runtime(0);
  poll_at(500000);
  receive(0xfa); receive(0xaa); receive(0);
  wire_ok = false;
  poll_after_response();
  assert((sent == std::vector<uint8_t>{0xff,0xf3}));
  retry_reset();
  receive(0xfa); receive(0xaa); receive(0);
  wire_ok = false;
  poll_after_response();
  finish_basic_fallback();
  assert((sent == std::vector<uint8_t>{0xff,0xf3,0xff,0xf3,0xff,0xf4}));

  // Optional setup on the last reset attempt still gets a wheel retry and fallback.
  reset_runtime(0);
  wire_ok = false; poll_at(500000); poll_at(2500000);
  wire_ok = true; poll_at(4500000);
  assert(sent.size() == 3 && sent.back() == 0xff);
  receive(0xfa); receive(0xaa); receive(0); poll_after_response();
  assert(sent.back() == 0xf3);
  receive(0xfc); mouse_runtime_poll();
  retry_reset();
  negotiate_to_read_id();
  receive(0xfc); mouse_runtime_poll();
  finish_basic_fallback();

  // The extended ID timeout also remains bounded across micros() wrap.
  initialize_to_read_id();
  fake_now = 0xffffff00u;
  receive(0xfa); mouse_runtime_poll();
  const auto before_timeout = sent.size();
  poll_at(fake_now + 499999u); assert(sent.size() == before_timeout);
  poll_at(fake_now + 1u); retry_reset();
  negotiate_to_read_id();
  reply_with_id(3);

  // Complete power-on BAT and ID just after the reset deadline. The host
  // must leave the response intact and negotiate without a redundant Reset.
  reset_runtime(0);
  poll_at(499000);
  receive(0xaa);
  poll_at(500000);
  assert(sent.empty());
  receive(0);
  poll_after_response();
  assert((sent == std::vector<uint8_t>{0xf3}));
  for(uint8_t command : {200, 0xf3, 100, 0xf3, 80, 0xf2}) ack_expect(command);
  reply_with_id(3);
  receive(0xfa); mouse_runtime_poll();
  assert(snapshot().connected);
  receive(0x08); receive(5); receive(0); receive(1);
  assert(snapshot().reports == 1 && snapshot().x == 325 && snapshot().wheel == 1);

  // An isolated BAT byte delays Reset only for the bounded ID window.
  reset_runtime(0);
  poll_at(499000);
  receive(0xaa); mouse_runtime_poll();
  poll_at(999699);
  assert(sent.empty());
  poll_at(999700);
  assert((sent == std::vector<uint8_t>{0xff}));

  // A mouse can finish a successful Reset without a separate FA reply.
  reset_runtime(0);
  poll_at(500000);
  receive(0xaa); receive(0); poll_after_response();
  assert((sent == std::vector<uint8_t>{0xff, 0xf3}));

  // Absent mouse: one bounded TX attempt, followed by a two-second retry gap.
  reset_runtime(0);
  wire_ok = false;
  poll_at(500000);
  assert(sent.size() == 1);
  poll_at(2499999);
  assert(sent.size() == 1);
  poll_at(2500000);
  assert(sent.size() == 2 && !snapshot().connected);
  poll_at(4500000);
  assert(sent.size() == 3);
  poll_at(6500000);
  poll_at(100000000);
  assert(sent.size() == 3); // Quiet after the bounded absent-device budget.
  receive(0x08); receive(1); receive(2);
  mouse_runtime_poll();
  assert(sent.size() == 3); // Arbitrary input cannot continually rearm probes.
  receive(0xaa); receive(0x00);
  wire_ok = true;
  poll_after_response();
  assert(sent.size() == 4 && sent.back() == 0xf3);

  // USB serial can request a basic reconnect without transmitting on Core 0.
  mouse_runtime_reconnect(true);
  assert(sent.size() == 4);
  mouse_runtime_poll();
  assert(sent.size() == 5 && sent.back() == 0xff);
  receive(0xfa); receive(0xaa); receive(0); poll_after_response();
  assert(sent.size() == 6 && sent.back() == 0xf4);
  receive(0xfa); mouse_runtime_poll();
  assert(snapshot().connected);
  receive(0x09); receive(4); receive(0);
  assert(snapshot().buttons == 1 && snapshot().reports == 1 && snapshot().x == 324);

  // Mouse RESEND is bounded to two immediate retries per command.
  reset_runtime(10000000);
  poll_at(10500000);
  receive(0xfe); poll_after_response();
  receive(0xfe); poll_after_response();
  assert(sent.size() == 3);
  receive(0xfe); mouse_runtime_poll();
  assert(sent.size() == 3 && !snapshot().connected);

  // Missing ACK and invalid response frames also recover without spinning.
  reset_runtime(20000000);
  poll_at(20500000);
  poll_at(21000000);
  assert(sent.size() == 1);
  poll_at(23000000);
  assert(sent.size() == 2);
  mouse_runtime_receive(0, false, false);
  mouse_runtime_poll();
  assert(!snapshot().connected);

  // Deadlines continue to work when micros() wraps.
  reset_runtime(0xfff90000u);
  poll_at((uint32_t)(0xfff90000u + 499999u));
  assert(sent.empty());
  poll_at((uint32_t)(0xfff90000u + 500000u));
  assert(sent.size() == 1 && sent.back() == 0xff);

  // Setup failures are recorded for MOUSE_RECONNECT.
  reset_runtime(500000);
  MouseSetupStatus setup;
  mouse_runtime_get_setup_status(setup);
  const uint32_t failures = setup.failures;
  wire_ok = false;
  poll_at(1000000);                       // sends FF; the mouse never clocks
  mouse_runtime_get_setup_status(setup);
  assert(setup.failures == failures + 1 && setup.reason == MOUSE_FAIL_TX);
  assert(setup.reply == (uint8_t)Ps2TxResult::NoDeviceClock);
  assert(setup.command == 0xff && !setup.streaming);
  wire_ok = true;
  poll_at(3000000);                       // retry: FF sent, then FE three times
  for (int i = 0; i < 3; ++i) { receive(0xfe); poll_at(fake_now + 1000); }
  mouse_runtime_get_setup_status(setup);
  assert(setup.failures == failures + 2 && setup.reason == MOUSE_FAIL_REFUSED);
  assert(setup.command == 0xff && setup.reply == 0xfe);
  poll_at(5100000);                       // retry: FF sent, no answer
  poll_at(5100000 + 500000);
  mouse_runtime_get_setup_status(setup);
  assert(setup.failures == failures + 3 && setup.reason == MOUSE_FAIL_NO_REPLY);

  // Keyboard virtual mouse, with no PS/2 mouse answering.
  reset_runtime(1000000);
  mouse_runtime_set_key_motion(MOUSE_KEY_RIGHT);
  MouseState key = snapshot();
  assert(key.connected && key.x == 321 && key.y == 240 && key.reports == 1);
  poll_at(1000000 + 249999);              // held: nothing until the delay
  assert(snapshot().x == 321);
  poll_at(1000000 + 250000);              // then 2 pixels per 10 ms step
  assert(snapshot().x == 323);
  poll_at(1000000 + 255000);              // not before the next step
  assert(snapshot().x == 323);
  poll_at(1000000 + 260000);
  assert(snapshot().x == 325);
  poll_at(1000000 + 350000);              // 100 ms later: 4 pixels per step
  assert(snapshot().x == 329);
  int32_t key_x = snapshot().x;
  for (uint32_t t = 1000000 + 360000; t < 1000000 + 2000000; t += 10000)
  {
    poll_at(t);
    assert(snapshot().x - key_x <= 12);   // never faster than 12 per step
    key_x = snapshot().x;
  }
  assert(key_x == 639);                   // clipped at the screen edge
  mouse_runtime_set_key_motion(MOUSE_KEY_UP | MOUSE_KEY_LEFT);  // diagonal
  key = snapshot();
  assert(key.x == 638 && key.y == 239);   // the newly pressed keys step one pixel
  mouse_runtime_set_key_motion(0);
  poll_at(1000000 + 3000000);
  assert(snapshot().x == 638 && snapshot().y == 239);
  mouse_runtime_set_key_buttons(MOUSE_BUTTON_LEFT);
  assert(snapshot().buttons == MOUSE_BUTTON_LEFT);
  mouse_runtime_set_key_buttons(MOUSE_BUTTON_LEFT | MOUSE_BUTTON_RIGHT);
  assert(snapshot().buttons == 3u);
  mouse_runtime_set_key_buttons(0);
  assert(snapshot().buttons == 0);
  mouse_runtime_key_wheel(-1);
  mouse_runtime_key_wheel(-1);
  assert(snapshot().wheel == -2);
  // The PS/2 mouse failing its resets does not disconnect the virtual one.
  for (uint32_t t = 1000000 + 3000000; t < 1000000 + 12000000; t += 100000) poll_at(t);
  assert(snapshot().connected);
  puts("mouse_runtime_tests: all tests passed");
  return 0;
}
