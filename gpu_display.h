#ifndef GPU_DISPLAY_H
#define GPU_DISPLAY_H

#include <stdint.h>

class NanoGpu;
// The initialized board client is owned by Core 0.
NanoGpu &gpu_display_client();
// Reset, abort and clock trials return acceptance. Poll through completion
// before checking the result or submitting another command.
bool gpu_display_busy();
void gpu_display_poll();
bool gpu_display_succeeded();
bool gpu_display_begin();
// Terminal-only rate trial. On failure reinitialize at the previous rate.
bool gpu_display_trial_clock(uint32_t requested_hz);
bool gpu_display_link_status(uint8_t out[64]);
bool gpu_display_abort();
void gpu_display_present();
void gpu_display_diagnostics();
void gpu_display_probe();
void gpu_display_swaptest();
void gpu_display_latchtest();
void gpu_display_regs();
void gpu_display_drive(uint8_t byte);
void gpu_display_hold();
void gpu_display_release();

#endif
