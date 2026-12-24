// The board's side of plat.h: calls into the MPC-2350 firmware.
#include "plat.h"
#include <stddef.h>

typedef struct Context Context;
typedef int (*Submit)(Context *, unsigned, const uint32_t *, unsigned);
typedef struct {
    uint32_t header[4];
    Submit invoke;
    void (*yield)(Context *, unsigned);
    void (*exit)(Context *, int);
    const void *(*get_interface)(Context *, unsigned, unsigned, unsigned);
} Api;
typedef struct { uint32_t header[2]; int (*key_down)(Context *, unsigned); } Keyboard;
typedef struct { uint32_t header[2]; Submit submit; } Device;
typedef struct {
    uint32_t header[2];
    int (*state)(Context *, void *);
    int (*poll)(Context *, void *);
    int (*motion)(Context *, int *);
    int (*cursor)(Context *, unsigned);
    int (*relative)(Context *, unsigned);
} Mouse;
typedef struct {
    uint32_t header[2];
    unsigned (*status)(Context *);
    int (*voices)(Context *, volatile PlatVoice *, unsigned);
} Audio;
struct Context {
    uint32_t header[2];
    const Api *api;
    uint32_t memory[7];
    volatile uint32_t *yield_requested;
    uint32_t capabilities[2];
    const Keyboard *keyboard;
    const Device *gpu;
    const Audio *audio;
    const Device *file;
};
_Static_assert(offsetof(Context, yield_requested) == 40 && offsetof(Context, gpu) == 56 &&
               offsetof(Context, file) == 64, "firmware context layout");

register Context *context __asm__("r10");

enum { SERVICE_MICROS = 2, SERVICE_SLEEP = 4, SERVICE_EVENT = 12, MOUSE_INTERFACE = 0x101 };
enum { FILE_CREATE = 2, FILE_REMOVE = 3, FILE_SIZE = 5, FILE_READ = 6, FILE_WRITE = 7, SD_CARD = 1 };

uint32_t plat_micros(void) { return (uint32_t)context->api->invoke(context, SERVICE_MICROS, 0, 0); }
void plat_sleep(unsigned ms) { uint32_t a = ms; context->api->invoke(context, SERVICE_SLEEP, &a, 1); }
void plat_exit(int status) { context->api->exit(context, status); }
int plat_key(unsigned hid) { return context->keyboard->key_down(context, hid) > 0; }

int plat_file_size(const char *path, uint32_t *size) {
    uint32_t a[3] = {(uint32_t)path, SD_CARD, (uint32_t)size};
    return context->file->submit(context, FILE_SIZE, a, 3);
}

int plat_file_read(const char *path, void *to, uint32_t at, uint32_t bytes) {
    uint32_t a[5] = {(uint32_t)path, (uint32_t)to, at, bytes, SD_CARD};
    return context->file->submit(context, FILE_READ, a, 5) == (int)bytes ? 0 : -1;
}

int plat_file_write(const char *path, const void *from, uint32_t at, uint32_t bytes) {
    uint32_t a[5] = {(uint32_t)path, SD_CARD};
    if (at == 0) {
        context->file->submit(context, FILE_REMOVE, a, 2);
        if (context->file->submit(context, FILE_CREATE, a, 2) != 1) return -1;
    }
    return plat_file_change(path, from, at, bytes);
}

int plat_file_change(const char *path, const void *from, uint32_t at, uint32_t bytes) {
    uint32_t a[5] = {(uint32_t)path, (uint32_t)from, at, bytes, SD_CARD};
    return !bytes || context->file->submit(context, FILE_WRITE, a, 5) == (int)bytes ? 0 : -1;
}

void plat_file_remove(const char *path) {
    uint32_t a[2] = {(uint32_t)path, SD_CARD};
    context->file->submit(context, FILE_REMOVE, a, 2);
}

int plat_audio(volatile PlatVoice *voices, unsigned count) {
    return context->audio ? context->audio->voices(context, voices, count) : -1;
}

static const Mouse *mouse(void) {
    return context->api->get_interface(context, MOUSE_INTERFACE, 1, 0);
}

void plat_mouse_capture(int on) {
    const Mouse *m = mouse();
    if (m) m->relative(context, (unsigned)on);
}

unsigned plat_mouse_buttons(void) {
    struct { int32_t x, y; uint32_t buttons, flags; } now = {0};
    const Mouse *m = mouse();
    return m && m->state(context, &now) >= 0 ? now.buttons : 0;
}

void plat_mouse(int *dx, int *dy, int *wheel) {
    int motion[3] = {0, 0, 0};
    const Mouse *m = mouse();
    if (m && m->motion(context, motion) < 0) motion[0] = motion[1] = motion[2] = 0;
    *dx = motion[0];
    *dy = motion[1];
    *wheel = motion[2];
}

int plat_focus_event(void) {
    int event = context->api->invoke(context, SERVICE_EVENT, 0, 0);
    return event == 1 ? FOCUS_GAINED : event == 2 ? FOCUS_LOST : FOCUS_NONE;
}

int plat_gpu(unsigned command, const uint32_t *args, unsigned words) {
    return context->gpu->submit(context, command, args, words);
}

static int upload(unsigned command, uint32_t address, const void *from, uint32_t bytes) {
    const uint8_t *p = from;
    while (bytes) {
        uint32_t part = bytes < 956 ? bytes : 956, a[3] = {address, (uint32_t)p, part};
        if (plat_gpu(command, a, 3) < 0) return -1;
        address += part; p += part; bytes -= part;
    }
    return 0;
}
int plat_upload(uint32_t address, const void *from, uint32_t bytes) { return upload(GPU_WRITE, address, from, bytes); }
int plat_upload_during_pass(uint32_t address, const void *from, uint32_t bytes) { return upload(GPU_WRITE_DURING_PASS, address, from, bytes); }
