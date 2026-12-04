// The preview mixer: plays a program's NarmAudioVoice table through the
// firmware's own voice mixer (audio_mix_table in audio_mixer.h) in 128-frame
// blocks at 48 kHz, as Core 1 does, and writes 16-bit stereo WAV.
// Implemented in host_mix.cpp (C++, like the mixer); callable from C.
#ifndef CS_HOST_MIX_H
#define CS_HOST_MIX_H

#include "audio_host.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOST_MIX_BLOCK_FRAMES 128u

// Starts a render; wav_path NULL renders without writing a file.
void host_mix_begin(const char *wav_path);
// Mixes `blocks` blocks of the table (count voices), each block reading every
// voice's fields once and writing back the mixer's words, as the firmware does.
void host_mix_run(struct NarmAudioVoice *table, unsigned count, unsigned blocks);
// Finishes the WAV file.
void host_mix_end(void);
// The largest absolute output sample (either channel) of the last host_mix_run.
unsigned host_mix_peak(void);
// The same, left channel only.
unsigned host_mix_peak_left(void);
// Blocks the firmware mixer rejected a voice in, since host_mix_begin.
unsigned host_mix_rejections(void);

#ifdef __cplusplus
}
#endif

#endif
