// Host test of the interrupt-free I2S output ring's bookkeeping (audio_ring.h).
// A simulated DMA plays the ring frame by frame and wraps forever; a
// simulated Core 1 polls like audio_core1_poll(), writing numbered frames.
//   g++ -std=c++17 -O2 -I../.. audio_ring_test.cpp -o audio_ring_test && ./audio_ring_test

#include <cstdint>
#include <cstdio>
#include <vector>

#include "audio_ring.h"

namespace
{
constexpr uint32_t kFrames = 2048, kLead = 1024, kBlock = 128;
constexpr uint32_t kMinAhead = 128, kRestart = 256;
int failures = 0, checks = 0;

void check(bool ok, const char *what)
{
  ++checks;
  if (!ok)
  {
    ++failures;
    std::printf("FAIL: %s\n", what);
  }
}

struct Sim
{
  std::vector<uint32_t> words = std::vector<uint32_t>(kFrames * 2u);
  AudioRing ring{};
  uint32_t dmaIndex = 0;          // next frame the DMA reads
  uint32_t nextValue = 1;         // the producer numbers its frames 1, 2, 3...
  bool producing = true;
  bool wasProducing = false;
  uint32_t underruns = 0;
  uint32_t unpaired = 0;          // frames whose right word does not match the left
  std::vector<uint32_t> played;   // left word of every frame the DMA played

  Sim() { audio_ring_reset(ring, words.data(), kFrames); }

  void dma(uint32_t frames)
  {
    for (uint32_t i = 0; i < frames; ++i)
    {
      played.push_back(words[dmaIndex * 2u]);
      if (words[dmaIndex * 2u + 1u] != words[dmaIndex * 2u] * 2u) ++unpaired;
      dmaIndex = (dmaIndex + 1u) & (kFrames - 1u);
    }
  }

  void poll(bool lapPossible = false)
  {
    if (audio_ring_observe(ring, dmaIndex, lapPossible, kMinAhead, kRestart) && wasProducing) ++underruns;
    for (int block = 0; block < 8; ++block)
    {
      if (audio_ring_queued(ring) >= kLead) break;
      if (!producing)
      {
        wasProducing = false;
        break;
      }
      for (uint32_t i = 0; i < kBlock; ++i)
      {
        uint32_t *frame = audio_ring_frame(ring, ring.writeTotal + i);
        frame[0] = nextValue;
        frame[1] = nextValue * 2u;
        ++nextValue;
      }
      wasProducing = true;
      ring.writeTotal += kBlock;
    }
  }
};

// Played values from `from` on: true when the nonzero ones count up by one
// with no gap, repeat or garbage.
bool sequential(const std::vector<uint32_t> &played, size_t from, size_t to, uint32_t *first = nullptr)
{
  uint32_t previous = 0;
  for (size_t i = from; i < to; ++i)
  {
    if (played[i] == 0) return false;
    if (previous && played[i] != previous + 1u) return false;
    if (!previous && first) *first = played[i];
    previous = played[i];
  }
  return true;
}

size_t firstNonzero(const std::vector<uint32_t> &played, size_t from)
{
  while (from < played.size() && played[from] == 0) ++from;
  return from;
}

void steadyPlayback()
{
  Sim sim;
  sim.poll();
  for (int i = 0; i < 2000; ++i)   // irregular polls, 37..173 frames apart, ~70 laps
  {
    sim.dma(37u + (uint32_t)(i * 29) % 137u);
    sim.poll();
  }
  const size_t start = firstNonzero(sim.played, 0);
  check(start == kRestart, "the first frame plays after the restart gap");
  uint32_t first = 0;
  check(sequential(sim.played, start, sim.played.size(), &first), "steady playback is gapless across ring wraps");
  check(first == 1, "playback starts at the first frame written");
  check(sim.underruns == 0, "steady playback counts no underrun");
  check(sim.unpaired == 0, "left and right words stay paired");
  check(audio_ring_queued(sim.ring) >= kLead - 200 && audio_ring_queued(sim.ring) <= kLead + kBlock,
        "the queue holds about the lead");
}

void stallShorterThanRing()
{
  Sim sim;
  sim.poll();
  for (int i = 0; i < 100; ++i) { sim.dma(100); sim.poll(); }
  const size_t before = sim.played.size();
  const uint32_t lastWritten = sim.nextValue - 1u;
  sim.dma(1500);   // Core 1 stalls 31 ms: longer than the lead, shorter than a lap
  // The DMA plays the queued lead, then only silence: no garbage, no repeat.
  size_t i = before;
  while (i < sim.played.size() && sim.played[i] != 0) ++i;
  check(sim.played[i - 1] == lastWritten, "the lead plays out to the last frame written");
  bool silent = true;
  for (; i < sim.played.size(); ++i) silent &= sim.played[i] == 0;
  check(silent, "after the lead, a stall plays silence");
  sim.poll();
  check(sim.underruns == 1, "the stall counts one underrun");
  const size_t resumed = sim.played.size();
  for (int k = 0; k < 50; ++k) { sim.dma(100); sim.poll(); }
  const size_t start = firstNonzero(sim.played, resumed);
  check(start - resumed == kRestart, "output resumes after the restart gap");
  uint32_t first = 0;
  check(sequential(sim.played, start, sim.played.size(), &first) && first == lastWritten + 1u,
        "output resumes with the next frame, gapless");
  check(sim.underruns == 1, "no further underrun after resuming");
}

void stallLongerThanRing()
{
  Sim sim;
  sim.poll();
  for (int i = 0; i < 100; ++i) { sim.dma(100); sim.poll(); }
  const size_t before = sim.played.size();
  sim.dma(5000);   // 104 ms: the DMA laps the ring and replays the stale lead
  bool sawRepeat = false;
  for (size_t i = before + kFrames; i < sim.played.size(); ++i) sawRepeat |= sim.played[i] != 0;
  check(sawRepeat, "a stall longer than the ring replays old audio (known limit)");
  sim.poll(true);
  check(sim.underruns == 1, "the long stall counts one underrun");
  bool cleared = true;
  // Everything the DMA plays before the new write head must be silence.
  const size_t resumed = sim.played.size();
  for (int k = 0; k < 50; ++k) { sim.dma(100); sim.poll(); }
  for (size_t i = resumed; i < resumed + kRestart; ++i) cleared &= sim.played[i] == 0;
  check(cleared, "after a lap the stale ring is cleared");
  check(sequential(sim.played, resumed + kRestart, sim.played.size()), "output resumes gapless after a lap");
}

void idleAndRestart()
{
  Sim sim;
  sim.poll();
  for (int i = 0; i < 50; ++i) { sim.dma(100); sim.poll(); }
  sim.producing = false;
  const uint32_t lastWritten = sim.nextValue - 1u;
  const size_t before = sim.played.size();
  for (int i = 0; i < 200; ++i) { sim.dma(90); sim.poll(); }
  size_t i = before;
  while (i < sim.played.size() && sim.played[i] != 0) ++i;
  check(sim.played[i - 1] == lastWritten, "a finished sound plays its tail");
  bool silent = true;
  for (; i < sim.played.size(); ++i) silent &= sim.played[i] == 0;
  check(silent, "idle output is silence, never stale audio");
  check(sim.underruns == 0, "going idle counts no underrun");
  sim.producing = true;
  const size_t restart = sim.played.size();
  for (int k = 0; k < 50; ++k) { sim.dma(100); sim.poll(); }
  const size_t start = firstNonzero(sim.played, restart);
  check(start - restart <= kRestart, "a new sound starts within the restart gap");
  check(sequential(sim.played, start, sim.played.size()), "the new sound plays gapless");
  check(sim.underruns == 0, "starting again counts no underrun");
}

void nearlyDry()
{
  Sim sim;
  sim.poll();
  for (int i = 0; i < 50; ++i) { sim.dma(100); sim.poll(); }
  sim.dma(audio_ring_queued(sim.ring) - 40u);   // 40 frames left: under kMinAhead
  const uint32_t before = sim.ring.writeTotal;
  sim.poll();
  check(sim.underruns == 1, "a nearly dry queue counts an underrun");
  check(sim.ring.writeTotal - sim.ring.readTotal >= kRestart, "the write head restarts ahead of the DMA");
  check(sim.ring.writeTotal != before, "the write head moved");
}
}

int main()
{
  steadyPlayback();
  stallShorterThanRing();
  stallLongerThanRing();
  idleAndRestart();
  nearlyDry();
  std::printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
  return failures ? 1 : 0;
}
