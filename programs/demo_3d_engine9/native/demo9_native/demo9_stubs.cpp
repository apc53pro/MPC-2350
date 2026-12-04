// demo9_stubs.cpp - the firmware subsystems gpu_display.cpp references but
// this sketch does not contain. gpu_display.cpp and nano_gpu.cpp are compiled
// unmodified from the firmware; these headers stand in for the OS's own.
//
// usb_storage_poll() and audio_core0_poll() run every 32 bus bytes in the OS
// (gpu_display.cpp service()). With no USB mass storage or audio active they
// return almost at once there too, so empty versions barely change BUS time.

#include "globals.h"
#include "gpu_ui.h"
#include "audio_runtime.h"
#include "usb_storage_mode.h"

// Only the terminal frame path reads these; the sketch never draws it.
char gridBuffer_char[40][60];
int char_grid_buffer_V_draw_offset = 0;

void gpu_ui_prepare_terminal(NanoGpu &) {}
void usb_storage_poll() {}
void audio_core0_poll() {}
