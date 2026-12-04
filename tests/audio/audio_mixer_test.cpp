// Host test of the voice-table mixer core (audio_mixer.h), the same code the
// firmware runs on Core 1 for every registered voice table.
//
//   g++ -std=c++17 -O2 -I../.. audio_mixer_test.cpp -o audio_mixer_test && ./audio_mixer_test
//
// Descriptors hold 32-bit program addresses. Here those are offsets into one
// "program memory" buffer, mapped by AUDIO_MIXER_POINTER.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static uint8_t g_memory[1 << 20];
#define AUDIO_MIXER_POINTER(address) ((const int16_t *)(g_memory + (address)))
#include "audio_mixer.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                           \
  do {                                                                        \
    ++checks;                                                                 \
    if (!(cond)) {                                                            \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
      ++failures;                                                             \
    }                                                                         \
  } while (0)

static constexpr uint32_t kBlock = 128;
// The program owns [0, 512 KiB) of g_memory; above that is "someone else's".
static const AudioMemoryRange kProgram = {0u, 512u * 1024u};

static int16_t *samples_at(uint32_t address) { return (int16_t *)(g_memory + address); }

static void start(NativeAudioVoiceV2 &v, uint32_t address, uint32_t frames, uint32_t channels,
                  float rate, float gl, float gr, uint32_t loop_start = 0, uint32_t loop_end = 0,
                  uint32_t start_frame = 0) {
  v.samples = address;
  v.frames = frames;
  v.channels = channels;
  v.loop_start = loop_start;
  v.loop_end = loop_end;
  v.rate = rate;
  v.gain_left = gl;
  v.gain_right = gr;
  v.start_frame = start_frame;
  v.start += 1;
}

static AudioMixStats mix(NativeAudioVoiceV2 *table, uint32_t count, std::vector<float> &out,
                         float volume = 1.0f, AudioMixStats stats = {}) {
  out.assign(kBlock * 2, 0.0f);
  audio_mix_table(table, count, &kProgram, 1, volume, out.data(), kBlock, stats);
  return stats;
}

static bool near(float a, float b, float tolerance = 0.01f) { return std::fabs(a - b) <= tolerance; }

int main() {
  std::vector<float> out;

  // 1. A constant mono sound: fades in over the first block, then exact.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 1000; ++i) samples_at(0)[i] = 8000;
    start(v[0], 0, 1000, 1, 1.0f, 1.0f, 0.5f);
    AudioMixStats s = mix(v, 1, out);
    CHECK(s.produced && s.mixed == 1);
    CHECK(v[0].seen_start == v[0].start && v[0].state == NARM_AUDIO_VOICE_PLAYING);
    CHECK(near(out[0], 8000.0f / kBlock));                       // first frame of the ramp
    CHECK(near(out[(kBlock - 1) * 2], 8000.0f));                 // ramp reaches the target
    mix(v, 1, out);
    CHECK(near(out[0], 8000.0f) && near(out[1], 4000.0f));       // left 1.0, right 0.5
    CHECK(v[0].position == 256);
  }

  // 2. Rate 0.5 interpolates halfway between samples.
  {
    NativeAudioVoiceV2 v[1] = {};
    int16_t *ramp = samples_at(4096);
    for (int i = 0; i < 1000; ++i) ramp[i] = (int16_t)(i * 10);
    start(v[0], 4096, 1000, 1, 0.5f, 1.0f, 1.0f);
    mix(v, 1, out);
    mix(v, 1, out);                                              // second block: full gain
    CHECK(v[0].position == 128);
    // Frame 0 of block 2 is source frame 64.0, frame 1 is 64.5.
    CHECK(near(out[0], 640.0f) && near(out[2], 645.0f));
  }

  // 3. A one-shot ends inside a block: silence after its last frame.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 100; ++i) samples_at(8192)[i] = 1000;
    start(v[0], 8192, 100, 1, 1.0f, 1.0f, 1.0f);
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_ENDED);
    CHECK(v[0].position == 99);
    CHECK(out[2 * 99] != 0.0f && out[2 * 100] == 0.0f && out[2 * 127] == 0.0f);
    AudioMixStats s = mix(v, 1, out);
    CHECK(!s.produced);                                          // ended voices are skipped
  }

  // 4. A loop wraps, including steps longer than one frame.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 48; ++i) samples_at(12288)[i] = (int16_t)(i < 24 ? 5000 : -5000);
    start(v[0], 12288, 48, 1, 1.0f, 1.0f, 1.0f, 0, 48);
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_PLAYING && v[0].position == 128 % 48);
    v[0].rate = 3.0f;                                            // a live pitch change
    mix(v, 1, out);
    CHECK(v[0].position == (128 % 48 + 3 * 128) % 48);
    // Loop inside the sound: frames [10, 20).
    start(v[0], 12288, 48, 1, 1.0f, 1.0f, 1.0f, 10, 20, 15);
    mix(v, 1, out);
    CHECK(v[0].position >= 10 && v[0].position < 20);
    CHECK(v[0].position == 10 + (15 - 10 + 128) % 10);
  }

  // 5. Live gain changes ramp linearly across one block.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 4000; ++i) samples_at(16384)[i] = 10000;
    start(v[0], 16384, 4000, 1, 1.0f, 1.0f, 1.0f);
    mix(v, 1, out);
    v[0].gain_left = 0.0f;
    mix(v, 1, out);
    CHECK(near(out[0], 10000.0f * (1.0f - 1.0f / kBlock), 0.5f));
    CHECK(near(out[2 * 63], 10000.0f * (1.0f - 64.0f / kBlock), 0.5f));
    CHECK(near(out[2 * 127], 0.0f, 0.5f));
    CHECK(near(out[1], 10000.0f));                               // right unchanged
    // NaN and negative gains are silence, gains above 4 are clamped.
    v[0].gain_left = NAN;
    v[0].gain_right = 100.0f;
    mix(v, 1, out);
    mix(v, 1, out);
    CHECK(out[0] == 0.0f && near(out[1], 40000.0f));
  }

  // 6. Stop fades out over one block and acknowledges; restart resets.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 4000; ++i) samples_at(32768)[i] = 6000;
    start(v[0], 32768, 4000, 1, 1.0f, 1.0f, 1.0f);
    mix(v, 1, out);
    mix(v, 1, out);
    v[0].stop += 1;
    mix(v, 1, out);
    CHECK(v[0].seen_stop == v[0].stop && v[0].state == NARM_AUDIO_VOICE_IDLE);
    CHECK(near(out[0], 6000.0f * (1.0f - 1.0f / kBlock), 1.0f) && near(out[2 * 127], 0.0f, 1.0f));
    AudioMixStats s = mix(v, 1, out);
    CHECK(!s.produced);
    start(v[0], 32768, 4000, 1, 1.0f, 1.0f, 1.0f, 0, 0, 1234);
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_PLAYING && v[0].position == 1234 + kBlock);
  }

  // 7. Bad descriptors are rejected and read nothing.
  {
    NativeAudioVoiceV2 v[1] = {};
    const uint32_t outside = 600u * 1024u;                       // beyond the program
    start(v[0], outside, 100, 1, 1.0f, 1.0f, 1.0f);
    AudioMixStats s = mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED && !s.produced);
    start(v[0], 512u * 1024u - 100u, 100, 1, 1.0f, 1.0f, 1.0f);  // runs past the end
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0xfffffff0u, 100, 1, 1.0f, 1.0f, 1.0f);          // address wraps
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 1, 100, 1, 1.0f, 1.0f, 1.0f);                    // misaligned
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 3, 1.0f, 1.0f, 1.0f);                    // 3 channels
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 1, 1.0f, 1.0f, 1.0f, 50, 40);            // empty loop
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 1, 1.0f, 1.0f, 1.0f, 0, 200);            // loop past the end
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 1, 9.0f, 1.0f, 1.0f);                    // rate above 8
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 1, NAN, 1.0f, 1.0f);
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    start(v[0], 0, 100, 1, 1.0f, 1.0f, 1.0f, 0, 0, 100);         // start past the end
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
    // A playing voice whose program moves its samples out of range mid-play.
    start(v[0], 0, 100, 1, 0.1f, 1.0f, 1.0f, 0, 100);
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_PLAYING);
    v[0].samples = outside;
    mix(v, 1, out);
    CHECK(v[0].state == NARM_AUDIO_VOICE_REJECTED);
  }

  // 8. Stereo keeps its channels apart; two voices sum; volume scales both.
  {
    NativeAudioVoiceV2 v[2] = {};
    int16_t *stereo = samples_at(65536);
    for (int i = 0; i < 1000; ++i) { stereo[2 * i] = 1000; stereo[2 * i + 1] = -2000; }
    for (int i = 0; i < 1000; ++i) samples_at(73728)[i] = 300;
    start(v[0], 65536, 1000, 2, 1.0f, 1.0f, 1.0f);
    start(v[1], 73728, 1000, 1, 1.0f, 1.0f, 1.0f);
    mix(v, 2, out, 0.5f);
    mix(v, 2, out, 0.5f);
    CHECK(near(out[0], (1000.0f + 300.0f) * 0.5f) && near(out[1], (-2000.0f + 300.0f) * 0.5f));
  }

  // 9. The mixed-voice cap counts over tables and reports the rest.
  {
    static NativeAudioVoiceV2 v[64];
    std::memset(v, 0, sizeof(v));
    for (int i = 0; i < 1000; ++i) samples_at(98304)[i] = 10;
    for (int i = 0; i < 64; ++i) start(v[i], 98304, 1000, 1, 1.0f, 1.0f, 1.0f, 0, 1000);
    AudioMixStats s = mix(v, 30, out);                           // first table: 30
    s = mix(&v[30], 34, out, 1.0f, s);                           // second table: 34 more
    CHECK(s.mixed == NARM_AUDIO_MAX_MIXED_VOICES);
    CHECK(s.dropped == 64 - NARM_AUDIO_MAX_MIXED_VOICES);
    CHECK(v[63].state == NARM_AUDIO_VOICE_PLAYING && v[63].position == 0);   // waits in place
    // More than the per-table maximum is ignored past NARM_AUDIO_MAX_VOICES.
    AudioMixStats t = mix(v, 1000, out);
    CHECK(t.mixed + t.dropped == 64);
  }

  // 10. Rate 0 holds still (used to pause), and a silent hold produces output.
  {
    NativeAudioVoiceV2 v[1] = {};
    for (int i = 0; i < 1000; ++i) samples_at(131072)[i] = (int16_t)i;
    start(v[0], 131072, 1000, 1, 1.0f, 0.0f, 0.0f, 0, 0, 500);
    mix(v, 1, out);
    v[0].rate = 0.0f;
    uint32_t held = v[0].position;
    mix(v, 1, out);
    CHECK(v[0].position == held && v[0].state == NARM_AUDIO_VOICE_PLAYING);
  }

  std::printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
  return failures ? 1 : 0;
}
