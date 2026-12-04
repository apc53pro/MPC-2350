#ifndef AUDIO_RING_H
#define AUDIO_RING_H

// Bookkeeping of the interrupt-free I2S output ring (host-testable).
//
// Two DMA channels play the ring forever: the data channel streams every
// word of the ring into the PIO, then chains to a control channel that
// writes the ring's base address back into the data channel and restarts it.
// No CPU interrupt is involved, so the DMA never waits on Core 1.
//
// Core 1 writes mixed frames ahead of the DMA's read position and zeroes the
// frames the DMA has already played. If Core 1 stalls, the DMA plays the
// queued lead and then silence. Only a stall longer than the whole ring
// replays old audio, once per lap.

#include <stdint.h>

// The firmware places the per-block audio path in SRAM by defining AUDIO_HOT
// (audio_runtime.h); host tests build it as ordinary code.
#ifndef AUDIO_HOT
#define AUDIO_HOT(name) name
#endif

// Zeroes words with a plain loop. The volatile store keeps the compiler from
// turning it back into a call to memset, which the firmware keeps in flash.
inline void AUDIO_HOT(audio_zero_words)(uint32_t *words, uint32_t count)
{
  volatile uint32_t *out = words;
  for (uint32_t i = 0; i < count; ++i) out[i] = 0u;
}

struct AudioRing
{
  uint32_t *words;       // frames * 2 words: interleaved left/right I2S words
  uint32_t frames;       // a power of two
  uint32_t readTotal;    // frames the DMA has taken (wraps at 2^32)
  uint32_t writeTotal;   // frames written; the next frame goes here
  uint32_t lastIndex;    // the DMA frame index at the last observation
};

inline void audio_ring_reset(AudioRing &ring, uint32_t *words, uint32_t frames)
{
  ring.words = words;
  ring.frames = frames;
  ring.readTotal = 0;
  ring.writeTotal = 0;
  ring.lastIndex = 0;
  audio_zero_words(words, frames * 2u);
}

// The two words of frame number `total` (counted from the start).
inline uint32_t *AUDIO_HOT(audio_ring_frame)(AudioRing &ring, uint32_t total)
{
  return &ring.words[(total & (ring.frames - 1u)) * 2u];
}

inline void AUDIO_HOT(audio_ring_clear)(AudioRing &ring, uint32_t from, uint32_t count)
{
  const uint32_t first = ring.frames - from;
  if (count <= first)
  {
    audio_zero_words(&ring.words[from * 2u], count * 2u);
    return;
  }
  audio_zero_words(&ring.words[from * 2u], first * 2u);
  audio_zero_words(ring.words, (count - first) * 2u);
}

// Takes the DMA's frame index. `lapPossible` is true when so much time has
// passed since the last observation that the DMA may have gone around the
// whole ring; the index then cannot tell how far it went.
//
// Zeroes what the DMA has played since the last observation (the whole ring
// after a possible lap). When fewer than minAheadFrames remain queued, it
// moves the write head to restartFrames ahead of the DMA and returns true:
// the output ran dry or nearly so. The frames in between are already zero.
inline bool AUDIO_HOT(audio_ring_observe)(AudioRing &ring, uint32_t dmaIndex, bool lapPossible,
                               uint32_t minAheadFrames, uint32_t restartFrames)
{
  const uint32_t mask = ring.frames - 1u;
  dmaIndex &= mask;
  const uint32_t consumed = (dmaIndex - ring.lastIndex) & mask;
  if (lapPossible) audio_zero_words(ring.words, ring.frames * 2u);
  else if (consumed) audio_ring_clear(ring, ring.lastIndex, consumed);
  ring.readTotal += consumed;
  ring.lastIndex = dmaIndex;
  if (!lapPossible && (int32_t)(ring.writeTotal - ring.readTotal) >= (int32_t)minAheadFrames)
    return false;
  ring.writeTotal = ring.readTotal + restartFrames;
  return true;
}

// Frames written but not yet taken by the DMA, as of the last observation.
inline uint32_t AUDIO_HOT(audio_ring_queued)(const AudioRing &ring)
{
  const int32_t queued = (int32_t)(ring.writeTotal - ring.readTotal);
  return queued > 0 ? (uint32_t)queued : 0u;
}

#endif
