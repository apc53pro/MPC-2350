#ifndef MOUSE_RUNTIME_H
#define MOUSE_RUNTIME_H

#include <stdint.h>
#include "native_abi.h"
#include "mouse_trace.h"

enum MouseButton : uint32_t
{
  MOUSE_BUTTON_LEFT = 1u << 0,
  MOUSE_BUTTON_RIGHT = 1u << 1,
  MOUSE_BUTTON_MIDDLE = 1u << 2,
  MOUSE_BUTTON_BACK = 1u << 3,
  MOUSE_BUTTON_FORWARD = 1u << 4
};

struct MouseState
{
  int32_t x;
  int32_t y;
  uint32_t buttons;
  int32_t wheel;
  uint32_t reports;
  bool connected;
};

// Initialize and service on Core 1. Polling only handles initialization and
// retry commands; streaming reports update coordinates in the receive IRQ.
void mouse_runtime_init();
void mouse_runtime_poll();
void mouse_runtime_receive(uint8_t byte, bool valid, bool after_idle);

// Queue a reconnect from either core. The Core 1 poll owns PS/2 commands.
// Basic mode skips optional wheel negotiation.
void mouse_runtime_reconnect(bool basic = false);

// Keyboard pointer, a virtual mouse driven by keys held with the Windows key.
// Called by the keyboard decoder on Core 1; every change is published exactly
// as a mouse report would be (position, buttons, wheel, events, relative
// motion). Once used, the pointer counts as connected even without a PS/2
// mouse.
// set_key_motion: the arrows held, as MOUSE_KEY_* bits (0 when none). The
// pointer moves one pixel at once, then faster while they are held.
enum MouseKeyDirection : uint8_t
{
  MOUSE_KEY_UP = 1u << 0,
  MOUSE_KEY_DOWN = 1u << 1,
  MOUSE_KEY_LEFT = 1u << 2,
  MOUSE_KEY_RIGHT = 1u << 3
};
void mouse_runtime_set_key_motion(uint8_t directions);
// The mouse buttons (MouseButton bits) the keys hold down.
void mouse_runtime_set_key_buttons(uint32_t buttons);
// One wheel step: -1 up (away from you), +1 down, as the wheel reports.
void mouse_runtime_key_wheel(int32_t steps);

// Why the last PS/2 mouse setup attempt stopped, for MOUSE_RECONNECT.
enum MouseFailReason : uint8_t
{
  MOUSE_FAIL_NONE = 0,
  MOUSE_FAIL_TX,          // host transfer failed before the protocol reply
  MOUSE_FAIL_NO_REPLY,    // byte sent, no answer in time
  MOUSE_FAIL_REFUSED,     // answered FE three times, FC or FD (reply byte)
  MOUSE_FAIL_BAD_FRAME,   // a reply had a framing or parity error
  MOUSE_FAIL_UNEXPECTED   // a reply that does not fit the step (reply byte)
};
struct MouseSetupStatus
{
  uint32_t reconnect_count; // Core 1 has reset the previous streaming state.
  uint32_t failures;      // counts every failed attempt
  uint8_t reason;         // MouseFailReason of the last failure
  uint8_t command;        // byte being sent at that failure
  uint8_t reply;          // Ps2TxResult for TX, reply byte for REFUSED and UNEXPECTED
  bool streaming;         // the PS/2 mouse finished setup and sends reports
  uint8_t device_id;      // 0 plain, 3 or 4 wheel
};
void mouse_runtime_get_setup_status(MouseSetupStatus &status);

// Coherent snapshot for the cursor renderer or other Core 0 consumers.
// Coordinates are physical 640x480 screen pixels; the cursor hotspot is (0,0).
void mouse_runtime_get_state(MouseState &state);
// Bounded, read-only snapshot for USB diagnostics; false means the trace was
// being written during all three attempts. Does not acquire the input lock.
bool mouse_runtime_get_trace(MouseTraceSnapshot &trace);

// Focus-owned NARM input. These operations take a bounded cross-core lock;
// no process pointers or callbacks are retained by the receive handler.
void mouse_input_set_focus(uint32_t pid);
void mouse_input_release(uint32_t pid);
void mouse_input_get_state(uint32_t pid, NativeMouseStateV1 &state);
bool mouse_input_poll_event(uint32_t pid, NativeMouseEventV1 &event);
void mouse_input_read_motion(uint32_t pid, NativeMouseMotionV1 &motion);
bool mouse_input_set_cursor_visible(uint32_t pid, bool visible);
bool mouse_input_set_relative_mode(uint32_t pid, bool enabled);
uint32_t mouse_input_dropped_events(uint32_t pid);

#endif
