// demo9_narm_shim.cpp - native implementations of the NARM built-ins that
// demo_3d_engine9 uses, on the firmware's own GPU client.
//
// narm_gpu_submit() mirrors native_gpu_api_impl.h: the same commands, the same
// argument validation and the same NanoGpu calls. It omits only the NARM
// process checks (context, capability, GPU ownership, stop requests), which
// exist only because the caller is a NARM program. Timing, sin/cos and the
// focus/event calls match the firmware services (sinf/cosf, millis/micros).
//
// Keyboard: there is no PS/2 driver in this sketch. Keys come from the USB
// serial monitor instead: w a s d q e f r v and space, uppercase for Shift,
// arrow-key escape sequences, and a lone Esc. A key stays down for 250 ms
// after its last character, so terminal auto-repeat holds it.

#include <Arduino.h>
#include <math.h>
#include "nano_gpu.h"
#include "gpu_display.h"

extern "C" {
#include "narm_gpu.h" // Copy of sdk/narm_gpu.tch made by the build script.

int narm_key_down(unsigned key);
unsigned narm_millis(void);
unsigned narm_micros(void);
int narm_sleep_ms(unsigned milliseconds);
int narm_has_focus(void);
int narm_poll_system_event(void);
float narm_sin(float value);
float narm_cos(float value);

// From the timing build (demo_3d_engine9_timing.tc) and the demo itself.
unsigned t_get(int index);
extern unsigned fpsValue;
}

namespace {
constexpr int32_t kOk = 0, kErrUnknown = -1, kErrArguments = -2, kErrDevice = -5;
constexpr uint32_t kHeldMs = 250;
constexpr uint32_t kReportMs = 2000;

// HID usage values from narm.tch.
constexpr unsigned kKeyA = 0x04, kKeyD = 0x07, kKeyE = 0x08, kKeyF = 0x09,
                   kKeyQ = 0x14, kKeyR = 0x15, kKeyS = 0x16, kKeyV = 0x19,
                   kKeyW = 0x1a, kKeyEscape = 0x29, kKeySpace = 0x2c,
                   kKeyRight = 0x4f, kKeyLeft = 0x50, kKeyDown = 0x51,
                   kKeyUp = 0x52, kKeyLeftShift = 0xe1;
uint32_t key_until[256];
int escape_state = 0; // 0 idle, 1 after Esc, 2 after Esc [
uint32_t escape_ms = 0;
uint32_t last_report_ms = 0;

bool in_heap(uint32_t address, uint32_t bytes, uint32_t base) {
  constexpr uint32_t memory_bytes = 0x800000u;
  return bytes != 0u && address >= base && address < memory_bytes &&
         bytes <= memory_bytes - address;
}

void press(unsigned key, bool shift = false) {
  const uint32_t until = millis() + kHeldMs;
  key_until[key & 255u] = until;
  if (shift) key_until[kKeyLeftShift] = until;
}

unsigned letter_key(char c) {
  switch (c) {
    case 'w': return kKeyW; case 'a': return kKeyA; case 's': return kKeyS;
    case 'd': return kKeyD; case 'q': return kKeyQ; case 'e': return kKeyE;
    case 'f': return kKeyF; case 'r': return kKeyR; case 'v': return kKeyV;
  }
  return 0;
}

void poll_serial_keys() {
  if (escape_state == 1 && (uint32_t)(millis() - escape_ms) > 30u) {
    press(kKeyEscape); // No '[' followed: a lone Esc.
    escape_state = 0;
  }
  unsigned budget = 32;
  while (budget-- && Serial.available()) {
    const char c = (char)Serial.read();
    if (escape_state == 1) {
      escape_state = c == '[' ? 2 : 0;
      if (!escape_state) press(kKeyEscape);
      else continue;
    }
    if (escape_state == 2) {
      escape_state = 0;
      if (c == 'A') press(kKeyUp);
      else if (c == 'B') press(kKeyDown);
      else if (c == 'C') press(kKeyRight);
      else if (c == 'D') press(kKeyLeft);
      continue;
    }
    if (c == 27) { escape_state = 1; escape_ms = millis(); continue; }
    if (c == ' ') { press(kKeySpace); continue; }
    const char lower = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    const unsigned key = letter_key(lower);
    if (key) press(key, lower != c);
  }
}

void report_stats() {
  const uint32_t now = millis();
  if ((uint32_t)(now - last_report_ms) < kReportMs) return;
  last_report_ms = now;
  // Same values the timing build draws on screen: 32-frame averages, times in
  // tenths of a millisecond.
  Serial.printf("NATIVE fps=%u UPD=%u CPU=%u BUS=%u GPU=%u VBL=%u (0.1 ms) "
                "REC=%u REF=%u PAS=%u\n",
                fpsValue, t_get(0), t_get(1), t_get(2), t_get(3), t_get(4),
                t_get(5), t_get(6), t_get(7));
}

int32_t frame_result(NanoGpu::FrameResult frame) {
  if (frame == NanoGpu::FrameDeviceError) return kErrDevice;
  if (frame == NanoGpu::FrameArguments) return kErrArguments;
  return frame;
}
} // namespace

extern "C" int narm_key_down(unsigned key) {
  if (key > 255u) return 0;
  return (int32_t)(key_until[key] - millis()) > 0 ? 1 : 0;
}

extern "C" unsigned narm_millis(void) { return millis(); }
extern "C" unsigned narm_micros(void) { return micros(); }
extern "C" int narm_sleep_ms(unsigned milliseconds) { delay(milliseconds); return 0; }
extern "C" int narm_has_focus(void) { return 1; }
extern "C" float narm_sin(float value) { return sinf(value); }
extern "C" float narm_cos(float value) { return cosf(value); }

// Called once per frame by the demo loop: service serial keys and statistics.
extern "C" int narm_poll_system_event(void) {
  poll_serial_keys();
  report_stats();
  return 0; // NARM_EVENT_NONE: the sketch never loses focus or closes.
}

extern "C" int narm_gpu_frame_ready(void) {
  NanoGpu &gpu = gpu_display_client();
  return frame_result(gpu.frame_ready());
}

extern "C" int narm_gpu_try_present(unsigned target, unsigned token) {
  if (target > 1u) return kErrArguments;
  NanoGpu &gpu = gpu_display_client();
  return frame_result(gpu.try_present(target, token));
}

extern "C" int narm_gpu_submit(unsigned command, const unsigned *args, unsigned arg_words) {
  NanoGpu &gpu = gpu_display_client();
  if (!gpu.ready()) return kErrDevice;
  if (command == NARM_GPU_PRESENT_END) {
    if (arg_words != 0u) return kErrArguments;
    return gpu.present_finish() ? kOk : kErrDevice;
  }
  // An overlapped present lets uploads and pass submits through; any other
  // command first reads its reply (blocking until the swap).
  if (gpu.present_overlapped()) {
    if (command != NARM_GPU_WRITE_HEAP && command != NARM_GPU_WRITE_HEAP_DURING_PASS &&
        command != NARM_GPU_SUBMIT_PASS && !gpu.present_finish())
      return kErrDevice;
  } else if (gpu.present_pending()) {
    // An async present owns the reply stream until its completion is consumed.
    const auto frame = gpu.frame_ready();
    if (frame == NanoGpu::FrameDeviceError) return kErrDevice;
    if (frame != NanoGpu::FrameReady) return -4; // NARM_SERVICE_ERR_BUSY
  }
  const auto result = [&gpu](bool success) -> int32_t {
    if (success) return kOk;
    return gpu.ready() ? kErrArguments : kErrDevice;
  };

  switch (command) {
    case NARM_GPU_WRITE_HEAP:
    case NARM_GPU_WRITE_HEAP_DURING_PASS:
      if (arg_words != 3u || args[2] > 956u || !in_heap(args[0], args[2], NanoGpu::kUserHeap))
        return kErrArguments;
      return result(gpu.write_heap(args[0], reinterpret_cast<const uint8_t *>((uintptr_t)args[1]),
                                   args[2], command == NARM_GPU_WRITE_HEAP_DURING_PASS));
    case NARM_GPU_SUBMIT_PASS:
      if (arg_words != 1u || (args[0] & 3u) != 0u || !in_heap(args[0], 32u, NanoGpu::kUserHeap))
        return kErrArguments;
      return result(gpu.submit_pass(args[0]));
    case NARM_GPU_COPY_RECT: {
      if (arg_words != 14u || args[2] != gpu.back_target()) return kErrArguments;
      uint32_t words[14];
      for (unsigned i = 0; i < 14; ++i) words[i] = args[i];
      return result(gpu.copy_rect(words));
    }
    case NARM_GPU_FENCE:
      if (arg_words != 1u) return kErrArguments;
      return result(gpu.fence(args[0]));
    case NARM_GPU_PRESENT:
      if (arg_words != 2u || args[0] != gpu.back_target()) return kErrArguments;
      return result(gpu.present(args[0], args[1]));
    case NARM_GPU_PRESENT_BEGIN:
      if (arg_words != 2u || args[0] != gpu.back_target()) return kErrArguments;
      return result(gpu.present_begin(args[0], args[1]));
    case NARM_GPU_READ_MEMORY:
      if (arg_words != 3u || args[1] > 512u || !in_heap(args[0], args[1], 0u))
        return kErrArguments;
      return result(gpu.read_memory(args[0], args[1],
                                    reinterpret_cast<uint8_t *>((uintptr_t)args[2])));
    case NARM_GPU_BACK_TARGET:
      if (arg_words != 0u) return kErrArguments;
      return (int32_t)gpu.back_target();
    default:
      return kErrUnknown;
  }
}
