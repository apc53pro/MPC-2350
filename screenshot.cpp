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
uint8_t row[kRowBytes];          // never on a 4 KiB core stack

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

// Writes the displayed buffer to path. Returns nullptr or what failed.
const char *capture(NanoGpu &gpu, const char *path)
{
  const uint32_t base = (gpu.back_target() ^ 1u) * kColorBufferBytes;
  SdBusGuard guard;
  FirmwareFile file = SD.open(path, O_RDWR | O_CREAT | O_EXCL);
  if (!file) return "CANNOT CREATE FILE";
  uint8_t header[kScreenshotHeaderBytes];
  screenshot_bmp_header(header);
  const char *failure = nullptr;
  if (file.write(header, sizeof(header)) != sizeof(header)) failure = "SD WRITE FAILED";
  // BMP rows run bottom-up.
  for (uint32_t y = kScreenshotHeight; y-- > 0u && !failure;)
  {
    const uint32_t address = base + y * kRowBytes;
    for (uint32_t offset = 0; offset < kRowBytes && !failure; offset += kReadChunk)
    {
      const uint32_t length = kRowBytes - offset < kReadChunk ? kRowBytes - offset : kReadChunk;
      if (!gpu.read_memory(address + offset, length, row + offset)) failure = "GPU READ FAILED";
    }
    if (!failure && file.write(row, kRowBytes) != kRowBytes) failure = "SD WRITE FAILED";
    if ((y & 63u) == 0u) native_fault_heartbeat();
  }
  if (!file.close() && !failure) failure = "SD WRITE FAILED";
  if (failure) SD.remove(path);
  return failure;
}

void take(NanoGpu &gpu)
{
  if (usb_storage_active()) { report("SCREENSHOT: SD IS IN USB MODE"); return; }
  if (sdEnsureReady() != 1) { report("SCREENSHOT: NO SD CARD"); return; }
  char path[40];
  {
    SdBusGuard guard;
    if (!SD.exists(kFolder) && !SD.mkdir(kFolder))
    {
      report("SCREENSHOT: NO SCREENSHOTS FOLDER");
      return;
    }
    // printN.bmp, the first N not yet taken. Earlier numbers were taken
    // when this session last looked, unless the card was changed: recheck
    // from 1 whenever the remembered one is not free.
    uint32_t index = next_index;
    snprintf(path, sizeof(path), "%s/print%lu.bmp", kFolder, (unsigned long)index);
    if (SD.exists(path))
    {
      for (index = 1u; index <= kMaxIndex; ++index)
      {
        snprintf(path, sizeof(path), "%s/print%lu.bmp", kFolder, (unsigned long)index);
        if (!SD.exists(path)) break;
      }
      if (index > kMaxIndex) { report("SCREENSHOT: FOLDER FULL"); return; }
    }
    next_index = index + 1u;
  }
  const uint32_t started = millis();
  const char *failure = capture(gpu, path);
  char status[48];
  if (failure)
    snprintf(status, sizeof(status), "SCREENSHOT: %s", failure);
  else
  {
    snprintf(status, sizeof(status), "SAVED %s", path + sizeof(kFolder));
    for (char *c = status; *c; ++c)
      if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 'a' + 'A');
  }
  Serial.printf("SCREENSHOT %s %s (%lu ms)\n", path, failure ? failure : "saved",
                (unsigned long)(millis() - started));
  report(status);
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

void screenshot_poll()
{
  if (!waiting)
  {
    if (__atomic_exchange_n(&requests, 0u, __ATOMIC_ACQ_REL) == 0u) return;
    waiting = true;
    waiting_since_ms = millis();
  }
  NanoGpu &gpu = gpu_display_client();
  if (!gpu.ready())
  {
    waiting = false;
    report("SCREENSHOT: GPU OFFLINE");
    return;
  }
  // A present whose reply is unread owns the reply stream, and until it is
  // read the displayed buffer is not known. Programs that pipeline frames
  // (gpu_draw_submit_frame) keep one open nearly all the time and read it
  // only when they next need a reply, so read it here the same way any of
  // their own GPU calls would: frame_ready() finishes an overlapped present
  // (waiting for its swap) and consumes an asynchronous one once it has
  // arrived. The program's later present-end or frame check then finds it
  // done. A reply inherited across a focus change stays the scheduler's.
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
  take(gpu);
}
