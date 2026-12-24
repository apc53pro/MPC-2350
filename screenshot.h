#ifndef SCREENSHOT_H
#define SCREENSHOT_H

#include <stdint.h>

// Print Screen: saves the picture on the display, exactly as the GPU holds it,
// as /Screenshots/printN.bmp on the SD card (N = 1, 2, 3, ... the first free
// number). The file is a 640x480 16-bit BMP whose pixels are the displayed
// buffer's RGB565 words, unchanged.

// Any core (the keyboard decoder on Core 1). Asks Core 0 for one capture.
void screenshot_request();

// Core 0, between scheduler slices. Takes the requested capture once the GPU
// reply stream is free (no present still waiting for its reply).
void screenshot_poll();
bool screenshot_busy();

// The 66-byte header of a 640x480 RGB565 BMP (BI_BITFIELDS, bottom-up rows).
static constexpr uint32_t kScreenshotWidth = 640u, kScreenshotHeight = 480u;
static constexpr uint32_t kScreenshotHeaderBytes = 66u;
void screenshot_bmp_header(uint8_t out[kScreenshotHeaderBytes]);

#endif
