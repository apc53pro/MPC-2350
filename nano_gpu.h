#ifndef NANO_GPU_H
#define NANO_GPU_H

#include <stdint.h>

// Serialized N20K-SYS-0.4 client. Call only from Core 0; callbacks are bounded
// byte transfers on a freshly reset GPU. No CPU pixel framebuffer is used.
struct NanoGpuTransport {
  void *user;
  bool (*write)(void *, uint8_t);
  bool (*read)(void *, uint8_t *);
  bool (*read_register)(void *, uint8_t, uint8_t *);
  uint32_t (*now_ms)(void *); // Monotonic CPU milliseconds for reply deadlines.
  // Optional: write a run of data-register bytes without a CPU round trip per
  // byte. Null sends each byte through write().
  bool (*write_block)(void *, const uint8_t *, uint32_t);
};

class NanoGpu {
public:
  // Firmware polls after accepting a command. Standalone clients can still
  // drive the same transactions to completion inside a synchronous call.
  // Until busy() clears the reply channel and any output buffer are reserved.
  void set_cooperative() { cooperative_ = true; }
  bool busy() const { return work_ != Idle; }
  void poll();
  bool begin(NanoGpuTransport transport, const uint16_t font[128][16]);
  bool terminal_present(const char grid[40][60], int scroll, bool show_fps = false);
  void terminal_pointer(int32_t x, int32_t y, bool visible);
  bool get_caps(uint8_t *out);
  bool get_status(uint8_t *out);
  bool can_resume() const { return font_ready_; }
  bool resume_after_abort();
  // during_pass: run at once even while a pass draws. The caller promises that
  // no submitted, unfinished pass reads these bytes.
  bool write_heap(uint32_t address, const uint8_t *data, uint32_t count, bool during_pass = false);
  bool submit_pass(uint32_t address);
  bool copy_rect(const uint32_t words[14]);
  bool fence(uint32_t token);
  bool present(uint32_t target, uint32_t token);
  // One check, with no wait for execution or vertical blank.
  enum FrameResult { FrameDeviceError = -1, FrameArguments = -2, FrameBusy = 0, FrameReady = 1 };
  FrameResult frame_ready();
  FrameResult try_present(uint32_t target, uint32_t token);
  bool present_pending() const { return pending_present_.sequence != 0; }
  // After an overlapped PRESENT, only uploads and pass submissions may
  // precede its reply. frame_ready() polls the swap. A synchronous client
  // can instead use present_finish() to wait for it.
  bool present_begin(uint32_t target, uint32_t token);
  bool present_finish();
  bool present_overlapped() const { return present_pending() && pending_present_.overlapped; }
  // Retire the previous display owner's frame commands via frame_ready()
  // before letting the new owner reuse the GPU buffers and heap.
  void change_display_owner();
  bool handoff_pending() const { return online_ && handoff_pending_; }
  bool read_memory(uint32_t address, uint32_t length, uint8_t *out);
  uint32_t back_target() const { return front_ ^ 1u; }
  // The buffer a pass submitted now draws: after a pending overlapped swap,
  // the current front.
  uint32_t next_back() const { return present_overlapped() ? pending_present_.target ^ 1u : back_target(); }
  static constexpr uint8_t kProtocolMajor = 0, kProtocolMinor = 4;
  static constexpr uint32_t kUserHeap = 0x280000u;
  // Firmware overlay banner: one row of text that present(), present_begin()
  // and try_present() copy into the application's frame just before sending
  // PRESENT. The terminal's frames never carry it. The banner is rendered
  // into firmware VRAM only when its text changes; each frame then costs one
  // COPY_RECT. Passing nullptr or "" removes it.
  static constexpr unsigned kOverlayColumns = 38;
  void set_overlay(const char *text);
  bool overlay_active() const { return overlay_active_; }
  // Firmware-owned presents for an application that is between frames, such
  // as one that redraws only on input. "Between frames" means it has not
  // asked for the back target, submitted a pass or copied since its last
  // present, so no frame of its own can be disturbed.
  // True when the current banner text has not reached the screen yet.
  bool overlay_needs_idle_present() const { return overlay_active_ && !overlay_drawn_; }
  // Show the banner over the last frame: copy front to back, add the banner,
  // present. The clean frame stays in the other buffer.
  bool overlay_present_idle();
  // After the banner is removed: present the clean frame again, unless the
  // application has presented or started a frame of its own since.
  bool overlay_restore_idle();
  // The terminal took over the display; forget any idle banner frame.
  void overlay_forget_idle() { idle_flipped_ = false; }
  // NARM_GPU_BACK_TARGET: the application is starting a frame.
  void note_app_frame_open() { app_frame_open_ = true; }
  bool app_frame_open() const { return app_frame_open_; }
  bool ready() const { return online_; }
  const char *error() const { return error_; }
  uint32_t presents() const { return presents_; }
  unsigned frames_per_second();
  const uint8_t *boot_status() const { return boot_status_; }
  // Diagnostics: last packet sequence sent, and the reply most recently awaited.
  uint32_t last_sequence() const { return sequence_ - 1; }
  uint16_t awaited_opcode() const { return awaited_opcode_; }
  uint32_t awaited_sequence() const { return awaited_sequence_; }
  // Time from the request until the GPU flagged its reply available.
  uint32_t last_reply_wait_ms() const { return last_wait_ms_; }
  uint32_t max_reply_wait_ms() const { return max_wait_ms_; }
  // Bounded wait for one reply. Long commands legitimately delay it: at the
  // 6.3 MHz bus-test clock a full-screen copy takes well over 250 ms.
  static constexpr uint32_t kReplyDeadlineMs = 10000;

private:
  NanoGpuTransport bus_{};
  uint32_t sequence_ = 1, epoch_ = 0, front_ = 0, presents_ = 0;
  uint32_t fps_sample_ms_ = 0, fps_sample_count_ = 0, badge_only_presents_ = 0;
  unsigned fps_ = 0;
  uint16_t awaited_opcode_ = 0;
  uint32_t awaited_sequence_ = 0, last_wait_ms_ = 0, max_wait_ms_ = 0;
  struct PendingPresent {
    uint32_t sequence = 0, target = 0, token = 0, started_ms = 0;
    bool overlapped = false;
  } pending_present_;
  bool handoff_pending_ = false;
  uint32_t handoff_started_ms_ = 0;
  enum Work : uint8_t { Idle, Boot, Caps, Font, FontFence, Abort, Query,
                        Fence, Read, Glyphs, TerminalFence, Swap };
  Work work_ = Idle;
  bool cooperative_ = false;
  uint32_t started_ms_ = 0, token_ = 0, row_index_ = 0;
  uint32_t read_address_ = 0, read_length_ = 0;
  uint8_t *output_ = nullptr;
  int scroll_plan_ = -1;
  bool back_known_ = false, badge_only_ = false;
  bool drive();
  void expect(Work work, uint16_t opcode, uint32_t sequence, uint32_t token);
  void poll_startup();
  void poll_glyphs();
  bool send_fence(uint32_t token, Work work);
  bool send_swap(uint32_t target, uint32_t token, bool badge_only);
  bool online_ = false;
  bool font_ready_ = false;
  bool restore_terminal_back_ = false;
  const char *error_ = "not initialized";
  // Characters each colour buffer currently shows (metadata, not pixels).
  // A buffer is unknown until a frame has been drawn into it this session.
  char contents_[2][1200]{};
  bool known_[2]{};
  struct Pointer {
    int16_t x = -1, y = -1;
    bool visible() const { return x >= 0; }
    bool covers(unsigned cell) const;
    bool operator==(const Pointer &other) const { return x == other.x && y == other.y; }
  };
  Pointer pointer_, drawn_pointer_[2];
  bool pointer_uploaded_ = false;
  const uint16_t (*font_)[16] = nullptr;
  char overlay_[kOverlayColumns]{};
  bool overlay_active_ = false;
  bool overlay_uploaded_ = false;
  bool overlay_drawn_ = false;   // The current banner text is in a presented frame.
  bool app_frame_open_ = false;  // The application is between back target and present.
  bool idle_flipped_ = false;    // The front shows a firmware banner frame.
  bool draw_overlay(uint32_t target);
  void note_app_present() { app_frame_open_ = false; idle_flipped_ = false; }
  // Copy cost in glyph-copy equivalents when choosing how to fill the back.
  static constexpr unsigned kCopyCost = 16;
  // Large work buffers live in the object, never on the stack: each RP2350
  // core has only a 4 KiB stack bank, and Core 0's bank sits directly above
  // Core 1's, so a Core 0 overflow silently corrupts and halts Core 1.
  char next_[1200]{};
  uint8_t packet_[1024]{};
  uint8_t row_[512]{};
  uint8_t readback_[520]{};
  uint8_t boot_status_[64]{}; // Last startup snapshot, also retained on failure.
  bool fail(const char *message);
  bool read_bytes(uint8_t *out, uint32_t count);
  bool send(uint16_t opcode, const uint8_t *payload, uint32_t count, uint32_t &sequence);
  bool consume_reply(uint16_t opcode, uint32_t sequence, uint32_t token,
                     uint8_t *extra, uint32_t count);
  bool upload(uint32_t address, const uint8_t *data, uint32_t count, bool during_pass = false);
  bool draw_pointer(uint32_t target);
  bool query(uint16_t opcode, uint8_t *out);
  bool send_copy(const uint32_t words[14]);
  bool copy(uint32_t target, uint32_t source_x, uint32_t source_y,
            uint32_t x, uint32_t y, uint32_t width, uint32_t height, bool font);
  bool wait_fence(uint32_t token);
  bool present_frame(uint32_t target, uint32_t token, bool badge_only);
};

#endif
