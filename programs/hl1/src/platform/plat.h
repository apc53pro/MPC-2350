// Everything the program asks of the machine. plat_narm.c runs on the board,
// plat_pc.c in the PC tests.
#ifndef HL_PLAT_H
#define HL_PLAT_H
#include <stdint.h>

#define HL_HOT __attribute__((section(".hot"), noinline))
// Zero-filled variables in on-chip memory, about 100 times faster to reach at random than the rest.
// They must not be static: only the global offset table knows where they are.
#ifdef __arm__
#define HL_FAST __attribute__((section(".bss.fast")))
#else
#define HL_FAST
#endif

enum { KEY_A = 0x04, KEY_D = 0x07, KEY_E = 0x08, KEY_F = 0x09, KEY_L = 0x0f, KEY_Q = 0x14, KEY_R = 0x15, KEY_S = 0x16,
       KEY_V = 0x19, KEY_W = 0x1a, KEY_1 = 0x1e, KEY_ENTER = 0x28, KEY_ESCAPE = 0x29, KEY_TAB = 0x2b, KEY_SPACE = 0x2c, KEY_F1 = 0x3a,
       KEY_F6 = 0x3f, KEY_F7 = 0x40, KEY_ARROW_RIGHT = 0x4f, KEY_ARROW_LEFT, KEY_ARROW_DOWN, KEY_ARROW_UP, KEY_CTRL = 0xe0, KEY_SHIFT = 0xe1 };
enum { MOUSE_LEFT = 1, MOUSE_RIGHT = 2, MOUSE_MIDDLE = 4 };
enum { GPU_WRITE = 3, GPU_PASS = 4, GPU_COPY = 5, GPU_FENCE = 6, GPU_PRESENT = 7,
       GPU_BACK = 0x100, GPU_PRESENT_BEGIN = 0x109, GPU_PRESENT_END = 0x10a, GPU_WRITE_DURING_PASS = 0x10b };
enum { FILE_NOT_FOUND = -3 };       // the firmware's code
enum { FOCUS_NONE, FOCUS_LOST, FOCUS_GAINED };

uint32_t plat_micros(void);
int  plat_file_size(const char *path, uint32_t *size);                        // 0, FILE_NOT_FOUND or another negative code
int  plat_file_read(const char *path, void *to, uint32_t at, uint32_t bytes);  // 0 only if all were read
int  plat_file_write(const char *path, const void *from, uint32_t at, uint32_t bytes);  // at 0 starts a new file
int  plat_file_change(const char *path, const void *from, uint32_t at, uint32_t bytes); // writes into a file that is there
void plat_file_remove(const char *path);
int  plat_key(unsigned hid);
void plat_mouse(int *dx, int *dy, int *wheel);  // movement since the last call
unsigned plat_mouse_buttons(void);              // held now
void plat_mouse_capture(int on);
int  plat_focus_event(void);
int  plat_gpu(unsigned command, const uint32_t *args, unsigned words);         // negative on failure
int  plat_upload(uint32_t address, const void *from, uint32_t bytes);          // any size, multiple of 4
int  plat_upload_during_pass(uint32_t address, const void *from, uint32_t bytes);   // to memory that the pass being drawn does not use
// A voice of the firmware's mixer, which runs on the other processor and reads these at any time.
typedef struct {
    uint32_t samples, frames, channels, loop_start, loop_end;       // the address of 16-bit samples; loop_end 0: play once
    float rate, left, right;                    // samples per output sample (48 kHz); loudness of each side
    uint32_t start, start_frame, stop;          // add 1 to start or stop
    uint32_t state, position, fraction, seen_start, seen_stop;      // from here on written by the mixer
    float applied_left, applied_right;
} PlatVoice;
int  plat_audio(volatile PlatVoice *voices, unsigned count);        // hands over the table once. Negative: no sound
void plat_sleep(unsigned ms);
void plat_exit(int status);
#endif
