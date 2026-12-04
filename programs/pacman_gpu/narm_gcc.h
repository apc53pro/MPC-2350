#include <stdint.h>
#include <stddef.h>
#include "narm.tch"
#ifdef PACMAN_GPU
#include "narm_gpu.tch"
#endif

typedef unsigned uint;
int scatter_chase_phase(void);

// GCC lowers larger state copies to memcpy even in a freestanding build.
typedef unsigned NarmCopyWord __attribute__((may_alias));
void *memcpy(void *restrict dest, const void *restrict src, size_t count) {
    unsigned char *out = dest;
    const unsigned char *in = src;
    if ((((uintptr_t)out | (uintptr_t)in) & 3) == 0) {
        while (count >= sizeof(NarmCopyWord)) {
            *(NarmCopyWord *)out = *(const NarmCopyWord *)in;
            out += sizeof(NarmCopyWord);
            in += sizeof(NarmCopyWord);
            count -= sizeof(NarmCopyWord);
        }
    }
    while (count--) *out++ = *in++;
    return dest;
}

#ifdef PACMAN_GPU
void *memset(void *dest, int value, size_t count) {
    unsigned char *out = dest;
    while (count--) *out++ = (unsigned char)value;
    return dest;
}
#endif

typedef struct NarmContext NarmContext;
typedef int (*NarmSubmit)(NarmContext *, unsigned, const unsigned *, unsigned);

struct NarmApi {
    unsigned header[4];
    NarmSubmit invoke;
    void (*yield)(NarmContext *, unsigned);
    void (*exit)(NarmContext *, int);
};

struct NarmKeyboard {
    unsigned header[2];
    int (*key_down)(NarmContext *, unsigned);
};

#ifdef PACMAN_GPU
struct NarmGpu {
    unsigned header[2];
    NarmSubmit submit;
};
#else
struct NarmVideo {
    unsigned header_and_direct_calls[7];
    NarmSubmit submit;
};
#endif

// Audio interface 2.0 (API 1.20): the program's own voice table.
struct NarmAudio {
    unsigned header[2];
    unsigned (*status)(NarmContext *);
    int (*voices)(NarmContext *, struct NarmAudioVoice *, unsigned);
    unsigned (*underruns)(NarmContext *);
};

struct NarmFile {
    unsigned header[2];
    NarmSubmit submit;
};

struct NarmContext {
    unsigned header[2];
    const struct NarmApi *api;
    unsigned process_and_memory[7];
    volatile unsigned *yield_requested;
    unsigned capabilities[2];
    const struct NarmKeyboard *keyboard;
#ifdef PACMAN_GPU
    const struct NarmGpu *gpu;
#else
    const struct NarmVideo *video;
#endif
    const struct NarmAudio *audio;
    const struct NarmFile *file;
};

_Static_assert(offsetof(struct NarmContext, yield_requested) == 40, "NARM control offset");
_Static_assert(offsetof(struct NarmContext, file) == 64, "NARM file offset");
#ifdef PACMAN_GPU
_Static_assert(offsetof(struct NarmContext, gpu) == 56, "NARM GPU offset");
_Static_assert(offsetof(struct NarmGpu, submit) == 8, "NARM GPU submit offset");
#else
_Static_assert(offsetof(struct NarmVideo, submit) == 28, "NARM video offset");
#endif
_Static_assert(offsetof(struct NarmAudio, voices) == 12, "NARM audio offset");
_Static_assert(sizeof(struct NarmAudioVoice) == 72, "NARM audio voice layout");

register NarmContext *narm_context __asm__("r10");

static inline void pacman_poll(void) {
    if (*narm_context->yield_requested) narm_context->api->yield(narm_context, 0);
}

// Keep the main clock call site distinct from audio polling.
__attribute__((noinline)) unsigned narm_millis(void) {
    return narm_context->api->invoke(narm_context, 1, 0, 0);
}

unsigned narm_micros(void) {
    return narm_context->api->invoke(narm_context, 2, 0, 0);
}

void narm_exit(int status) {
    narm_context->api->exit(narm_context, status);
}

int narm_key_down(unsigned key) {
    return narm_context->keyboard->key_down(narm_context, key);
}

#ifdef PACMAN_GPU
int narm_has_focus(void) {
    return narm_context->api->invoke(narm_context, 9, 0, 0);
}

int narm_poll_system_event(void) {
    return narm_context->api->invoke(narm_context, 12, 0, 0);
}

int narm_sleep_ms(unsigned milliseconds) {
    return narm_context->api->invoke(narm_context, 4, &milliseconds, 1);
}

int narm_gpu_submit(unsigned command, const unsigned *args, unsigned count) {
    return narm_context->gpu->submit(narm_context, command, args, count);
}

int narm_gpu_write_heap(unsigned address, const void *source, unsigned bytes) {
    const unsigned args[] = {address, (uintptr_t)source, bytes};
    return narm_gpu_submit(NARM_GPU_WRITE_HEAP, args, 3);
}

int narm_gpu_back_target(void) {
    return narm_gpu_submit(NARM_GPU_BACK_TARGET, 0, 0);
}

int narm_gpu_frame_ready(void) {
    return narm_gpu_submit(NARM_GPU_FRAME_READY, 0, 0);
}

int narm_gpu_fence(unsigned token) {
    return narm_gpu_submit(NARM_GPU_FENCE, &token, 1);
}

int narm_gpu_present(unsigned target, unsigned token) {
    const unsigned args[] = {target, token};
    return narm_gpu_submit(NARM_GPU_PRESENT, args, 2);
}
#else
static inline int video_submit(unsigned command, const unsigned *args, unsigned count) {
    return narm_context->video->submit(narm_context, command, args, count);
}

int narm_half_present(void) {
    return video_submit(0, 0, 0);
}

int narm_half_clear(unsigned color) {
    return video_submit(1, &color, 1);
}

int narm_half_pixel(unsigned xy, unsigned color) {
    const unsigned args[] = {xy, color};
    return video_submit(2, args, 2);
}

int narm_half_fill_rect(int x, int y, int w, int h, unsigned color) {
    const unsigned args[] = {x, y, w, h, color};
    return video_submit(3, args, 5);
}

int narm_half_blit(int x, int y, int w, int h, const unsigned *texels) {
    const unsigned args[] = {x, y, w, h, (uintptr_t)texels};
    return video_submit(6, args, 5);
}

int narm_half_blit_masked(int x, int y, int w, int h, const unsigned *texels,
                         const unsigned *mask) {
    const unsigned args[] = {x, y, w, h, (uintptr_t)texels, (uintptr_t)mask};
    return video_submit(7, args, 6);
}
#endif

int narm_audio_ready(void) {
    return (narm_context->audio->status(narm_context) & 3) == 3;
}

int narm_audio_voices(struct NarmAudioVoice *table, unsigned count) {
    return narm_context->audio->voices(narm_context, table, count);
}

int narm_file_create(const char *path, unsigned storage) {
    const unsigned args[] = {(uintptr_t)path, storage};
    return narm_context->file->submit(narm_context, 2, args, 2);
}

int narm_file_delete(const char *path, unsigned storage) {
    const unsigned args[] = {(uintptr_t)path, storage};
    return narm_context->file->submit(narm_context, 3, args, 2);
}

int narm_file_write(const char *path, const void *data, unsigned offset, unsigned count,
                    unsigned storage) {
    const unsigned args[] = {(uintptr_t)path, (uintptr_t)data, offset, count, storage};
    return narm_context->file->submit(narm_context, 7, args, 5);
}
