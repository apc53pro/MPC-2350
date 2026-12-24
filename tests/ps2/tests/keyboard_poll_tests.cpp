// Production keyboard parser + queue, with hardware/Arduino boundaries stubbed.
#define GLOBALS_H
#define NATIVE_RUNTIME_H
#define __not_in_flash_func(name) name
#include "ps2_keyboard_driver.h"
#include "keyboard_runtime.h"
#include <cassert>
#include <cctype>
#include <cstdint>
#include <iostream>

static uint32_t now_us, arduino_irq_calls, transport_polls, mouse_polls;
static unsigned shortcut_calls;
static bool replenish_shortcuts;
bool isAlpha(char c) { return std::isalpha((unsigned char)c) != 0; }
void noInterrupts() { ++arduino_irq_calls; }
void interrupts() { ++arduino_irq_calls; }
uint32_t time_us_32() { return now_us; }
void ps2_pio_poll() { ++transport_polls; }
void mouse_runtime_poll() { ++mouse_polls; }
void screenshot_request() {}
static uint8_t key_motion;
static uint32_t key_buttons;
static int32_t key_wheel;
void mouse_runtime_set_key_motion(uint8_t directions) { key_motion = directions; }
void mouse_runtime_set_key_buttons(uint32_t buttons) { key_buttons = buttons; }
void mouse_runtime_key_wheel(int32_t steps) { key_wheel += steps; }
bool native_request_focus_next()
{
  ++shortcut_calls;
  if(replenish_shortcuts)
  {
    // A producer that replenishes input during every decoded shortcut must
    // not trap the foreground in a never-empty receive queue.
    ps2_keyboard_receive_byte(0xf0, true);
    ps2_keyboard_receive_byte(0x06, true);
    ps2_keyboard_receive_byte(0x06, true);
  }
  return true;
}
bool native_request_toggle_mode() { ++shortcut_calls; return true; }
bool native_request_stop() { ++shortcut_calls; return true; }
bool native_request_volume_step(int) { ++shortcut_calls; return true; }

#include "ps2_keyboard_driver.cpp"

static Ps2KeyboardDiagnostics diagnostics()
{ Ps2KeyboardDiagnostics result = {}; ps2_keyboard_get_diagnostics(result); return result; }
static void fresh()
{
  keyboard_runtime_reset();
  ps2_reset_make_break_state(true);
  ps2_rx_head = ps2_rx_tail = ps2_resync_requested = 0;
  ps2_received_bytes = ps2_clock_edges = ps2_invalid_frames = 0;
  ps2_queue_overflows = ps2_poll_count = ps2_parsed_bytes = ps2_recoveries = 0;
  ps2_poll_stage = PS2_POLL_IDLE;
  now_us = arduino_irq_calls = transport_polls = mouse_polls = 0;
  shortcut_calls = 0; replenish_shortcuts = false;
  key_motion = 0; key_buttons = 0; key_wheel = 0;
}
static void receive(uint8_t byte)
{ now_us += 700; ps2_keyboard_receive_byte(byte, true); }
static void poll()
{
  ps2_keyboard_poll();
  assert(arduino_irq_calls == 0);
  assert(diagnostics().poll_stage == PS2_POLL_IDLE);
}

static void idle_then_typing()
{
  fresh();
  now_us = 0xffff0000u;
  for(unsigned i = 0; i < 20000000u; ++i) { now_us += 1000u; ps2_keyboard_poll(); }
  assert(diagnostics().polls == 20000000u && diagnostics().parsed_bytes == 0);
  assert(transport_polls == 20000000u && mouse_polls == 20000000u);
  assert(arduino_irq_calls == 0);
  receive(0x12); receive(0x1c); receive(0xf0); receive(0x1c); receive(0xf0); receive(0x12);
  poll();
  KeyboardEvent event;
  bool capital = false, release = false;
  while(keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event))
  {
    if(event.key == KEYBOARD_KEY_A && event.action == KEYBOARD_ACTION_PRESS)
      capital = event.character == 'A' && (event.modifiers & KEYBOARD_MOD_SHIFT);
    if(event.key == KEYBOARD_KEY_A && event.action == KEYBOARD_ACTION_RELEASE) release = true;
  }
  assert(capital && release && !keyboard_key_down(KEYBOARD_KEY_LEFT_SHIFT));
  receive(0xe0); receive(0x75); receive(0xe0); receive(0xf0); receive(0x75);
  poll();
  assert(keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event) && event.key == KEYBOARD_KEY_UP);
  assert(keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event) && event.action == KEYBOARD_ACTION_RELEASE);
}

static void full_queue_and_recovery()
{
  fresh();
  // Reproduce the reported RX=153, OVERRUN=122, QUEUED=31 snapshot.
  for(unsigned i = 0; i < 153; ++i) receive(0x1c);
  auto before = diagnostics();
  assert(before.received_bytes == 153 && before.queue_overflows == 122 && before.queue_pending == 31);
  poll();
  assert(diagnostics().recoveries == 1 && diagnostics().queue_pending == 0);
  receive(0x1c); poll();
  KeyboardEvent event;
  assert(keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event) && event.character == 'a');
  assert(keyboard_key_down(KEYBOARD_KEY_A));
  ps2_keyboard_receive_byte(0, false); poll();
  assert(!keyboard_key_down(KEYBOARD_KEY_A) && diagnostics().recoveries == 2);
  receive(0xe0); poll(); // Aborted prefix must not affect the next normal key.
  ps2_keyboard_receive_byte(0, false); poll();
  receive(0x1c); poll();
  assert(keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event) && event.character == 'a');
}

static void bounded_replenished_queue()
{
  fresh();
  replenish_shortcuts = true;
  receive(0x11); receive(0x06); poll();
  assert(diagnostics().parsed_bytes == 31 && diagnostics().queue_pending > 0);
  assert(shortcut_calls > 1 && diagnostics().queue_overflows == 0);
  replenish_shortcuts = false;
  poll();
  assert(diagnostics().queue_pending == 0);
  receive(0xf0); receive(0x11); poll();
  assert(!keyboard_key_down(KEYBOARD_KEY_LEFT_ALT));
  keyboard_set_focus(KEYBOARD_FOCUS_NARM);
  receive(0x1c); poll();
  KeyboardEvent event;
  assert(!keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event));
  assert(keyboard_poll_event(KEYBOARD_FOCUS_NARM, event) && event.character == 'a');
}

static void extended_key(uint8_t code, bool release)
{
  receive(0xe0);
  if (release) receive(0xf0);
  receive(code);
  poll();
}
static bool program_saw(uint16_t key)
{
  KeyboardEvent event;
  bool seen = false;
  while (keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event)) seen = seen || event.key == key;
  return seen;
}

static void virtual_mouse()
{
  fresh();
  // Windows + Up and Right: diagonal motion; the arrows never reach programs.
  extended_key(0x1f, false);
  assert(program_saw(KEYBOARD_KEY_LEFT_GUI));
  extended_key(0x75, false); extended_key(0x74, false);
  assert(key_motion == (MOUSE_KEY_UP | MOUSE_KEY_RIGHT));
  extended_key(0x75, false);  // key repeat
  assert(!program_saw(KEYBOARD_KEY_UP) && !program_saw(KEYBOARD_KEY_RIGHT));
  assert(!keyboard_key_down(KEYBOARD_KEY_UP));
  extended_key(0x75, true);
  assert(key_motion == MOUSE_KEY_RIGHT && !program_saw(KEYBOARD_KEY_UP));
  // Releasing Windows stops the motion; Right stays owned until released.
  extended_key(0x1f, true);
  assert(key_motion == 0);
  extended_key(0x74, true);
  assert(!program_saw(KEYBOARD_KEY_RIGHT));

  // Delete and Page Down hold the buttons; Home and End scroll per press and repeat.
  extended_key(0x27, false);  // right Windows key
  extended_key(0x71, false);
  assert(key_buttons == MOUSE_BUTTON_LEFT);
  extended_key(0x7a, false);
  assert(key_buttons == (MOUSE_BUTTON_LEFT | MOUSE_BUTTON_RIGHT));
  extended_key(0x71, true); extended_key(0x7a, true);
  assert(key_buttons == 0);
  extended_key(0x6c, false); extended_key(0x6c, false); extended_key(0x6c, true);
  assert(key_wheel == -2);
  extended_key(0x69, false); extended_key(0x69, true);
  assert(key_wheel == -1);
  assert(!program_saw(KEYBOARD_KEY_DELETE) && !program_saw(KEYBOARD_KEY_HOME));
  // A button held when Windows is released lets go, and comes back with Windows.
  extended_key(0x71, false);
  extended_key(0x27, true);
  assert(key_buttons == 0);
  extended_key(0x27, false);
  assert(key_buttons == MOUSE_BUTTON_LEFT);
  extended_key(0x71, true); extended_key(0x27, true);

  // Without Windows the keys are ordinary keys.
  extended_key(0x71, false); extended_key(0x71, true);
  assert(key_buttons == 0 && program_saw(KEYBOARD_KEY_DELETE));
  // An arrow already held for a program stays the program's.
  extended_key(0x72, false);
  extended_key(0x1f, false);
  extended_key(0x72, false);
  assert(key_motion == 0);
  extended_key(0x72, true);
  KeyboardEvent event;
  bool released = false;
  while (keyboard_poll_event(KEYBOARD_FOCUS_TERMINAL, event))
    released = released || (event.key == KEYBOARD_KEY_DOWN && event.action == KEYBOARD_ACTION_RELEASE);
  assert(released && !keyboard_key_down(KEYBOARD_KEY_DOWN));
  // A lost byte (resync) releases everything.
  extended_key(0x6b, false); extended_key(0x71, false);
  assert(key_motion == MOUSE_KEY_LEFT && key_buttons == MOUSE_BUTTON_LEFT);
  ps2_keyboard_receive_byte(0, false); poll();
  assert(key_motion == 0 && key_buttons == 0);
}

int main()
{
  idle_then_typing(); full_queue_and_recovery(); bounded_replenished_queue(); virtual_mouse();
  std::cout << "Keyboard poll tests passed: 20 million idle polls, make/break/modifiers, extended keys, observed full queue/recovery, bounded live refill, focus; zero Arduino IRQ-wrapper calls.\n";
}
