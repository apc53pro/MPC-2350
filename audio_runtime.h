#ifndef AUDIO_RUNTIME_H
#define AUDIO_RUNTIME_H

// Audio output: a Core-1 mixer that plays the voice tables NARM programs
// register (audio interface 2.0). Each program owns its voices and their
// sample memory; the firmware keeps one small slot per program and no sample
// buffers. See AUDIO_VOICE_TABLE_DESIGN.md and audio_mixer.h.

#include <Arduino.h>
#include <pico/platform.h>
#include <stdint.h>

// Every function of the per-block audio path (mixer, ring bookkeeping and
// output conversion) runs from SRAM, so its speed never depends on the XIP
// cache that flash shares with the NARM program's PSRAM code and data.
#define AUDIO_HOT(name) __not_in_flash_func(name)

#include "audio_mixer.h"

static constexpr uint32_t AUDIO_OUTPUT_SAMPLE_RATE = NARM_AUDIO_RATE_HZ;
// One table slot per NARM process slot (NARM_MAX_PROCESSES).
static constexpr uint8_t AUDIO_TABLE_SLOTS = 4;
// Memory a table's samples may come from: the program's text, data and fast data.
static constexpr uint8_t AUDIO_TABLE_RANGES = 3;
// A program's volume (Alt+F5/F6, AUDIO_VOLUME) scales its whole table.
static constexpr float AUDIO_TABLE_VOLUME_UNITY = 1.0f;

// Call on Core 0 after the terminal and GPU startup have completed.
bool audio_runtime_init();
bool audio_runtime_ready();
bool audio_output_ready();

// Core 1 exclusively owns the I2S output ring (audio_ring.h) and the mixer.
bool audio_core1_begin();
void audio_core1_poll();

// Core 0. Installs a table in a slot (count > 0) or clears the slot
// (count 0). Returns once Core 1 can no longer read the previous table, so
// the caller may then release that memory.
void audio_set_table(uint8_t slot, NativeAudioVoiceV2 *table, uint32_t count,
                     const AudioMemoryRange *ranges, uint32_t range_count);
// The slot's volume, 0..1; changes ramp across one block.
void audio_set_table_volume(uint8_t slot, float volume);
// A paused slot is skipped: its voices keep their positions.
void audio_set_table_paused(uint8_t slot, bool paused);
uint32_t audio_table_voice_count(uint8_t slot);
// Voices whose state is playing. Reads the table, so call it only while the
// owning program's memory is valid.
uint32_t audio_table_playing(uint8_t slot);

// Output blocks the mixer missed while something was playing.
uint32_t audio_output_underflow_count();
// Playing voices skipped because more than NARM_AUDIO_MAX_MIXED_VOICES played.
uint32_t audio_dropped_voice_count();

#endif
