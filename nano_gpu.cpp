#include "nano_gpu.h"
#include "sram_hot.h"
#include <string.h>

namespace {
constexpr uint32_t kHeap = 0x258000u;
constexpr uint32_t kMemory = 0x800000u;
constexpr uint32_t kPointer = kHeap + 65536u;
constexpr unsigned kPointerWidth = 6, kPointerHeight = 9;
// Overlay banner texture: 38 glyphs of 16x16 RGB565, white text on black, in
// the firmware-reserved heap below kUserHeap (programs cannot write it).
constexpr uint32_t kOverlay = kHeap + 0x11000u;
constexpr unsigned kOverlayWidth = NanoGpu::kOverlayColumns * 16u, kOverlayHeight = 16;
constexpr unsigned kOverlayPitch = kOverlayWidth * 2u;
constexpr unsigned kOverlayX = 16, kOverlayY = 8;
static_assert(kOverlay + kOverlayPitch * kOverlayHeight <= NanoGpu::kUserHeap,
              "The overlay banner must stay in the firmware VRAM heap");
static_assert(kOverlayX + kOverlayWidth <= 640, "The overlay banner must fit on screen");
constexpr char kArrow[kPointerHeight][kPointerWidth + 1] = {
  "#", "##", "#+#", "#++#", "#+++#", "#++++#", "#++###", "#####", "##",
};
void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void put32(uint8_t *p, uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (i * 8));
}
uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
}

bool NanoGpu::fail(const char *message) {
  work_ = Idle; output_ = nullptr;
  online_ = false; error_ = message; return false;
}

SRAM_HOT(gpu_read_bytes) bool NanoGpu::read_bytes(uint8_t *out, uint32_t count) {
  for (uint32_t i = 0; i < count; ++i)
    if (!bus_.read(bus_.user, out + i)) return fail("read timeout");
  return true;
}

SRAM_HOT(gpu_send) bool NanoGpu::send(uint16_t opcode, const uint8_t *payload,
                   uint32_t count, uint32_t &sequence) {
  if (count > 1024 || sequence_ == UINT32_MAX) return fail("packet limit");
  uint8_t header[16] = {};
  sequence = sequence_++;
  put32(header, 0x5550474eu);
  header[4] = kProtocolMajor; header[5] = kProtocolMinor;
  put16(header + 6, opcode); put32(header + 8, count);
  put32(header + 12, sequence);
  if (bus_.write_block) {
    if (!bus_.write_block(bus_.user, header, sizeof(header)) ||
        (count && !bus_.write_block(bus_.user, payload, count)))
      return fail("write timeout");
    return true;
  }
  for (uint8_t byte : header)
    if (!bus_.write(bus_.user, byte)) return fail("write timeout");
  for (uint32_t i = 0; i < count; ++i)
    if (!bus_.write(bus_.user, payload[i])) return fail("write timeout");
  return true;
}

void NanoGpu::expect(Work work, uint16_t opcode, uint32_t sequence, uint32_t token) {
  work_ = work;
  awaited_opcode_ = opcode;
  awaited_sequence_ = sequence;
  token_ = token;
  started_ms_ = bus_.now_ms(bus_.user);
}

bool NanoGpu::drive() {
  if (cooperative_) return true;
  while (busy()) poll();
  return online_;
}

// One status snapshot or one reply per pass. A timeout is measured from the
// original command, never restarted by an idle poll.
void NanoGpu::poll() {
  if (!busy()) return;
  if (work_ == Boot || work_ == Abort || work_ == Font) { poll_startup(); return; }
  if (work_ == Glyphs) { poll_glyphs(); return; }

  uint8_t flags;
  if (!bus_.read_register(bus_.user, 1, &flags)) { fail("status read timeout"); return; }
  const uint32_t waited = bus_.now_ms(bus_.user) - started_ms_;
  if (!(flags & 0x10)) {
    if (flags & 0x88) fail("GPU fault while awaiting reply");
    else if (waited > kReplyDeadlineMs) fail("reply wait timeout");
    return;
  }
  last_wait_ms_ = waited;
  if (waited > max_wait_ms_) max_wait_ms_ = waited;
  const Work done = work_;
  const uint32_t bytes = done == Read ? 8 + read_length_ :
                         done == Caps || done == Query ? 64u : 0u;
  if (!consume_reply(awaited_opcode_, awaited_sequence_, token_, readback_, bytes)) return;
  work_ = Idle;
  switch (done) {
    case Caps: {
      const uint8_t *caps = readback_;
      if (caps[0] != kProtocolMajor || caps[1] != kProtocolMinor ||
          caps[2] != 8 || caps[3] != 32 ||
          get32(caps + 4) != kMemory || get32(caps + 8) != kHeap ||
          get32(caps + 12) != 1024 || get32(caps + 16) != 100 ||
          get32(caps + 52) != 640 || get32(caps + 56) != 480) {
        fail("unsupported GPU capabilities");
        return;
      }
      work_ = Font;
      row_index_ = 0;
      break;
    }
    case FontFence:
      font_ready_ = true;
      fps_sample_ms_ = bus_.now_ms(bus_.user);
      online_ = true;
      error_ = "none";
      break;
    case Query:
      memcpy(output_, readback_, 64);
      output_ = nullptr;
      break;
    case Read:
      if (get32(readback_) != read_address_ || get32(readback_ + 4) != read_length_) {
        fail("invalid readback range");
        return;
      }
      memcpy(output_, readback_ + 8, read_length_);
      output_ = nullptr;
      break;
    case TerminalFence:
      send_swap(back_target(), sequence_, badge_only_);
      break;
    case Swap:
      front_ ^= 1u;
      restore_terminal_back_ = false;
      ++presents_;
      if (badge_only_) ++badge_only_presents_;
      frames_per_second();
      break;
    default: break;
  }
}


SRAM_HOT(gpu_consume_reply) bool NanoGpu::consume_reply(uint16_t opcode, uint32_t sequence, uint32_t token,
                            uint8_t *extra, uint32_t count) {
  uint8_t header[16], common[12];
  if (!read_bytes(header, sizeof(header))) return false;
  if (get32(header) != 0x5550474eu || header[4] != kProtocolMajor ||
      header[5] != kProtocolMinor ||
      (uint16_t)(header[6] | ((uint16_t)header[7] << 8)) != (opcode | 0x8000u) ||
      get32(header + 8) != 12 + count || get32(header + 12) != sequence)
    return fail("invalid reply header");
  if (!read_bytes(common, sizeof(common))) return false;
  const uint32_t epoch = get32(common);
  if (!epoch || epoch != epoch_ || get32(common + 4) != 0 ||
      get32(common + 8) != token) return fail("GPU epoch/status/token mismatch");
  return read_bytes(extra, count);
}

SRAM_HOT(gpu_upload) bool NanoGpu::upload(uint32_t address, const uint8_t *data, uint32_t count,
                                          bool during_pass) {
  if (address < kHeap || (uint64_t)address + count > kMemory)
    return fail("heap range");
  while (count) {
    const uint32_t chunk = count > 956 ? 956 : count;
    uint8_t *payload = packet_;
    put32(payload, address); put32(payload + 4, chunk | (during_pass ? 0x80000000u : 0u));
    // Each word is loaded and stored whole, then the output advances by the
    // bytes its code keeps. A store never passes the packet's end: the word
    // starts where its longest encoding would still fit.
    static_assert(8 + 60 + 956 <= sizeof(packet_), "A full chunk must fit in the packet");
    const uint8_t *from = data;
    uint8_t *to = payload + 8;
    for (uint32_t left = chunk; left;) {
      uint8_t *const descriptor = to++;
      uint32_t codes = 0;
      for (unsigned shift = 0; shift < 8 && left; shift += 2) {
        uint32_t word = 0;
        if (left >= 4) { memcpy(&word, from, 4); from += 4; left -= 4; }
        else for (unsigned b = 0; left; ++b, --left) word |= (uint32_t)*from++ << (8 * b);
        if (!word) continue;
        memcpy(to, &word, 4);
        // A signed byte, a signed halfword or the whole word.
        if (word + 0x80u < 0x100u) { codes |= 1u << shift; to += 1; }
        else if (word + 0x8000u < 0x10000u) { codes |= 2u << shift; to += 2; }
        else { codes |= 3u << shift; to += 4; }
      }
      *descriptor = (uint8_t)codes;
    }
    const uint32_t size = (uint32_t)(to - payload);
    uint32_t sequence;
    if (!send(3, payload, size, sequence)) return false;
    address += chunk; data += chunk; count -= chunk;
  }
  return true;
}

bool NanoGpu::begin(NanoGpuTransport transport, const uint16_t font[128][16]) {
  if (busy()) return false;
  bus_ = transport; online_ = false; known_[0] = known_[1] = false;
  font_ready_ = false;
  restore_terminal_back_ = false;
  pending_present_ = {};
  handoff_pending_ = false;
  app_frame_open_ = false;
  idle_flipped_ = false;
  pointer_uploaded_ = false;
  overlay_uploaded_ = false;
  font_ = font;
  sequence_ = 1; epoch_ = 0; front_ = 0; presents_ = 0;
  fps_sample_count_ = badge_only_presents_ = fps_ = 0;
  error_ = "not ready";
  if (!bus_.write || !bus_.read || !bus_.read_register || !bus_.now_ms || !font)
    return fail("missing transport/font");
  memset(boot_status_, 0, sizeof(boot_status_));

  // These immutable sideband bytes do not depend on SDRAM initialization.
  // Check the bus fingerprint before interpreting any startup/fault status.
  const uint8_t prefix[4] = {kProtocolMajor, kProtocolMinor, 8, 32};
  for (unsigned i = 0; i < 4; ++i) {
    uint8_t byte;
    if (!bus_.read_register(bus_.user, (uint8_t)(64 + i), &byte))
      return fail("capability read timeout");
    if (byte != prefix[i]) return fail("invalid capability readback");
  }
  work_ = Boot;
  row_index_ = 0;
  started_ms_ = bus_.now_ms(bus_.user);
  return drive();
}

bool NanoGpu::resume_after_abort() {
  if (!font_ready_ || busy()) return false;
  online_ = false;
  work_ = Abort;
  started_ms_ = bus_.now_ms(bus_.user);
  return drive();
}

void NanoGpu::poll_startup() {
  if (work_ == Font) {
    // Upload the immutable font just once per reset, at most four rows per poll.
    const uint32_t start = bus_.now_ms(bus_.user);
    for (unsigned n = 0; n < 4 && row_index_ < 128; ++n) {
      const unsigned y = row_index_;
      for (unsigned x = 0; x < 256; ++x) {
        const uint16_t bits = font_[(y / 16) * 16 + x / 16][y % 16];
        put16(row_ + 2 * x, (bits & (0x8000u >> (x % 16))) ? 0 : 0xffffu);
      }
      if (!upload(kHeap + y * 512, row_, sizeof(row_))) return;
      ++row_index_;
      if (bus_.now_ms(bus_.user) - start >= 2u) break;
    }
    if (row_index_ == 128) send_fence(sequence_, FontFence);
    return;
  }

  uint8_t *status = work_ == Boot ? boot_status_ : readback_;
  for (unsigned i = 1; i < 64; ++i) {
    if (!bus_.read_register(bus_.user, (uint8_t)i, status + i)) {
      fail(work_ == Boot ? "status read timeout" : "GPU abort status timeout");
      return;
    }
  }
  const uint32_t elapsed = bus_.now_ms(bus_.user) - started_ms_;
  const uint32_t epoch = get32(status + 2);
  if (work_ == Abort) {
    if (!epoch || epoch == epoch_ || (status[1] & 0x99u) != 1u ||
        get32(status + 32) || status[56] || status[14] > 1) {
      if (elapsed >= kReplyDeadlineMs) fail("GPU abort recovery timeout");
      return;
    }
    sequence_ = 1;
    epoch_ = epoch;
    front_ = status[14];
    restore_terminal_back_ = (status[15] & (1u << back_target())) == 0;
    known_[0] = known_[1] = false;
    pointer_uploaded_ = overlay_uploaded_ = false;
    awaited_opcode_ = awaited_sequence_ = 0;
    pending_present_ = {};
    handoff_pending_ = app_frame_open_ = idle_flipped_ = false;
    online_ = true;
    error_ = "none";
    work_ = Idle;
    return;
  }
  bool all_ones = true;
  for (unsigned i = 1; i < 64; ++i) all_ones &= status[i] == 0xff;
  if (all_ones) { fail("all-ones startup readback"); return; }
  if ((status[1] & 0x88) || get32(status + 32) || status[56]) {
    fail("GPU startup fault");
    return;
  }
  if (!(status[1] & 1)) {
    if (++row_index_ >= 2048 || elapsed >= kReplyDeadlineMs) fail("GPU initialization timeout");
    return;
  }
  epoch_ = epoch;
  front_ = status[14];
  if (!epoch_ || front_ > 1) { fail("invalid boot state"); return; }
  uint32_t sequence;
  if (send(1, nullptr, 0, sequence)) expect(Caps, 1, sequence, 0);
}


bool NanoGpu::copy(uint32_t target, uint32_t source_x, uint32_t source_y,
                   uint32_t x, uint32_t y, uint32_t width, uint32_t height, bool font) {
  const uint32_t words[14] = {
    font ? 1u : 0u, font ? 0u : front_, target, source_x, source_y, x, y, width, height,
    font ? kHeap : 0u, font ? 256u : 0u, font ? 128u : 0u, font ? 512u : 0u, 0u,
  };
  return send_copy(words);
}

// The GPU does not clip COPY_RECT: a nonempty copy outside its source or the
// 640x480 destination is a fault. Clip here, keeping the source/destination
// pixel correspondence; a copy with nothing left is not sent.
SRAM_HOT(gpu_send_copy) bool NanoGpu::send_copy(const uint32_t in[14]) {
  uint32_t words[14];
  memcpy(words, in, sizeof(words));
  const int64_t source_width = words[0] ? (int64_t)words[10] : 640;
  const int64_t source_height = words[0] ? (int64_t)words[11] : 480;
  const int64_t sx = (int32_t)words[3], sy = (int32_t)words[4];
  const int64_t dx = (int32_t)words[5], dy = (int32_t)words[6];
  int64_t x0 = 0, y0 = 0;
  int64_t x1 = (int32_t)words[7], y1 = (int32_t)words[8];
  if (-sx > x0) x0 = -sx;
  if (-dx > x0) x0 = -dx;
  if (-sy > y0) y0 = -sy;
  if (-dy > y0) y0 = -dy;
  if (source_width - sx < x1) x1 = source_width - sx;
  if (640 - dx < x1) x1 = 640 - dx;
  if (source_height - sy < y1) y1 = source_height - sy;
  if (480 - dy < y1) y1 = 480 - dy;
  if (x0 >= x1 || y0 >= y1) return true;
  words[3] = (uint32_t)(sx + x0); words[4] = (uint32_t)(sy + y0);
  words[5] = (uint32_t)(dx + x0); words[6] = (uint32_t)(dy + y0);
  words[7] = (uint32_t)(x1 - x0); words[8] = (uint32_t)(y1 - y0);
  uint8_t payload[56];
  for (unsigned i = 0; i < 14; ++i) put32(payload + i * 4, words[i]);
  uint32_t sequence;
  return send(5, payload, sizeof(payload), sequence);
}

bool NanoGpu::send_fence(uint32_t token, Work work) {
  uint8_t payload[4]; uint32_t sequence;
  put32(payload, token);
  if (!send(6, payload, sizeof(payload), sequence)) return false;
  expect(work, 6, sequence, token);
  return true;
}

bool NanoGpu::wait_fence(uint32_t token) {
  return !busy() && send_fence(token, Fence) && drive();
}


bool NanoGpu::query(uint16_t opcode, uint8_t *out) {
  if (!online_ || !out) return false;
  uint32_t sequence;
  if (busy() || !send(opcode, nullptr, 0, sequence)) return false;
  output_ = out;
  expect(Query, opcode, sequence, 0);
  return drive();
}

bool NanoGpu::get_caps(uint8_t *out) { return query(1, out); }
bool NanoGpu::get_status(uint8_t *out) { return query(2, out); }

SRAM_HOT(gpu_write_heap) bool NanoGpu::write_heap(uint32_t address, const uint8_t *data, uint32_t count,
                                             bool during_pass) {
  if (!online_ || !data || !count || address < kUserHeap ||
      (uint64_t)address + count > kMemory) return false;
  return upload(address, data, count, during_pass);
}

SRAM_HOT(gpu_submit_pass) bool NanoGpu::submit_pass(uint32_t address) {
  if (!online_ || (address & 3u) || address < kUserHeap || address > kMemory - 32u)
    return false;
  known_[next_back()] = false;
  app_frame_open_ = true;
  uint8_t payload[4];
  uint32_t sequence;
  put32(payload, address);
  return send(4, payload, sizeof(payload), sequence);
}

SRAM_HOT(gpu_copy_rect) bool NanoGpu::copy_rect(const uint32_t words[14]) {
  if (!online_ || !words || words[2] != back_target() || words[7] > INT32_MAX ||
      words[8] > INT32_MAX || words[13] != 0) return false;
  if (words[0] == 0) {
    if (words[1] > 1 || words[9] || words[10] || words[11] || words[12]) return false;
  } else if (words[0] == 1) {
    const uint32_t base = words[9], width = words[10], height = words[11], pitch = words[12];
    if (words[1] || base < kUserHeap || (base & 3u) || !width || width > 1024 ||
        !height || height > 1024 || (pitch & 3u) || pitch < 2 * width ||
        (uint64_t)base + (uint64_t)pitch * height > kMemory) return false;
  } else {
    return false;
  }
  known_[back_target()] = false;
  app_frame_open_ = true;
  return send_copy(words);
}

SRAM_HOT(gpu_fence) bool NanoGpu::fence(uint32_t token) { return online_ && wait_fence(token); }

void NanoGpu::change_display_owner() {
  // Partial frames and saved banner frames belong to the old owner. Leave
  // VRAM intact and let the old commands retire before another owner draws.
  if (online_ && !handoff_pending_ && (app_frame_open_ || present_pending())) {
    handoff_pending_ = true;
    handoff_started_ms_ = bus_.now_ms(bus_.user);
  }
  note_app_present();
}

SRAM_HOT(gpu_frame_ready) NanoGpu::FrameResult NanoGpu::frame_ready() {
  if (busy()) return FrameBusy;
  if (!online_) return FrameDeviceError;
  uint8_t flags;
  if (!bus_.read_register(bus_.user, 1, &flags)) {
    fail("frame status timeout");
    return FrameDeviceError;
  }
  if (flags & 0x88u) {
    fail("GPU fault while checking frame");
    return FrameDeviceError;
  }
  // Never wait for vertical blank here, including an overlapped frame.

  if (present_pending()) {
    // PRESENT owns the reply stream. Use the same register-1-to-stream read
    // order as blocking present. The checked reply identifies the swap and
    // is emitted only after vertical blank.
    if (flags & 0x10u) {
      awaited_opcode_ = 7;
      awaited_sequence_ = pending_present_.sequence;
      if (!consume_reply(7, pending_present_.sequence, pending_present_.token, nullptr, 0))
        return FrameDeviceError;
      front_ = pending_present_.target;
      restore_terminal_back_ = false;
      ++presents_;
      last_wait_ms_ = bus_.now_ms(bus_.user) - pending_present_.started_ms;
      if (last_wait_ms_ > max_wait_ms_) max_wait_ms_ = last_wait_ms_;
      // An overlapped present may have been followed by a pass for the
      // next back buffer. Leave the handoff active until that pass retires.
      if (pending_present_.sequence == last_sequence()) handoff_pending_ = false;
      pending_present_ = {};
      return handoff_pending_ ? FrameBusy : FrameReady;
    }
    if (bus_.now_ms(bus_.user) - pending_present_.started_ms > kReplyDeadlineMs) {
      fail("async present timeout");
      return FrameDeviceError;
    }
    return FrameBusy;
  }
  // Check the completed sequence as well as busy. A packet can still be
  // crossing from HCLK into the core when the snapshot reports idle.
  if ((flags & 0xefu) == 1u) {
    uint8_t completed[4];
    for (unsigned i = 0; i < sizeof(completed); ++i) {
      if (!bus_.read_register(bus_.user, (uint8_t)(6u + i), completed + i)) {
        fail("frame sequence timeout");
        return FrameDeviceError;
      }
    }
    if (get32(completed) == last_sequence()) {
      if (!(flags & 0x10u)) {
        handoff_pending_ = false;
        return FrameReady;
      }
      fail("unexpected GPU reply");
      return FrameDeviceError;
    }
  }
  if (handoff_pending_ && bus_.now_ms(bus_.user) - handoff_started_ms_ > kReplyDeadlineMs) {
    fail("display handoff timeout");
    return FrameDeviceError;
  }
  return FrameBusy;
}

void NanoGpu::set_overlay(const char *text) {
  if (!text || !*text) {
    overlay_active_ = false;
    return;
  }
  char next[kOverlayColumns];
  const size_t length = strlen(text);
  for (unsigned i = 0; i < kOverlayColumns; ++i) {
    uint8_t c = i < length ? (uint8_t)text[i] : (uint8_t)' ';
    if (c < 32 || c > 159) c = (uint8_t)'?';
    next[i] = (char)c;
  }
  if (overlay_active_ && !memcmp(next, overlay_, sizeof(next))) return;
  memcpy(overlay_, next, sizeof(next));
  overlay_uploaded_ = false;
  overlay_drawn_ = false;
  overlay_active_ = true;
}

bool NanoGpu::overlay_present_idle() {
  if (!online_ || busy() || handoff_pending_ || present_pending() || app_frame_open_ || !overlay_active_)
    return true;
  // A previous idle banner is in the front: bring the clean frame back first,
  // so the copy below never captures an old banner.
  if (idle_flipped_) {
    if (!present_frame(back_target(), sequence_, true)) return false;
    idle_flipped_ = false;
    if (busy()) return true; // Retry the new banner after restoring the clean frame.
  }
  const uint32_t back = back_target();
  known_[back] = false;
  if (!copy(back, 0, 0, 0, 0, 640, 480, false) || !draw_overlay(back) ||
      !present_frame(back, sequence_, true)) return false;
  idle_flipped_ = true;
  return true;
}

bool NanoGpu::overlay_restore_idle() {
  if (!idle_flipped_) return true;
  idle_flipped_ = false;
  // The application started a frame of its own; it replaces the banner frame.
  if (!online_ || handoff_pending_ || present_pending() || app_frame_open_) return true;
  return present_frame(back_target(), sequence_, true);
}

// Queue the banner copy into an application frame. The GPU executes commands
// in order, so it lands after the program's drawing and before PRESENT.
SRAM_HOT(gpu_draw_overlay) bool NanoGpu::draw_overlay(uint32_t target) {
  if (!overlay_active_ || !font_) return true;
  if (!overlay_uploaded_) {
    // Render on the CPU from the terminal font and upload only now, when the
    // text changed. Rows go up in 256-pixel pieces through row_.
    for (unsigned y = 0; y < kOverlayHeight; ++y) {
      for (unsigned x0 = 0; x0 < kOverlayWidth; x0 += 256) {
        const unsigned width = kOverlayWidth - x0 < 256 ? kOverlayWidth - x0 : 256;
        for (unsigned x = 0; x < width; ++x) {
          const unsigned px = x0 + x;
          const uint16_t bits = font_[(uint8_t)overlay_[px / 16] - 32u][y];
          put16(row_ + 2 * x, (bits & (0x8000u >> (px % 16))) ? 0xffffu : 0u);
        }
        if (!upload(kOverlay + y * kOverlayPitch + x0 * 2, row_, 2 * width)) return false;
      }
    }
    overlay_uploaded_ = true;
  }
  overlay_drawn_ = true;
  const uint32_t words[14] = {
    1, 0, target, 0, 0, kOverlayX, kOverlayY, kOverlayWidth, kOverlayHeight,
    kOverlay, kOverlayWidth, kOverlayHeight, kOverlayPitch, 0,
  };
  known_[target] = false;
  return send_copy(words);
}

SRAM_HOT(gpu_try_present) NanoGpu::FrameResult NanoGpu::try_present(uint32_t target, uint32_t token) {
  const FrameResult ready = frame_ready();
  if (ready != FrameReady) return ready;
  if (target != back_target()) return FrameArguments;
  if (!draw_overlay(target)) return FrameDeviceError;
  uint8_t payload[8];
  put32(payload, target);
  put32(payload + 4, token);
  uint32_t sequence;
  if (!send(7, payload, sizeof(payload), sequence)) return FrameDeviceError;
  note_app_present();
  awaited_opcode_ = 7;
  awaited_sequence_ = sequence;
  pending_present_ = {sequence, target, token, bus_.now_ms(bus_.user)};
  return FrameReady;
}

unsigned NanoGpu::frames_per_second() {
  if (!online_) return 0;
  const uint32_t now = bus_.now_ms(bus_.user);
  const uint32_t elapsed = now - fps_sample_ms_;
  if (elapsed >= 1000) {
    const uint32_t count = presents_ - badge_only_presents_;
    fps_ = (unsigned)(((uint64_t)(count - fps_sample_count_) * 1000 + elapsed / 2) / elapsed);
    fps_sample_count_ = count;
    fps_sample_ms_ = now;
  }
  return fps_;
}

SRAM_HOT(gpu_present) bool NanoGpu::present(uint32_t target, uint32_t token) {
  if (!online_ || target != back_target() || !draw_overlay(target)) return false;
  note_app_present();
  return present_frame(target, token, false);
}

// The GPU accepts PRESENT at once, seals the target and swaps at vertical
// blank. Uploads and pass submits sent after it reach the GPU meanwhile: it
// runs the uploads during the wait and holds the pass until the swap. Its
// reply follows the swap and precedes every later reply.
SRAM_HOT(gpu_present_begin) bool NanoGpu::present_begin(uint32_t target, uint32_t token) {
  if (!online_ || present_pending() || target != back_target()) return false;
  if (!draw_overlay(target)) return false;
  uint8_t payload[8];
  uint32_t sequence;
  put32(payload, target); put32(payload + 4, token);
  if (!send(7, payload, sizeof(payload), sequence)) return false;
  note_app_present();
  pending_present_ = {sequence, target, token, bus_.now_ms(bus_.user), true};
  return true;
}

// Firmware parks the calling service while frame_ready() reports busy.
SRAM_HOT(gpu_present_finish) bool NanoGpu::present_finish() {
  if (!present_overlapped()) return online_;
  FrameResult result;
  do { result = frame_ready(); } while (!cooperative_ && result == FrameBusy);
  return result == FrameReady;
}

bool NanoGpu::send_swap(uint32_t target, uint32_t token, bool badge_only) {
  if (!online_ || target != back_target()) return false;
  uint8_t payload[8];
  uint32_t sequence;
  put32(payload, target); put32(payload + 4, token);
  if (!send(7, payload, sizeof(payload), sequence)) return false;
  badge_only_ = badge_only;
  expect(Swap, 7, sequence, token);
  return true;
}

SRAM_HOT(gpu_present_frame) bool NanoGpu::present_frame(uint32_t target, uint32_t token, bool badge_only) {
  return !busy() && send_swap(target, token, badge_only) && drive();
}


bool NanoGpu::Pointer::covers(unsigned cell) const {
  const int left = (int)(cell % 40) * 16, top = (int)(cell / 40) * 16;
  return visible() && x < left + 16 && x + (int)kPointerWidth > left &&
         y < top + 16 && y + (int)kPointerHeight > top;
}

void NanoGpu::terminal_pointer(int32_t x, int32_t y, bool visible) {
  pointer_ = {};
  if (visible && x >= 0 && x < 640 && y >= 0 && y < 480)
    pointer_ = {(int16_t)x, (int16_t)y};
}

bool NanoGpu::draw_pointer(uint32_t target) {
  if (!pointer_.visible()) return true;
  if (!pointer_uploaded_) {
    for (unsigned y = 0; y < kPointerHeight; ++y)
      for (unsigned x = 0; x < kPointerWidth; ++x)
        put16(row_ + 2 * (y * kPointerWidth + x), kArrow[y][x] == '+' ? 0xffffu : 0u);
    if (!upload(kPointer, row_, 2 * kPointerWidth * kPointerHeight)) return false;
    pointer_uploaded_ = true;
  }
  // The opaque pixels in each row form one contiguous span. Copying the
  // spans leaves the underlying glyphs visible outside the silhouette.
  for (unsigned y = 0; y < kPointerHeight; ++y) {
    const uint32_t words[14] = {
      1, 0, target, 0, y, (uint32_t)pointer_.x, (uint32_t)pointer_.y + y,
      (uint32_t)strlen(kArrow[y]), 1, kPointer, kPointerWidth, kPointerHeight,
      2 * kPointerWidth, 0,
    };
    if (!send_copy(words)) return false;
  }
  return true;
}

bool NanoGpu::terminal_present(const char grid[40][60], int scroll, bool show_fps) {
  if (!online_ || busy() || present_pending()) return false;
  if (!grid || scroll < 0 || scroll > 30) return fail("terminal scroll range");
  char *next = next_;
  for (unsigned y = 0; y < 30; ++y) for (unsigned x = 0; x < 40; ++x) {
    uint8_t c = (uint8_t)grid[x][y + scroll];
    if (c < 32 || c > 159) c = (uint8_t)'?';
    next[y * 40 + x] = (char)c;
  }
  constexpr unsigned badge_x = 34, badge_end = 40;
  if (show_fps) {
    const unsigned measured = frames_per_second();
    const unsigned displayed = measured > 99 ? 99 : measured;
    memcpy(next + badge_x, "FPS ", 4);
    next[badge_x + 4] = displayed >= 10 ? (char)('0' + displayed / 10) : ' ';
    next[badge_x + 5] = (char)('0' + displayed % 10);
  }
  const bool same_pointer = known_[front_] && pointer_ == drawn_pointer_[front_];
  if (same_pointer && !memcmp(next, contents_[front_], sizeof(next_))) return true;
  // A redraw caused by the badge alone must not feed back into its reading.
  const bool badge_only = show_fps && same_pointer &&
      !memcmp(next, contents_[front_], badge_x) &&
      !memcmp(next + badge_end, contents_[front_] + badge_end, sizeof(next_) - badge_end);
  const uint32_t back = front_ ^ 1u;
  // The back buffer still shows the frame before last. Choose the cheapest
  // way to make it equal `next`: keep it and draw differing glyphs, or first
  // copy the front buffer shifted up by `shift` rows (0 = aligned; >0 serves
  // scrolling), leaving the bottom `shift` rows as the back already had them.
  // Cells of an unknown buffer always count as different.
  // A copied pointer footprint is dirty even when its glyph matches.
  const bool back_known = known_[back];
  auto matches = [&](unsigned cell, int shift) {
    if (shift >= 0 && cell / 40 + (unsigned)shift < 30) {
      const unsigned src = cell + (unsigned)shift * 40;
      return contents_[front_][src] == next[cell] && !drawn_pointer_[front_].covers(src);
    }
    return back_known && contents_[back][cell] == next[cell] && !drawn_pointer_[back].covers(cell);
  };
  auto cost_of = [&](int shift) {
    unsigned cost = shift < 0 ? 0 : kCopyCost;
    for (unsigned i = 0; i < 1200; ++i) cost += !matches(i, shift);
    return cost;
  };
  int plan = -1;
  unsigned best = cost_of(-1);
  if (known_[front_])
    for (int shift = 0; shift < 30; ++shift) {
      const unsigned cost = cost_of(shift);
      if (cost < best) { best = cost; plan = shift; }
    }
  // The back is invalid from here until this frame is fully drawn.
  known_[back] = false;
  // Following an abort, a full-surface copy restores hardware color validity.
  // The individual glyph copies below cannot validate an invalid attachment.
  if (restore_terminal_back_) {
    if (!copy(back, 0, 0, 0, 0, 640, 480, false)) return false;
  } else if (plan >= 0 &&
             !copy(back, 0, (uint32_t)plan * 16, 0, 0, 640, (30u - (uint32_t)plan) * 16, false))
    return false;
  scroll_plan_ = plan;
  back_known_ = back_known;
  badge_only_ = badge_only;
  row_index_ = 0;
  work_ = Glyphs;
  return drive();
}

void NanoGpu::poll_glyphs() {
  const uint32_t back = back_target();
  const uint32_t start = bus_.now_ms(bus_.user);
  unsigned copies = 0;
  while (row_index_ < 1200) {
    const unsigned i = row_index_++;
    const bool shifted = scroll_plan_ >= 0 && i / 40 + (unsigned)scroll_plan_ < 30;
    const unsigned src = shifted ? i + (unsigned)scroll_plan_ * 40 : i;
    const unsigned buffer = shifted ? front_ : back;
    if ((shifted || back_known_) && contents_[buffer][src] == next_[i] &&
        !drawn_pointer_[buffer].covers(src)) continue;
    const unsigned glyph = (uint8_t)next_[i] - 32u;
    if (!copy(back, (glyph % 16) * 16, (glyph / 16) * 16,
              (i % 40) * 16, (i / 40) * 16, 16, 16, true)) return;
    if (++copies >= 32 || bus_.now_ms(bus_.user) - start >= 2u) return;
  }
  if (!draw_pointer(back)) return;
  drawn_pointer_[back] = pointer_;
  memcpy(contents_[back], next_, sizeof(next_));
  known_[back] = true;
  send_fence(sequence_, TerminalFence);
}


SRAM_HOT(gpu_read_memory) bool NanoGpu::read_memory(uint32_t address, uint32_t length, uint8_t *out) {
  if (!online_) return false;
  if (!out || !length || length > 512 || (uint64_t)address + length > kMemory)
    return false;
  uint8_t payload[12]; uint32_t sequence;
  const uint32_t token = sequence_;
  put32(payload, address); put32(payload + 4, length); put32(payload + 8, token);
  if (busy() || !send(8, payload, sizeof(payload), sequence)) return false;
  read_address_ = address;
  read_length_ = length;
  output_ = out;
  expect(Read, 8, sequence, token);
  return drive();
}
