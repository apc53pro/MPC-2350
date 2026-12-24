#include "screenshot.h"

#include "SDmgr.h"
#include "globals.h"
#include "gpu_display.h"
#include "nano_gpu.h"
#include "native_fault_capture.h"
#include "native_runtime.h"
#include "system_overlay.h"
#include "terminal.h"
#include "usb_storage_mode.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

namespace
{
// Physical color buffers 0 and 1 (GPU_CONTROL.md, section 4).
constexpr uint32_t kColorBufferBytes = kScreenshotWidth * kScreenshotHeight * 2u;
constexpr uint32_t kRowBytes = kScreenshotWidth * 2u;
constexpr uint32_t kReadChunk = 512u;       // NanoGpu::read_memory's limit
constexpr uint32_t kBusyTimeoutMs = 3000u;  // waiting for a present's reply
constexpr uint32_t kMaxIndex = 99999u;
const char kFolder[] = "/Screenshots";

uint32_t requests = 0u;          // written by any core, consumed by Core 0
bool waiting = false;            // Core 0: a request waits for the GPU
uint32_t waiting_since_ms = 0u;
uint32_t next_index = 1u;        // first number worth trying
PSRAM uint8_t row[kRowBytes];    // never on a 4 KiB core stack

void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// Banner over the focused program, or a terminal line.
void report(const char *status)
{
  const uint32_t pid = native_focused_pid();
  if (pid != 0u)
  {
    NativeTaskInfo info;
    for (uint32_t i = 0; i < native_task_count(); ++i)
    {
      if (native_task_info(i, info) && info.pid == pid)
      {
        system_overlay_show_status(pid, info.name, status);
        return;
      }
    }
  }
  echo_message(String("=>") + status);
}

// Keep the same front buffer until the last read completes. The scheduler
// reserves the GPU stream and SD handles for us, never the CPU or SPI lock.
struct Capture {
  bool active, opened, searching;
  uint32_t base, index, started, remaining, offset, pending;
  char path[40];
  FirmwareFile file;
} shot;

void finish(const char *failure)
{
  if (shot.opened)
  {
    SdBusGuard guard;
    if (!shot.file.close() && !failure) failure = "SD WRITE FAILED";
    if (failure) SD.remove(shot.path);
    shot.opened = false;
  }
  shot.active = false;
  // Coalesce any additional presses during this capture.
  __atomic_exchange_n(&requests, 0u, __ATOMIC_ACQ_REL);
  char status[48];
  if (failure)
    snprintf(status, sizeof(status), "SCREENSHOT: %s", failure);
  else
  {
    snprintf(status, sizeof(status), "SAVED %s", shot.path + sizeof(kFolder));
    for (char *c = status; *c; ++c)
      if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 'a' + 'A');
  }
  Serial.printf("SCREENSHOT %s %s (%lu ms)\n", shot.path, failure ? failure : "saved",
                (unsigned long)(millis() - shot.started));
  report(status);
}

void start_capture(NanoGpu &gpu)
{
  if (usb_storage_active()) { report("SCREENSHOT: USB MODE ACTIVE"); return; }
  if (sdEnsureReady() != 1) { report("SCREENSHOT: NO SD CARD"); return; }
  SdBusGuard guard;
  if (!SD.exists(kFolder) && !SD.mkdir(kFolder))
  {
    report("SCREENSHOT: NO SCREENSHOTS FOLDER");
    return;
  }
  shot.base = (gpu.back_target() ^ 1u) * kColorBufferBytes;
  shot.started = millis();
  shot.index = next_index <= kMaxIndex ? next_index : 1u;
  shot.searching = shot.index == 1u;
  shot.remaining = kScreenshotHeight;
  shot.pending = shot.offset = 0;
  shot.active = true;
}

void capture_step(NanoGpu &gpu)
{
  if (gpu_display_busy()) return;
  if (!gpu.ready()) { finish("GPU READ FAILED"); return; }
  if (!shot.opened)
  {
    SdBusGuard guard;
    snprintf(shot.path, sizeof(shot.path), "%s/print%lu.bmp", kFolder, (unsigned long)shot.index);
    if (SD.exists(shot.path))
    {
      shot.index = shot.searching ? shot.index + 1u : 1u;
      shot.searching = true;
      if (shot.index > kMaxIndex) finish("FOLDER FULL");
      return;
    }
    shot.file = SD.open(shot.path, O_RDWR | O_CREAT | O_EXCL);
    if (!shot.file) { finish("CANNOT CREATE FILE"); return; }
    shot.opened = true;
    uint8_t header[kScreenshotHeaderBytes];
    screenshot_bmp_header(header);
    if (shot.file.write(header, sizeof(header)) != sizeof(header)) finish("SD WRITE FAILED");
    return;
  }
  // A successful reply has copied exactly pending bytes to the stable row.
  shot.offset += shot.pending;
  shot.pending = 0u;
  if (shot.offset == kRowBytes)
  {
    SdBusGuard guard;
    if (shot.file.write(row, kRowBytes) != kRowBytes) { finish("SD WRITE FAILED"); return; }
    shot.offset = 0;
    if (--shot.remaining == 0u)
    {
      next_index = shot.index + 1u;
      finish(nullptr);
    }
    return;
  }
  // BMP rows run bottom-up. Only one readback packet may own the channel.
  const uint32_t address = shot.base + (shot.remaining - 1u) * kRowBytes + shot.offset;
  const uint32_t bytes = kRowBytes - shot.offset;
  shot.pending = bytes < kReadChunk ? bytes : kReadChunk;
  if (!gpu.read_memory(address, shot.pending, row + shot.offset)) finish("GPU READ FAILED");
}

} // namespace

void screenshot_bmp_header(uint8_t out[kScreenshotHeaderBytes])
{
  memset(out, 0, kScreenshotHeaderBytes);
  out[0] = 'B'; out[1] = 'M';
  put32(out + 2, kScreenshotHeaderBytes + kColorBufferBytes);  // file size
  put32(out + 10, kScreenshotHeaderBytes);                     // pixel data offset
  put32(out + 14, 40u);                                        // BITMAPINFOHEADER
  put32(out + 18, kScreenshotWidth);
  put32(out + 22, kScreenshotHeight);                          // positive: bottom-up
  put16(out + 26, 1u);                                         // planes
  put16(out + 28, 16u);                                        // bits per pixel
  put32(out + 30, 3u);                                         // BI_BITFIELDS
  put32(out + 34, kColorBufferBytes);
  put32(out + 38, 2835u);                                      // 72 DPI
  put32(out + 42, 2835u);
  put32(out + 54, 0xF800u);                                    // red mask
  put32(out + 58, 0x07E0u);                                    // green mask
  put32(out + 62, 0x001Fu);                                    // blue mask
}

void screenshot_request()
{
  __atomic_fetch_add(&requests, 1u, __ATOMIC_RELEASE);
}

bool screenshot_busy() { return shot.active; }

void screenshot_poll()
{
  if (shot.active) { capture_step(gpu_display_client()); return; }
  if (!waiting)
  {
    if (__atomic_exchange_n(&requests, 0u, __ATOMIC_ACQ_REL) == 0u) return;
    waiting = true;
    waiting_since_ms = millis();
  }
  if (gpu_display_busy() || native_launch_pending()) return;
  NanoGpu &gpu = gpu_display_client();
  if (!gpu.ready())
  {
    waiting = false;
    report("SCREENSHOT: GPU OFFLINE");
    return;
  }
  // Consume only an arrived swap. Handoffs stay with the scheduler.

  if (gpu.present_pending() && !gpu.handoff_pending())
  {
    const NanoGpu::FrameResult frame = gpu.frame_ready();
    if (frame == NanoGpu::FrameDeviceError)
    {
      waiting = false;
      report("SCREENSHOT: GPU ERROR");
      return;
    }
  }
  if (gpu.present_pending() || gpu.handoff_pending())
  {
    if ((uint32_t)(millis() - waiting_since_ms) >= kBusyTimeoutMs)
    {
      waiting = false;
      report("SCREENSHOT: GPU BUSY");
    }
    return;
  }
  waiting = false;
  // Presses made while this one was waiting or saving are one request.
  __atomic_store_n(&requests, 0u, __ATOMIC_RELEASE);
  start_capture(gpu);
}
