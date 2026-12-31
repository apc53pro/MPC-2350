// Everything the VM asks of the machine. plat_pc.c runs on the PC.
#ifndef PLAT_H
#define PLAT_H
#include <stdbool.h>
#include <stdint.h>

void plat_start(void);
void *plat_ram(uint32_t bytes);             // zeroed, aligned to 8 bytes, never given back
void *plat_fast_ram(uint32_t bytes);        // the same in the fastest memory; NULL if there is not enough
bool plat_stack_low(void);                   // too little is left of the C stack to load classes above the ones being loaded
_Noreturn void plat_exit(int status);
void plat_out(int stream, const void *bytes, uint32_t count);      // 1: output, 2: errors
int32_t plat_in(void *bytes, uint32_t count);                      // from the keyboard; 0 at the end; -1: nothing typed yet
uint32_t plat_in_ready(void);               // bytes that plat_in would give at once
uint64_t plat_nanos(void);                  // since some fixed point
int64_t plat_millis(void);                  // since 1970
void plat_sleep(uint64_t nanos);
void plat_poll(void);                       // called every few milliseconds

typedef struct { int fd; uint64_t size; const char *path; int32_t handle; uint32_t mark, saved; } PlatFile;    // handle, mark, saved: the board's swap file
bool plat_open(PlatFile *, const char *path, bool write);          // write: made empty, and deleted when the program ends. The path must stay
enum { SWAP_START = 32768 };                 // the swap file's first bytes belong to plat_open_swap
bool plat_open_swap(PlatFile *, const char *path, uint32_t *room);  // for writing, as above; new places should be written in order. room: SWAP_START bytes to work in
uint32_t plat_ram_left(void);                 // what plat_ram can still give, in bytes
void plat_swap_text(const PlatFile *, char *to, uint32_t size);    // how it lies on the card, for -Xstats
bool plat_read(PlatFile *, uint64_t at, void *to, uint32_t bytes); // true only if all were read
bool plat_write(PlatFile *, uint64_t at, const void *from, uint32_t bytes);
void plat_close(PlatFile *);
bool plat_is_folder(const char *path);
const char *plat_error(void);

// Files by path, for Java programs. The paths are absolute and shorter than PATH_BYTES. Results: 0 or an error number of files.h.
enum { PATH_BYTES = 256 };
typedef enum { PATH_NONE, PATH_FILE, PATH_FOLDER } PathKind;
int      plat_path(const char *path, PathKind *kind, uint32_t *size);      // PATH_NONE is no error
int32_t  plat_read_at(const char *path, uint32_t at, void *to, uint32_t bytes);          // bytes read, or minus the error
int      plat_write_at(const char *path, uint32_t at, const void *from, uint32_t bytes); // all of them; at: at most the size
int      plat_create(const char *path);                                    // empty, also if it exists
int      plat_remove(const char *path);
int      plat_make_folder(const char *path);
int      plat_remove_folder(const char *path);                             // only if empty
int      plat_rename(const char *from, const char *to);                    // to must not exist
int32_t  plat_entry(const char *folder, uint32_t index, char *name, uint32_t size);      // 1; 0 after the last; minus the error
// The GPU, by the firmware's numbers; its protocol is in the GPU project's GPU_CONTROL.md. The results: 0 or more is success.
enum { GPU_WRITE = 3, GPU_PASS = 4, GPU_COPY = 5, GPU_FENCE = 6, GPU_PRESENT = 7, GPU_READ = 8, GPU_BACK = 0x100, GPU_STATISTICS = 0x200, GPU_LOSE = 0x201 };
int      plat_gpu(unsigned command, const uint32_t *args, unsigned words);
int      plat_gpu_write(uint32_t at, const void *from, uint32_t bytes);    // 1 to 956; after the pass that is being drawn
int      plat_gpu_read(uint32_t at, void *to, uint32_t bytes);             // 1 to 512, from the screens too
bool     plat_gpu_lost(void);                                               // true once after another program had the screen or the GPU was reset: nothing is left in its memory
bool     plat_window_dirty(void);                                           // true once after what was on the screen is lost, or something else was over it
void     plat_gpu_statistics(void);                                        // a line for -Xstats
void     plat_window(bool open);                                           // while a window is open, printed text does not use the screen and System.in gets no keys

// What happened to keys and mouse, one thing at a time; false: no more until now. frame: how many pictures were shown.
enum { INPUT_KEY, INPUT_MOVE, INPUT_BUTTON, INPUT_WHEEL, INPUT_CLOSE };
typedef struct { uint8_t kind; bool down, repeat; uint16_t code, character; int16_t x, y, wheel, way_x, way_y; } InputEvent;      // code: LWJGL's number of the key, or the button; MOVE: x and y are the way, y downward; repeat: the key is still down
bool     plat_input(uint32_t frame, InputEvent *);
extern const char *plat_keys;                                              // the PC: a file with them
extern const char *plat_screen;                                            // the PC: where pictures go; NULL: there is no screen

// Sound: the firmware's table of voices (native_abi.h), which another processor reads every 2.67 ms, and memory for what they play.
typedef struct {
    uint32_t samples, frames, channels, loop_start, loop_end;
    float rate, left, right;
    uint32_t start, start_frame, stop;
    uint32_t state, position, fraction, seen_start, seen_stop;              // from here on written by the mixer
    float applied_left, applied_right;
} Voice;
_Static_assert(sizeof(Voice) == 72, "the firmware's NativeAudioVoiceV2");
enum { VOICE_IDLE, VOICE_PLAYING, VOICE_ENDED, VOICE_REJECTED, SOUND_HZ = 48000, RINGS = 8, RING_BYTES = 16384 };
typedef struct { Voice *voices; uint8_t *rings; uint32_t at, before; } SoundDevice;     // RINGS of each; at: the address of rings for the mixer, which also accepts so many bytes before it
bool     plat_sound_open(SoundDevice *);                                    // false: no sound
void     plat_sound_close(void);
uint64_t plat_sound_time(void);                                             // nanoseconds, of the clock that the sounds follow
extern const char *plat_sound_file;                                         // the PC: what would be heard goes there; NULL: there is no sound

void     plat_random(void *to, uint32_t bytes);                            // not for secrets
#endif
