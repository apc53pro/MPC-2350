// The firmware's own mixer (audio_mixer.h) for the emulated game: sound.py
// gives it the program's voice table and a copy of the memory it plays from.
#include <stdint.h>
static const uint8_t *g_memory;
static uint32_t g_base;
#define AUDIO_MIXER_POINTER(address) ((const int16_t *)(g_memory + ((address) - g_base)))
#include "../../../../audio_mixer.h"
#include <string.h>

extern "C" __declspec(dllexport) void sound_mix(void *table, uint32_t count, const uint8_t *memory, uint32_t base,
                                                uint32_t bytes, uint32_t blocks, float *out)
{
  g_memory = memory;
  g_base = base;
  AudioMemoryRange range = {base, base + bytes};
  for (uint32_t i = 0; i < blocks; ++i, out += 256)
  {
    AudioMixStats stats = {};
    memset(out, 0, 256 * sizeof(float));
    audio_mix_table((NativeAudioVoiceV2 *)table, count, &range, 1, 1.0f, out, 128, stats);
  }
}
