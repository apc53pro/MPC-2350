// Sound on the PC: the firmware's own mixer, whose output goes to a WAV file. The board's emulator uses the mixer too (tools/board_emu.py).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#define _Static_assert static_assert
#define _Noreturn [[noreturn]]
extern "C" {
#include "plat.h"
}
static const uint8_t *memory;               // what lies at the address memory_at
static uint32_t memory_at;
#define AUDIO_MIXER_POINTER(address) ((const int16_t *)(memory + (int32_t)((address) - memory_at)))
#include "../../../audio_mixer.h"
static_assert(sizeof(Voice) == sizeof(NativeAudioVoiceV2) && NARM_AUDIO_RATE_HZ == SOUND_HZ, "Voice");

enum { BLOCK = 128 };
// Mixes 128 frames at a time. The mixer accepts sounds from begin to end; those it plays lie in bytes, which stands for the address at.
extern "C" __declspec(dllexport) void mixer_run(Voice *voices, uint32_t count, const uint8_t *bytes, uint32_t at, uint32_t begin, uint32_t end, uint32_t blocks, float *out) {
    const AudioMemoryRange range = {begin, end};
    memory = bytes; memory_at = at;
    for (; blocks--; out += 2 * BLOCK) {
        AudioMixStats stats = {};
        std::fill(out, out + 2 * BLOCK, 0.0f);
        audio_mix_table(reinterpret_cast<NativeAudioVoiceV2 *>(voices), count, &range, 1, 1.0f, out, BLOCK, stats);
    }
}

#ifndef MIXER_ONLY
extern "C" { const char *plat_sound_file; }
static FILE *file;
static Voice voices[RINGS];
alignas(8) static uint8_t rings[RINGS * RING_BYTES];
static uint64_t real, now;                  // the time outside when it was asked for last; that of the sounds
static uint64_t mixed;
static const uint32_t RINGS_AT = 0x10000000, BEFORE = 7u << 20;

static void header(uint32_t bytes) {
    const uint32_t words[11] = {0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 1 | 2 << 16, SOUND_HZ, SOUND_HZ * 4, 4 | 16 << 16, 0x61746164, bytes};
    fseek(file, 0, SEEK_SET);
    fwrite(words, 1, sizeof words, file);
    fseek(file, 0, SEEK_END);
}
extern "C" bool plat_sound_open(SoundDevice *d) {
    if (!plat_sound_file || file || !(file = fopen(plat_sound_file, "wb"))) return false;
    header(0);
    real = plat_nanos();
    *d = {voices, rings, RINGS_AT, BEFORE};
    return true;
}
// A busy PC must not make holes in the sounds: of a longer time without a look, the sounds see 20 ms.
extern "C" uint64_t plat_sound_time(void) {
    const uint64_t t = plat_nanos();
    now += std::min<uint64_t>(t - real, 20000000);
    real = t;
    float out[2 * BLOCK * 8];
    int16_t pcm[2 * BLOCK * 8];
    while (file) {
        const uint32_t blocks = (uint32_t)std::min<uint64_t>(8, (now * 6 / 125000 - mixed) / BLOCK);     // 48 frames in a million nanoseconds
        if (!blocks) break;
        mixer_run(voices, RINGS, rings, RINGS_AT, RINGS_AT - BEFORE, RINGS_AT + sizeof rings, blocks, out);
        for (uint32_t i = 0; i < 2 * BLOCK * blocks; ++i) pcm[i] = (int16_t)std::lround(std::clamp(out[i], -32768.0f, 32767.0f));
        fwrite(pcm, 4, BLOCK * blocks, file);
        mixed += BLOCK * blocks;
    }
    return now;
}
extern "C" void plat_sound_close(void) {
    if (!file) return;
    plat_sound_time();
    header((uint32_t)(mixed * 4));
    fclose(file);
    file = nullptr;
}
#endif
