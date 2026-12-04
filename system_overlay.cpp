#include "system_overlay.h"
#include "gpu_display.h"
#include "nano_gpu.h"
#include "terminal.h"

#include <string.h>

namespace
{
constexpr uint32_t kVisibleMs = 2000u;
// A program that has not put new banner text on screen within this time is
// treated as idle (it draws only on input, is paused, or never draws), and
// the firmware presents the banner itself.
constexpr uint32_t kIdlePresentMs = 100u;
constexpr size_t kColumns = NanoGpu::kOverlayColumns;
bool banner_visible = false;
uint32_t banner_shown_ms = 0u;
bool text_waiting = false;
uint32_t text_waiting_since_ms = 0u;

// Program name on the left, status right-aligned, one space of margin.
void show_banner(uint32_t pid, const char *name, const char *status)
{
  char line[kColumns + 1];
  memset(line, ' ', kColumns);
  line[kColumns] = '\0';

  char fallback[16];
  if (!name || !*name)
  {
    snprintf(fallback, sizeof(fallback), "PID %lu", (unsigned long)pid);
    name = fallback;
  }
  size_t status_length = strlen(status);
  if (status_length > kColumns - 2u) status_length = kColumns - 2u;
  const size_t gap = 2u;
  const size_t name_room = kColumns - 2u > status_length + gap
                             ? kColumns - 2u - status_length - gap : 0u;
  size_t name_length = strlen(name);
  if (name_length > name_room) name_length = name_room;
  memcpy(line + 1, name, name_length);
  memcpy(line + kColumns - 1u - status_length, status, status_length);

  gpu_display_client().set_overlay(line);
  banner_visible = true;
  banner_shown_ms = millis();
  // Measure idleness from the first change not yet on screen, so a held
  // Alt+F6 still updates about ten times a second.
  if (!text_waiting)
  {
    text_waiting = true;
    text_waiting_since_ms = banner_shown_ms;
  }
}

const char *mode_label(NativeRunMode effective)
{
  return effective == NARM_RUN_MODE_BACKGROUND ? "RUNS IN BACKGROUND" : "FOREGROUND ONLY";
}
}

void system_overlay_show_focus(uint32_t pid, const char *name, NativeRunMode effective)
{
  if (!pid)
  {
    // The terminal draws its own frames, which never carry the banner.
    gpu_display_client().set_overlay(nullptr);
    gpu_display_client().overlay_forget_idle();
    banner_visible = false;
    text_waiting = false;
    echo_message("=>SYSTEM TERMINAL");
    return;
  }
  echo_message("=>FOCUS " + String(pid) + " " + String(name ? name : "") + " " +
               mode_label(effective));
  show_banner(pid, name, mode_label(effective));
}

void system_overlay_show_mode(uint32_t pid, const char *name, NativeRunMode, NativeRunMode effective)
{
  echo_message("=>PID " + String(pid) +
               (effective == NARM_RUN_MODE_BACKGROUND ? " BACKGROUND" : " FOREGROUND"));
  show_banner(pid, name, mode_label(effective));
}

void system_overlay_show_exit(uint32_t pid, const char *name, int32_t status)
{
  char label[32];
  if (status == NARM_EXIT_FAULT)
    show_banner(pid, name, "CRASHED");
  else
  {
    snprintf(label, sizeof(label), "EXIT STATUS %ld", (long)status);
    show_banner(pid, name, label);
  }
}

void system_overlay_show_volume(uint32_t pid, const char *name, uint32_t percent, bool has_voice)
{
  if (percent > 100u) percent = 100u;
  // "VOL [#######---]  70%"; a program without a voice yet keeps the setting.
  char status[32];
  char bar[11];
  const uint32_t filled = (percent + 5u) / 10u;
  for (uint32_t i = 0; i < 10u; ++i) bar[i] = i < filled ? '#' : '-';
  bar[10] = '\0';
  if (has_voice)
    snprintf(status, sizeof(status), "VOL [%s] %3lu%%", bar, (unsigned long)percent);
  else
    snprintf(status, sizeof(status), "VOL %3lu%% NO AUDIO", (unsigned long)percent);
  echo_message("=>PID " + String(pid) + " VOLUME " + String(percent) + "%");
  show_banner(pid, name, status);
}

void system_overlay_show_status(uint32_t pid, const char *name, const char *status)
{
  echo_message("=>PID " + String(pid) + " " + String(status));
  show_banner(pid, name, status);
}

bool system_overlay_poll()
{
  if (!banner_visible) return false;
  NanoGpu &gpu = gpu_display_client();
  const uint32_t now = millis();
  if ((uint32_t)(now - banner_shown_ms) >= kVisibleMs)
  {
    gpu.set_overlay(nullptr);
    banner_visible = false;
    text_waiting = false;
    // Put back the clean frame if the firmware presented the banner itself.
    gpu.overlay_restore_idle();
    return true;
  }
  // The program's own presents carry the banner. If none has within
  // kIdlePresentMs, present it over the program's last frame. This runs
  // between scheduler slices; NanoGpu refuses while the program is
  // mid-frame, and its next present picks the banner up instead.
  if (!gpu.overlay_needs_idle_present()) text_waiting = false;
  else if (text_waiting && (uint32_t)(now - text_waiting_since_ms) >= kIdlePresentMs)
    gpu.overlay_present_idle(); // Retried on later polls until it reaches the screen.
  return false;
}
