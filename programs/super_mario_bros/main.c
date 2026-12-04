#include <stdint.h>
#include <stddef.h>

typedef struct NarmContext NarmContext;
typedef int (*Submit)(NarmContext *, uint32_t, const uint32_t *, uint32_t);

/* One voice of a program-owned table (audio interface 2.0, API 1.20). The
   firmware's Core-1 mixer reads it every 2.67 ms; the last seven words are
   the mixer's. */
typedef struct {
    const int16_t *samples;
    uint32_t frames, channels, loop_start, loop_end;
    float rate, gain_left, gain_right;
    uint32_t start, start_frame, stop;
    uint32_t state, position, fraction, seen_start, seen_stop;
    float applied_left, applied_right;
} NarmAudioVoice;
_Static_assert(sizeof(NarmAudioVoice) == 72, "NARM audio voice layout");

struct NarmContext {
    uint32_t header[2];
    const struct NarmSystem {
        uint32_t header[4];
        Submit invoke;
        void (*yield)(NarmContext *, uint32_t);
        void (*exit)(NarmContext *, int);
    } *system;
    uint32_t process[7];
    const volatile uint32_t *control;
    uint32_t capabilities[2];
    const struct NarmKeyboard {
        uint32_t header[2];
        int (*down)(NarmContext *, uint32_t);
    } *keyboard;
    const struct NarmGpu {
        uint32_t header[2];
        Submit submit;
    } *gpu;
    const struct NarmAudio {
        uint32_t header[2];
        uint32_t (*status)(NarmContext *);
        int (*voices)(NarmContext *, volatile NarmAudioVoice *, uint32_t);
        uint32_t (*underruns)(NarmContext *);
    } *audio;
};

_Static_assert(offsetof(NarmContext, control) == 40 && offsetof(NarmContext, gpu) == 56 &&
               offsetof(NarmContext, audio) == 60, "NARM context layout");
register NarmContext *ctx __asm__("r10");

static inline int service(unsigned cmd, const uint32_t *args, unsigned n) {
    return ctx->system->invoke(ctx, cmd, args, n);
}

static inline int gpu_call(unsigned cmd, const uint32_t *args, unsigned n) {
    return ctx->gpu->submit(ctx, cmd, args, n);
}

void *memset(void *dst, int value, size_t n) {
    uint8_t *out = dst;
    while (n--) *out++ = value;
    return dst;
}

void *memcpy(void *restrict dst, const void *restrict src, size_t n) {
    uint8_t *out = dst;
    const uint8_t *in = src;
    while (n--) *out++ = *in++;
    return dst;
}

#include "game.c"
#include "audio.c"
#include "pcm.c"
#include "video.c"

enum { FRAME_US = 16639, VIDEO_SLICE_US = 2500 };
static unsigned pcm_fraction;

static void audio_frame(void) {
    pcm_fraction += FRAME_US * (AUDIO_RATE / 1000);
    unsigned samples = pcm_fraction / 1000;
    pcm_fraction -= samples * 1000;
    pcm_produce(samples);
}

static inline unsigned pressed(unsigned key) {
    return ctx->keyboard->down(ctx, key) > 0;
}

static unsigned player_one(void) {
    return (pressed(0x1d) || pressed(0x2c)) |             // Z or Space
           (pressed(0x1b) << 1) | (pressed(0x2b) << 2) | // X, Tab
           (pressed(0x28) << 3) |                         // Enter
           (pressed(0x52) << 4) | (pressed(0x51) << 5) |
           (pressed(0x50) << 6) | (pressed(0x4f) << 7);
}

static unsigned player_two(void) {
    return pressed(0x16) | (pressed(0x04) << 1) |       // S, A
           (pressed(0x08) << 2) | (pressed(0x15) << 3) | // E, R
           (pressed(0x0c) << 4) | (pressed(0x0e) << 5) | // I, K
           (pressed(0x0d) << 6) | (pressed(0x0f) << 7);  // J, L
}

int main(void) {
    int error = game_code(0);
    if (error) return error;
    video_init();
    uint32_t deadline = 0;
    int focused = 0, redraw = 1;
    const uint32_t one_ms = 1;
    for (;;) {
        unsigned control = *ctx->control;
        if (control & 2) return 0;
        if (control & 1) ctx->system->yield(ctx, 0);
        int event;
        while ((event = service(12, 0, 0)) > 0) {
            if (event == 3) return 0;
            if (event == 2) { focused = 0; video_invalidate(); }
        }
        if (!focused) {
            if (service(9, 0, 0) <= 0) { service(4, &one_ms, 1); continue; }
            focused = 1;
            deadline = service(2, 0, 0);
            audio_poll_at = deadline;
        }
        if (pressed(0x29)) return 0;
        uint32_t now = service(2, 0, 0);
        pcm_service(now);
        for (unsigned step = 0; step < 3 && (int32_t)(now - deadline) >= 0; ++step) {
            if ((uint32_t)(now - deadline) >= 8 * FRAME_US) deadline = now;
            deadline += pcm_frame_period(FRAME_US);
            error = game_frame(player_one(), player_two());
            if (error) return error;
            audio_frame();
            redraw = 1;
        }
        if ((redraw || gpu_pending) && video_service() && redraw) {
            now = service(2, 0, 0);
            int32_t time_left = deadline - now;
            if (time_left > 600) {
                unsigned slice = time_left < VIDEO_SLICE_US + 400 ? time_left - 400 : VIDEO_SLICE_US;
                if (video_frame(now + slice)) redraw = 0;
            }
        }
        if (gpu_fault) {
            if (gpu_fault != -4) return gpu_fault;
            gpu_fault = 0;
            focused = 0;
            video_invalidate();
        }
        service(4, &one_ms, 1);
    }
}
