#ifndef SYSTEM_OVERLAY_H
#define SYSTEM_OVERLAY_H

#include <Arduino.h>
#include "native_abi.h"

// Firmware banner drawn over the focused program's frames (see
// NanoGpu::set_overlay). Each call also logs the same text to the terminal.
// Core 0 only.

// Focus switch. pid 0 means the terminal took focus and removes the banner.
void system_overlay_show_focus(uint32_t pid,
                               const char *name,
                               NativeRunMode effective);
void system_overlay_show_mode(uint32_t pid,
                              const char *name,
                              NativeRunMode selected,
                              NativeRunMode effective);
// The previously focused application failed and another app took focus.
void system_overlay_show_exit(uint32_t pid, const char *name, int32_t status);
// percent is the program's firmware volume (Alt+F5 / Alt+F6).
void system_overlay_show_volume(uint32_t pid, const char *name,
                                uint32_t percent, bool has_voice);

// Any other short firmware status for the focused program (Print Screen).
void system_overlay_show_status(uint32_t pid, const char *name, const char *status);

// Removes the banner once it has been visible for 2 seconds. Returns true
// when it just went away, so the focused program can be asked to redraw.
bool system_overlay_poll();

#endif
