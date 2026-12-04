#ifndef AUDIO_MIXER_H
#define AUDIO_MIXER_H

// The voice-table mixer core: mixes one program's table of voices into a
// float stereo block. No Arduino dependencies: tests/audio compiles this file
// on the host. audio_runtime.cpp calls it on Core 1 for every registered table.
//
// The descriptors live in the program's memory and the program writes them
// at any time, so every field is read once per block through a volatile
// pointer and validated before use. A bad descriptor is rejected; nothing a
// program writes can make the mixer read outside the memory ranges given
// for that program.

#include <stdint.h>
#include <string.h>
#include "native_abi.h"

// Addresses are the program's 32-bit addresses, as stored in descriptors.
// AUDIO_MIXER_POINTER turns one into a pointer: the identity on the RP2350;
// the host test maps them into its own buffer.
// The firmware places the per-block audio path in SRAM by defining AUDIO_HOT
// (audio_runtime.h); host tests build it as ordinary code.
#ifndef AUDIO_HOT
#define AUDIO_HOT(name) name
#endif

#ifndef AUDIO_MIXER_POINTER
#define AUDIO_MIXER_POINTER(address) ((const int16_t *)(uintptr_t)(address))
#endif

struct AudioMemoryRange
{
  uint32_t begin;
  uint32_t end;
};

struct AudioMixStats
{
  uint32_t mixed;     // voices mixed this block (all tables so far)
  uint32_t dropped;   // playing voices skipped by the mixed-voice cap
  bool produced;      // any voice contributed
};

static inline bool AUDIO_HOT(audio_range_allowed)(const AudioMemoryRange *ranges, uint32_t range_count,
                                       uint32_t begin, uint32_t bytes)
{
  const uint32_t end = begin + bytes;
  if (end < begin) return false;
  for (uint32_t i = 0; i < range_count; ++i)
    if (begin >= ranges[i].begin && end <= ranges[i].end) return true;
  return false;
}

static inline float AUDIO_HOT(audio_clamp_gain)(float gain)
{
  // NaN fails both comparisons and becomes silence.
  if (!(gain > 0.0f)) return 0.0f;
  return gain > 4.0f ? 4.0f : gain;
}

// Mixes `frames` output frames of a table into accumulator[2 * frames]
// (left, right) at the given table volume. Updates each voice's mixer words.
static inline void AUDIO_HOT(audio_mix_table)(NativeAudioVoiceV2 *table, uint32_t count,
                                   const AudioMemoryRange *ranges, uint32_t range_count,
                                   float volume, float *accumulator, uint32_t frames,
                                   AudioMixStats &stats)
{
  if (count > NARM_AUDIO_MAX_VOICES) count = NARM_AUDIO_MAX_VOICES;
  for (uint32_t index = 0; index < count; ++index)
  {
    volatile NativeAudioVoiceV2 *voice = &table[index];
    const uint32_t storedState = voice->state;
    uint32_t state = storedState;
    float appliedLeft = voice->applied_left, appliedRight = voice->applied_right;

    // Start and stop requests, acknowledged once each.
    const uint32_t start = voice->start;
    bool stopping = false;
    if (start != voice->seen_start)
    {
      voice->seen_start = start;
      voice->position = voice->start_frame;
      voice->fraction = 0;
      state = NARM_AUDIO_VOICE_PLAYING;
      appliedLeft = 0.0f;               // a new sound fades in over one block
      appliedRight = 0.0f;
    }
    const uint32_t stop = voice->stop;
    if (stop != voice->seen_stop)
    {
      voice->seen_stop = stop;
      if (state == NARM_AUDIO_VOICE_PLAYING) stopping = true;   // fades out over this block
      else state = NARM_AUDIO_VOICE_IDLE;
    }
    if (state != NARM_AUDIO_VOICE_PLAYING)
    {
      if (state != storedState) voice->state = state;   // idle voices cost no write
      continue;
    }

    // Validate this block's view of the sound.
    const uint32_t samples = voice->samples;
    const uint32_t totalFrames = voice->frames, channels = voice->channels;
    const uint32_t loopStart = voice->loop_start, loopEnd = voice->loop_end;
    const float rate = voice->rate;
    uint32_t position = voice->position, fraction = voice->fraction;
    const bool looping = loopEnd != 0u;
    const uint32_t end = looping ? loopEnd : totalFrames;
    if ((channels != 1u && channels != 2u) || totalFrames == 0u || totalFrames > (1u << 24) ||
        (samples & 1u) != 0u ||
        !audio_range_allowed(ranges, range_count, samples, totalFrames * channels * 2u) ||
        (looping && (loopStart >= loopEnd || loopEnd > totalFrames)) ||
        position >= totalFrames || !(rate >= 0.0f && rate <= 8.0f))
    {
      voice->state = NARM_AUDIO_VOICE_REJECTED;
      continue;
    }
    if (looping && position >= end) position = loopStart;
    if (stats.mixed >= NARM_AUDIO_MAX_MIXED_VOICES)
    {
      ++stats.dropped;
      if (state != storedState) voice->state = state;
      continue;
    }
    ++stats.mixed;
    stats.produced = true;

    // Rate as an integer step plus a Q32 fraction.
    const uint32_t stepWhole = (uint32_t)rate;
    const uint32_t stepFraction = (uint32_t)((rate - (float)stepWhole) * 4294967296.0f);
    const float targetLeft = stopping ? 0.0f : audio_clamp_gain(voice->gain_left) * volume;
    const float targetRight = stopping ? 0.0f : audio_clamp_gain(voice->gain_right) * volume;
    const float stepLeft = (targetLeft - appliedLeft) / (float)frames;
    const float stepRight = (targetRight - appliedRight) / (float)frames;
    const int16_t *pcm = AUDIO_MIXER_POINTER(samples);
    float gainLeft = appliedLeft, gainRight = appliedRight;
    bool ended = false;
    for (uint32_t frame = 0; frame < frames; ++frame)
    {
      gainLeft += stepLeft;
      gainRight += stepRight;
      uint32_t next = position + 1u;
      if (next >= end) next = looping ? loopStart : position;
      const float t = (float)(fraction >> 8) * (1.0f / 16777216.0f);
      float left, right;
      if (channels == 1u)
      {
        const float s0 = pcm[position], s1 = pcm[next];
        left = right = s0 + (s1 - s0) * t;
      }
      else
      {
        const float l0 = pcm[position * 2u], l1 = pcm[next * 2u];
        const float r0 = pcm[position * 2u + 1u], r1 = pcm[next * 2u + 1u];
        left = l0 + (l1 - l0) * t;
        right = r0 + (r1 - r0) * t;
      }
      accumulator[frame * 2u] += left * gainLeft;
      accumulator[frame * 2u + 1u] += right * gainRight;
      const uint32_t before = fraction;
      fraction += stepFraction;
      position += stepWhole + (fraction < before ? 1u : 0u);
      if (position >= end)
      {
        if (!looping)
        {
          ended = true;
          break;
        }
        const uint32_t span = loopEnd - loopStart;
        position = loopStart + (position - end) % span;
      }
    }
    voice->fraction = fraction;
    if (ended || stopping)
    {
      voice->position = ended ? totalFrames - 1u : position;
      voice->state = ended ? NARM_AUDIO_VOICE_ENDED : NARM_AUDIO_VOICE_IDLE;
      voice->applied_left = 0.0f;
      voice->applied_right = 0.0f;
    }
    else
    {
      voice->position = position;
      if (storedState != NARM_AUDIO_VOICE_PLAYING) voice->state = NARM_AUDIO_VOICE_PLAYING;
      voice->applied_left = targetLeft;
      voice->applied_right = targetRight;
    }
  }
}

#endif
