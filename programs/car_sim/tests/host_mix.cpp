// The preview mixer (host_mix.h): the firmware's audio_mix_table() on the host.
//
// Each block copies every program voice into a NativeAudioVoiceV2 record, as
// the firmware's Core 1 reads the program's table, mixes, and copies the
// mixer's words back. Voice i's sample pointer becomes the 32-bit address
// (i + 1) << 25, which AUDIO_MIXER_POINTER maps back; each voice may address
// only its own 32 MB window, so the mixer's range check still applies.
// Output is converted as audio_runtime.cpp does: the float accumulator is in
// 16-bit sample units, clipped at full scale.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../../../native_abi.h"

static const int16_t *g_voicePointers[NARM_AUDIO_MAX_VOICES + 1];
static inline const int16_t *hostMixPointer(uint32_t address)
{
  return g_voicePointers[address >> 25] + ((address & ((1u << 25) - 1u)) >> 1);
}
#define AUDIO_MIXER_POINTER(address) hostMixPointer(address)
#include "../../../audio_mixer.h"

#define AUDIO_HOST_STRUCT_ONLY
#include "host_mix.h"

static FILE *g_wav;
static uint32_t g_wavFrames;
static unsigned g_peak, g_peakLeft, g_rejections;
static NativeAudioVoiceV2 g_native[NARM_AUDIO_MAX_VOICES];

static void put32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void writeWavHeader(uint32_t frames)
{
  uint8_t h[44];
  const uint32_t bytes = frames * 4u;
  memcpy(h, "RIFF", 4); put32(h + 4, 36u + bytes); memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16u); h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;   // PCM, stereo
  put32(h + 24, 48000u); put32(h + 28, 48000u * 4u); h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
  memcpy(h + 36, "data", 4); put32(h + 40, bytes);
  fseek(g_wav, 0, SEEK_SET);
  fwrite(h, 1, sizeof h, g_wav);
}

extern "C" void host_mix_begin(const char *wav_path)
{
  memset(g_native, 0, sizeof g_native);
  g_wavFrames = 0;
  g_peak = g_peakLeft = g_rejections = 0;
  g_wav = wav_path ? fopen(wav_path, "wb") : nullptr;
  if (wav_path && !g_wav) std::printf("host_mix: cannot write %s\n", wav_path);
  if (g_wav) writeWavHeader(0);
}

extern "C" void host_mix_run(NarmAudioVoice *table, unsigned count, unsigned blocks)
{
  if (count > NARM_AUDIO_MAX_VOICES) count = NARM_AUDIO_MAX_VOICES;
  AudioMemoryRange ranges[NARM_AUDIO_MAX_VOICES];
  for (unsigned i = 0; i < count; ++i)
  {
    ranges[i].begin = (i + 1u) << 25;
    ranges[i].end = ranges[i].begin + (1u << 25);
  }
  g_peak = g_peakLeft = 0;
  float accumulator[HOST_MIX_BLOCK_FRAMES * 2u];
  int16_t out[HOST_MIX_BLOCK_FRAMES * 2u];
  for (unsigned block = 0; block < blocks; ++block)
  {
    for (unsigned i = 0; i < count; ++i)
    {
      const NarmAudioVoice &v = table[i];
      NativeAudioVoiceV2 &n = g_native[i];
      g_voicePointers[i + 1u] = (const int16_t *)v.samples;
      n.samples = v.samples ? (i + 1u) << 25 : 0u;
      n.frames = v.frames; n.channels = v.channels;
      n.loop_start = v.loop_start; n.loop_end = v.loop_end;
      n.rate = v.rate; n.gain_left = v.gain_left; n.gain_right = v.gain_right;
      n.start = v.start; n.start_frame = v.start_frame; n.stop = v.stop;
      n.state = v.state; n.position = v.position; n.fraction = v.fraction;
      n.seen_start = v.seen_start; n.seen_stop = v.seen_stop;
      n.applied_left = v.applied_left; n.applied_right = v.applied_right;
    }
    for (unsigned i = 0; i < HOST_MIX_BLOCK_FRAMES * 2u; ++i) accumulator[i] = 0.0f;
    AudioMixStats stats = {};
    audio_mix_table(g_native, count, ranges, count, 1.0f, accumulator, HOST_MIX_BLOCK_FRAMES, stats);
    for (unsigned i = 0; i < count; ++i)
    {
      NarmAudioVoice &v = table[i];
      const NativeAudioVoiceV2 &n = g_native[i];
      if (n.state == NARM_AUDIO_VOICE_REJECTED && v.state != NARM_AUDIO_VOICE_REJECTED) ++g_rejections;
      v.state = n.state; v.position = n.position; v.fraction = n.fraction;
      v.seen_start = n.seen_start; v.seen_stop = n.seen_stop;
      v.applied_left = n.applied_left; v.applied_right = n.applied_right;
    }
    for (unsigned i = 0; i < HOST_MIX_BLOCK_FRAMES * 2u; ++i)
    {
      float s = std::nearbyint(accumulator[i]);
      if (!(s == s)) s = 0.0f;
      if (s > 32767.0f) s = 32767.0f;
      if (s < -32768.0f) s = -32768.0f;
      out[i] = (int16_t)s;
      const unsigned mag = (unsigned)(s < 0.0f ? -s : s);
      if (mag > g_peak) g_peak = mag;
      if ((i & 1u) == 0u && mag > g_peakLeft) g_peakLeft = mag;
    }
    if (g_wav)
    {
      fwrite(out, sizeof out[0], HOST_MIX_BLOCK_FRAMES * 2u, g_wav);   // little-endian host
      g_wavFrames += HOST_MIX_BLOCK_FRAMES;
    }
  }
}

extern "C" void host_mix_end(void)
{
  if (!g_wav) return;
  writeWavHeader(g_wavFrames);
  fclose(g_wav);
  g_wav = nullptr;
}

extern "C" unsigned host_mix_peak(void) { return g_peak; }
extern "C" unsigned host_mix_peak_left(void) { return g_peakLeft; }
extern "C" unsigned host_mix_rejections(void) { return g_rejections; }
