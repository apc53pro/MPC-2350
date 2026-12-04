#include "audio_runtime.h"

#include <PIOProgram.h>
#include <hardware/clocks.h>
#include <hardware/dma.h>
#include <hardware/pio.h>
#include <hardware/timer.h>
#include <pico/platform.h>
#include <pio_i2s.pio.h>
#include <string.h>

#include "audio_ring.h"

// Core 1 mixes 128-frame blocks (2.67 ms at 48 kHz) of every registered
// voice table into 32-bit I2S words for the PCM5102. It writes them straight
// into an output ring that two DMA channels play forever with no CPU
// interrupt (audio_ring.h). It keeps kMixLeadFrames queued ahead of the DMA,
// so a voice parameter a program writes is heard about 21-24 ms later.
//
// Core 1 also services the keyboard and internal-flash writes. A stall
// longer than the lead plays silence and is counted in
// audio_output_underflow_count(). One longer than the whole ring (42.7 ms)
// also replays the last ring of audio once per lap until Core 1 returns.

namespace
{
constexpr pin_size_t kBclkPin = 6;   // LRCLK is the next pin
constexpr pin_size_t kDataPin = 8;
constexpr uint32_t kI2sBitsPerSample = 32;

constexpr uint16_t kMixBlockFrames = 128;
// The output ring: stereo frames of two 32-bit words, 16 KiB, 42.7 ms.
constexpr uint32_t kRingFrames = 2048;
constexpr uint32_t kMixLeadFrames = 1024;
// With fewer frames queued than this, the write head restarts kRestartFrames
// ahead of the DMA. Both exceed the time to mix one block of 48 voices.
constexpr uint32_t kMinAheadFrames = 128;
constexpr uint32_t kRestartFrames = 256;
// Longer than this between two polls (1536 frames), the DMA may have gone
// around the whole ring.
constexpr uint32_t kLapGuardUs = 32000;
constexpr uint8_t kMaxMixBlocksPerPoll = 8;

struct TableSlot
{
  NativeAudioVoiceV2 *volatile table;   // published last (release), cleared first
  volatile uint32_t count;
  AudioMemoryRange ranges[AUDIO_TABLE_RANGES];
  volatile uint32_t rangeCount;
  volatile uint32_t volumeBits;
  volatile uint32_t paused;
};

TableSlot g_slots[AUDIO_TABLE_SLOTS];

volatile uint32_t g_runtimeReady = 0;
volatile uint32_t g_core1Started = 0;
// Set by Core 1 while it reads any table; Core 0 waits for it to clear
// after unpublishing a table.
volatile uint32_t g_mixBusy = 0;
volatile uint32_t g_outputUnderflows = 0;
volatile uint32_t g_droppedVoices = 0;
bool g_beginFailed = false;
bool g_wasProducing = false;

alignas(4) float g_accumulator[kMixBlockFrames * 2u];
uint32_t g_ringWords[kRingFrames * 2u];
AudioRing g_ring;
// The control channel copies this word into the data channel's read address.
uint32_t g_ringBase = 0;
int g_dataChannel = -1;
int g_controlChannel = -1;
uint32_t g_lastPollUs = 0;

inline float floatFromBits(uint32_t bits)
{
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

inline uint32_t bitsFromFloat(float value)
{
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  return bits;
}

// The float mix (int16 scale) to a 32-bit I2S word. Scaling by 65536 is exact,
// so quiet voices keep more than 16 bits of resolution. Clamping first keeps
// the float-to-int conversion in range.
int32_t AUDIO_HOT(floatToPcm32)(float value)
{
  const float scaled = value * 65536.0f;
  if (!(scaled > -2147483648.0f)) return scaled != scaled ? 0 : INT32_MIN;
  if (scaled >= 2147483648.0f) return INT32_MAX;
  return (int32_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
}

// One block of every registered, unpaused table. Returns false when no voice
// is playing (the output then idles on the I2S library's silence).
bool AUDIO_HOT(mixOutputBlock)()
{
  volatile float *accumulator = g_accumulator;   // a loop, not flash memset
  for (uint32_t i = 0; i < kMixBlockFrames * 2u; ++i) accumulator[i] = 0.0f;
  AudioMixStats stats = {};
  __atomic_store_n(&g_mixBusy, 1u, __ATOMIC_SEQ_CST);
  for (uint8_t slot = 0; slot < AUDIO_TABLE_SLOTS; ++slot)
  {
    TableSlot &entry = g_slots[slot];
    NativeAudioVoiceV2 *table = __atomic_load_n(&entry.table, __ATOMIC_ACQUIRE);
    if (!table || entry.paused) continue;
    // The ranges change only while the table is unpublished and the mixer
    // idle (audio_set_table), so they are read in place.
    audio_mix_table(table, entry.count, entry.ranges, entry.rangeCount, floatFromBits(entry.volumeBits),
                    g_accumulator, kMixBlockFrames, stats);
  }
  __atomic_store_n(&g_mixBusy, 0u, __ATOMIC_SEQ_CST);
  if (stats.dropped) __atomic_add_fetch(&g_droppedVoices, stats.dropped, __ATOMIC_RELAXED);
  if (!stats.produced) return false;
  for (uint32_t i = 0; i < kMixBlockFrames; ++i)
  {
    uint32_t *frame = audio_ring_frame(g_ring, g_ring.writeTotal + i);
    frame[0] = (uint32_t)floatToPcm32(g_accumulator[i * 2u]);
    frame[1] = (uint32_t)floatToPcm32(g_accumulator[i * 2u + 1u]);
  }
  return true;
}

// The ring frame the data channel reads next. At the end of a lap the read
// address is one past the ring for a few cycles, which wraps to frame 0.
uint32_t AUDIO_HOT(dmaFrameIndex)()
{
  const uint32_t address = dma_hw->ch[g_dataChannel].read_addr;
  return ((address - g_ringBase) / (2u * sizeof(uint32_t))) & (kRingFrames - 1u);
}

// Core 0, after unpublishing a table: wait until Core 1 has left any block
// that may still read it.
void waitForMixerIdle()
{
  if (__atomic_load_n(&g_core1Started, __ATOMIC_ACQUIRE) == 0) return;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  while (__atomic_load_n(&g_mixBusy, __ATOMIC_SEQ_CST) != 0) tight_loop_contents();
}
}

bool audio_runtime_init()
{
  if (get_core_num() != 0) return false;
  if (__atomic_load_n(&g_runtimeReady, __ATOMIC_ACQUIRE) != 0) return true;
  for (uint8_t slot = 0; slot < AUDIO_TABLE_SLOTS; ++slot)
  {
    g_slots[slot].table = nullptr;
    g_slots[slot].count = 0;
    g_slots[slot].rangeCount = 0;
    g_slots[slot].volumeBits = bitsFromFloat(AUDIO_TABLE_VOLUME_UNITY);
    g_slots[slot].paused = 0;
  }
  __atomic_store_n(&g_runtimeReady, 1u, __ATOMIC_RELEASE);
  return true;
}

bool AUDIO_HOT(audio_runtime_ready)()
{
  return __atomic_load_n(&g_runtimeReady, __ATOMIC_ACQUIRE) != 0;
}

bool AUDIO_HOT(audio_output_ready)()
{
  return __atomic_load_n(&g_core1Started, __ATOMIC_ACQUIRE) != 0;
}

bool audio_core1_begin()
{
  if (get_core_num() != 1 || !audio_runtime_ready()) return false;
  if (__atomic_load_n(&g_core1Started, __ATOMIC_ACQUIRE) != 0) return true;
  if (g_beginFailed) return false;
  // Setup failures (no free PIO state machine or DMA channel) do not go
  // away, so they are not retried.
  g_beginFailed = true;
  audio_ring_reset(g_ring, g_ringWords, kRingFrames);
  g_ringBase = (uint32_t)(uintptr_t)g_ringWords;

  // The I2S library's output program, driven by our own DMA ring.
  static PIOProgram program(&pio_i2s_out_program);
  PIO pio;
  int sm = 0, offset = 0;
  if (!program.prepare(&pio, &sm, &offset, kBclkPin, kDataPin - kBclkPin + 1)) return false;
  pio_i2s_out_program_init(pio, sm, offset, 0, kDataPin, kBclkPin, kI2sBitsPerSample, 2);
  const float bitClock = (float)AUDIO_OUTPUT_SAMPLE_RATE * kI2sBitsPerSample * 2.0f /* channels */ *
                         2.0f /* edges per bit */;
  pio_sm_set_clkdiv(pio, sm, (float)clock_get_hz(clk_sys) / bitClock);

  g_dataChannel = dma_claim_unused_channel(false);
  g_controlChannel = dma_claim_unused_channel(false);
  if (g_dataChannel < 0 || g_controlChannel < 0)
  {
    if (g_dataChannel >= 0) dma_channel_unclaim(g_dataChannel);
    if (g_controlChannel >= 0) dma_channel_unclaim(g_controlChannel);
    return false;
  }
  // Data: the whole ring into the PIO FIFO, then chain to the control channel.
  dma_channel_config data = dma_channel_get_default_config(g_dataChannel);
  channel_config_set_transfer_data_size(&data, DMA_SIZE_32);
  channel_config_set_read_increment(&data, true);
  channel_config_set_write_increment(&data, false);
  channel_config_set_dreq(&data, pio_get_dreq(pio, sm, true));
  channel_config_set_chain_to(&data, g_controlChannel);
  dma_channel_configure(g_dataChannel, &data, &pio->txf[sm], g_ringWords,
                        kRingFrames * 2u, false);
  // Control: write the ring's base into the data channel's read address
  // through the triggering alias, which restarts it with its full count.
  dma_channel_config control = dma_channel_get_default_config(g_controlChannel);
  channel_config_set_transfer_data_size(&control, DMA_SIZE_32);
  channel_config_set_read_increment(&control, false);
  channel_config_set_write_increment(&control, false);
  dma_channel_configure(g_controlChannel, &control, &dma_hw->ch[g_dataChannel].al3_read_addr_trig,
                        &g_ringBase, 1, false);
  dma_channel_start(g_dataChannel);
  pio_sm_set_enabled(pio, sm, true);

  g_lastPollUs = time_us_32();
  g_beginFailed = false;
  __atomic_store_n(&g_core1Started, 1u, __ATOMIC_RELEASE);
  return true;
}

void AUDIO_HOT(audio_core1_poll)()
{
  if (get_core_num() != 1 || __atomic_load_n(&g_core1Started, __ATOMIC_ACQUIRE) == 0) return;
  const uint32_t now = time_us_32();   // inline timer read, no flash call
  const bool lapPossible = (uint32_t)(now - g_lastPollUs) >= kLapGuardUs;
  g_lastPollUs = now;
  // Zero what the DMA played; restart the write head if the output ran dry.
  if (audio_ring_observe(g_ring, dmaFrameIndex(), lapPossible, kMinAheadFrames, kRestartFrames) &&
      g_wasProducing)
    __atomic_add_fetch(&g_outputUnderflows, 1u, __ATOMIC_RELAXED);
  for (uint8_t block = 0; block < kMaxMixBlocksPerPoll; ++block)
  {
    // Keep only the lead queued: later blocks pick up newer parameters.
    if (audio_ring_queued(g_ring) >= kMixLeadFrames) break;
    if (!mixOutputBlock())
    {
      g_wasProducing = false;
      break;
    }
    g_wasProducing = true;
    g_ring.writeTotal += kMixBlockFrames;
  }
}

void audio_set_table(uint8_t slot, NativeAudioVoiceV2 *table, uint32_t count,
                     const AudioMemoryRange *ranges, uint32_t range_count)
{
  if (slot >= AUDIO_TABLE_SLOTS) return;
  TableSlot &entry = g_slots[slot];
  __atomic_store_n(&entry.table, (NativeAudioVoiceV2 *)nullptr, __ATOMIC_SEQ_CST);
  waitForMixerIdle();
  if (!table || count == 0) return;
  if (count > NARM_AUDIO_MAX_VOICES) count = NARM_AUDIO_MAX_VOICES;
  if (range_count > AUDIO_TABLE_RANGES) range_count = AUDIO_TABLE_RANGES;
  for (uint32_t i = 0; i < range_count; ++i) entry.ranges[i] = ranges[i];
  entry.rangeCount = range_count;
  entry.count = count;
  __atomic_store_n(&entry.table, table, __ATOMIC_RELEASE);
}

void audio_set_table_volume(uint8_t slot, float volume)
{
  if (slot >= AUDIO_TABLE_SLOTS || !(volume >= 0.0f) || volume > 1.0f) return;
  __atomic_store_n(&g_slots[slot].volumeBits, bitsFromFloat(volume), __ATOMIC_RELAXED);
}

void audio_set_table_paused(uint8_t slot, bool paused)
{
  if (slot >= AUDIO_TABLE_SLOTS) return;
  __atomic_store_n(&g_slots[slot].paused, paused ? 1u : 0u, __ATOMIC_RELEASE);
}

uint32_t audio_table_voice_count(uint8_t slot)
{
  if (slot >= AUDIO_TABLE_SLOTS || !__atomic_load_n(&g_slots[slot].table, __ATOMIC_ACQUIRE)) return 0;
  return g_slots[slot].count;
}

uint32_t audio_table_playing(uint8_t slot)
{
  if (slot >= AUDIO_TABLE_SLOTS) return 0;
  const NativeAudioVoiceV2 *table = __atomic_load_n(&g_slots[slot].table, __ATOMIC_ACQUIRE);
  if (!table) return 0;
  uint32_t playing = 0;
  for (uint32_t i = 0; i < g_slots[slot].count; ++i)
    if (((const volatile NativeAudioVoiceV2 *)table)[i].state == NARM_AUDIO_VOICE_PLAYING) ++playing;
  return playing;
}

uint32_t audio_output_underflow_count()
{
  return __atomic_load_n(&g_outputUnderflows, __ATOMIC_RELAXED);
}

uint32_t audio_dropped_voice_count()
{
  return __atomic_load_n(&g_droppedVoices, __ATOMIC_RELAXED);
}
