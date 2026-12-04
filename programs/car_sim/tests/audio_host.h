// Host stand-ins for the NARM audio built-ins (narm.tch, audio interface 2.0),
// so host tests and the drive preview compile the game's audio code and the
// SDK's voice helpers (sdk/narm_audio.tch) unchanged. Usable from C and C++.
//
// The voice layout matches narm.tch field for field; only `samples` is a host
// pointer here (64-bit), which host_mix.cpp maps to a 32-bit address for the
// firmware mixer.
#ifndef CS_AUDIO_HOST_H
#define CS_AUDIO_HOST_H

// native_abi.h (included by host_mix.cpp first) declares the same constants.
#ifndef NATIVE_ABI_H
#define NARM_AUDIO_RATE_HZ 48000
#define NARM_AUDIO_MAX_VOICES 64
#define NARM_AUDIO_RUNTIME_READY 1
#define NARM_AUDIO_OUTPUT_READY 2
#define NARM_AUDIO_VOICE_IDLE 0
#define NARM_AUDIO_VOICE_PLAYING 1
#define NARM_AUDIO_VOICE_ENDED 2
#define NARM_AUDIO_VOICE_REJECTED 3
#endif

struct NarmAudioVoice {
    const short *samples;
    unsigned frames;
    unsigned channels;
    unsigned loop_start;
    unsigned loop_end;
    float rate;
    float gain_left;
    float gain_right;
    unsigned start;
    unsigned start_frame;
    unsigned stop;
    unsigned state;
    unsigned position;
    unsigned fraction;
    unsigned seen_start;
    unsigned seen_stop;
    float applied_left;
    float applied_right;
};

#ifndef AUDIO_HOST_STRUCT_ONLY
#define NARM_STORAGE_FLASH 0
#define NARM_STORAGE_SD 1

// The table the program registered last (host_mix_run takes it explicitly).
static struct NarmAudioVoice *audioHostTable;
static unsigned audioHostCount;

static inline int narm_audio_voices(struct NarmAudioVoice *table, unsigned count) {
    if (count > NARM_AUDIO_MAX_VOICES) return -1;
    audioHostTable = count ? table : 0;
    audioHostCount = count;
    return 0;
}
static inline unsigned narm_audio_status(void) { return NARM_AUDIO_RUNTIME_READY | NARM_AUDIO_OUTPUT_READY; }
static inline int narm_audio_ready(void) { return 1; }
static inline unsigned narm_audio_underruns(void) { return 0; }

// File reads: none by default. A program that loads files defines
// AUDIO_HOST_OWN_FILES and provides narm_file_size/narm_file_read itself.
#ifndef AUDIO_HOST_OWN_FILES
static inline int narm_file_size(const char *path, unsigned storage, unsigned *size_out) {
    (void)path; (void)storage; (void)size_out;
    return -1;
}
static inline int narm_file_read(const char *path, void *buffer, unsigned file_offset, unsigned length,
                          unsigned storage) {
    (void)path; (void)buffer; (void)file_offset; (void)length; (void)storage;
    return -1;
}
#endif

#include "../../../sdk/narm_audio.tch"
#endif

#endif
