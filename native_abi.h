#ifndef NATIVE_ABI_H
#define NATIVE_ABI_H

#include <stddef.h>
#include <stdint.h>
#include "narm_numeric_ops.h"
#include "native_code_write.h"

static const uint16_t NARM_ABI_MAJOR = 1;
static const uint16_t NARM_ABI_MINOR = 0;
static const uint16_t NARM_API_MAJOR = 1;
static const uint16_t NARM_API_MINOR = 26;
// Audio interface 2.0 (API 1.20): program-owned voice tables. Interface 1.x
// (firmware voices, SD streaming) was removed; images importing it no longer load.
static const uint16_t NARM_AUDIO_INTERFACE_MAJOR = 2;
// GPU interface 2.0 (API 1.22): protocol 0.4 draw records, sent by the program
// as they are. Images importing 1.x send records this GPU rejects, so they no
// longer load.
static const uint16_t NARM_GPU_INTERFACE_MAJOR = 2;

enum NativeControlFlag : uint32_t
{
  NARM_CONTROL_YIELD_REQUESTED = 1u << 0,
  NARM_CONTROL_STOP_REQUESTED = 1u << 1
};

enum NativeExitStatus : int32_t
{
  NARM_EXIT_USER_TERMINATED = -256,
  NARM_EXIT_CHAIN_EXEC = -257,
  // The process faulted (MPU violation, bad instruction, illegal SVC, ...)
  // and the firmware terminated it.
  NARM_EXIT_FAULT = -258
};

enum NativeRunMode : uint32_t
{
  NARM_RUN_MODE_AUTO = 0,
  NARM_RUN_MODE_FOREGROUND = 1,
  NARM_RUN_MODE_BACKGROUND = 2
};

enum NativeSystemEvent : uint32_t
{
  NARM_EVENT_NONE = 0,
  NARM_EVENT_FOCUS_GAINED = 1,
  NARM_EVENT_FOCUS_LOST = 2,
  NARM_EVENT_CLOSE_REQUESTED = 3,
  NARM_EVENT_MODE_CHANGED = 4,
  // A firmware overlay banner drawn over the program's frames has gone.
  // Programs that redraw only changed areas should repaint the whole frame.
  NARM_EVENT_REDRAW_REQUESTED = 5
};

enum NativeCapability : uint64_t
{
  NARM_CAP_NONE = 0,
  // Bit 0 is reserved for the retired VGA ABI.
  NARM_CAP_KEYBOARD = 1ull << 1,
  NARM_CAP_AUDIO = 1ull << 2,
  NARM_CAP_FILE_IO = 1ull << 3,
  NARM_CAP_USB_STORAGE = 1ull << 4,
  NARM_CAP_MOUSE = 1ull << 5,
  NARM_CAP_GPU = 1ull << 6
};

enum NativeServiceId : uint32_t
{
  NARM_SERVICE_YIELD = 0x0000,
  NARM_SERVICE_MILLIS = 0x0001,
  NARM_SERVICE_MICROS = 0x0002,
  NARM_SERVICE_RANDOM_U32 = 0x0003,
  NARM_SERVICE_SLEEP_MS = 0x0004,
  NARM_SERVICE_CHAIN_EXEC = 0x0005,
  NARM_SERVICE_SIN_F32 = 0x0006,
  NARM_SERVICE_COS_F32 = 0x0007,
  NARM_SERVICE_GET_PID = 0x0008,
  NARM_SERVICE_HAS_FOCUS = 0x0009,
  NARM_SERVICE_GET_RUN_MODE = 0x000a,
  NARM_SERVICE_GET_EFFECTIVE_RUN_MODE = 0x000b,
  NARM_SERVICE_POLL_SYSTEM_EVENT = 0x000c,
  NARM_SERVICE_SPAWN_PROGRAM = 0x000d,
  NARM_SERVICE_USB_STORAGE_ENABLE = 0x000e,
  NARM_SERVICE_USB_STORAGE_DISABLE = 0x000f,
  NARM_SERVICE_USB_STORAGE_STATUS = 0x0010,
  NARM_SERVICE_GET_PROGRAM_PATH = 0x0011,
  // args: operation, pointer to six words [a_lo,a_hi,b_lo,b_hi,out_lo,out_hi].
  // Generic binary64 math/conversions and 64-bit integer divide/remainder.
  NARM_SERVICE_NUMERIC = 0x0012,
  // API 1.21. args: path, storage (0 flash, 1 SD). Like SPAWN_PROGRAM, but
  // the child starts in background run mode and focus stays where it is.
  // Returns the child's PID or a negative error.
  NARM_SERVICE_SPAWN_BACKGROUND = 0x0013,
  // API 1.26. [destination in the caller's private SRAM or PSRAM code,
  // source in writable process memory, bytes]. Word aligned, 1..512 words.
  // The entire private code allocation is eligible, including loaded text.
  NARM_SERVICE_CODE_WRITE = NARM_CODE_WRITE_ID
};

enum NativeUsbStorageStatus : uint32_t
{
  NARM_USB_STORAGE_DISABLED = 0,
  NARM_USB_STORAGE_ENABLED = 1,
  NARM_USB_STORAGE_HOST_OWNED = 2,
  NARM_USB_STORAGE_EJECTED = 3,
  NARM_USB_STORAGE_ERROR = 4
};

enum NativeInterfaceId : uint32_t
{
  NARM_INTERFACE_KEYBOARD = 0x0100,
  NARM_INTERFACE_MOUSE = 0x0101,
  NARM_INTERFACE_FILE_IO = 0x0300,
  NARM_INTERFACE_AUDIO = 0x0700,
  NARM_INTERFACE_GPU = 0x0500
};

enum NativeAudioStatus : uint32_t
{
  NARM_AUDIO_RUNTIME_READY = 1u << 0,
  NARM_AUDIO_OUTPUT_READY = 1u << 1
};

// Mixer limits: voices per registered table, and voices mixed per block over
// all programs (further playing voices wait and count as dropped).
static const uint32_t NARM_AUDIO_MAX_VOICES = 64u;
static const uint32_t NARM_AUDIO_MAX_MIXED_VOICES = 48u;
static const uint32_t NARM_AUDIO_RATE_HZ = 48000u;

enum NativeAudioVoiceState : uint32_t
{
  NARM_AUDIO_VOICE_IDLE = 0,
  NARM_AUDIO_VOICE_PLAYING = 1,
  NARM_AUDIO_VOICE_ENDED = 2,
  NARM_AUDIO_VOICE_REJECTED = 3
};

// One voice of a program's table, in the program's memory. The program sets
// the first eleven words; the Core-1 mixer reads them at every 128-frame
// block (2.67 ms) and owns the rest. Every word is 32-bit, so single writes
// are never torn. Incrementing `start` (re)starts the sound at start_frame;
// incrementing `stop` stops it. Samples are signed 16-bit PCM, interleaved
// when stereo, and must lie in the program's text, data or fast data.
struct NativeAudioVoiceV2
{
  uint32_t samples;        // address of the PCM
  uint32_t frames;         // frames in it, 1..2^24
  uint32_t channels;       // 1 or 2
  uint32_t loop_start;     // loop region [loop_start, loop_end) in frames;
  uint32_t loop_end;       //   0 = no loop: play once to `frames`
  float rate;              // source frames per output frame (pitch), 0..8
  float gain_left;         // 0..4, ramped across each block
  float gain_right;
  uint32_t start;          // increment to start at start_frame
  uint32_t start_frame;
  uint32_t stop;           // increment to stop (fades over one block)
  // Written by the mixer.
  uint32_t state;          // NativeAudioVoiceState
  uint32_t position;       // current frame
  uint32_t fraction;       // sub-frame position, Q32
  uint32_t seen_start;     // last `start` applied
  uint32_t seen_stop;      // last `stop` applied
  float applied_left;      // gains applied at the end of the last block
  float applied_right;
};

enum NativeFileCommandV1 : uint32_t
{
  NARM_FILE_MOUNT = 0x0000,
  NARM_FILE_EXISTS = 0x0001,
  NARM_FILE_CREATE = 0x0002,
  NARM_FILE_REMOVE = 0x0003,
  NARM_FILE_RENAME = 0x0004,
  NARM_FILE_SIZE = 0x0005,
  NARM_FILE_READ_AT = 0x0006,
  NARM_FILE_WRITE_AT = 0x0007,
  NARM_FILE_MKDIR = 0x0008,
  NARM_FILE_RMDIR = 0x0009,
  NARM_FILE_DIR_ENTRY = 0x000a,
  // File interface 1.1 (API 1.23): SD files that stay open between calls.
  NARM_FILE_OPEN = 0x000b,  // path, flags, reserve_bytes
  NARM_FILE_READ = 0x000c,  // handle, buffer, offset, bytes
  NARM_FILE_WRITE = 0x000d, // handle, buffer, offset, bytes
  NARM_FILE_SYNC = 0x000e,  // handle
  NARM_FILE_CLOSE = 0x000f  // handle
};

enum NativeServiceResult : int32_t
{
  NARM_SERVICE_OK = 0,
  NARM_SERVICE_ERR_UNKNOWN = -1,
  NARM_SERVICE_ERR_ARGUMENTS = -2,
  NARM_SERVICE_ERR_CAPABILITY = -3,
  NARM_SERVICE_ERR_BUSY = -4,
  NARM_SERVICE_ERR_DEVICE = -5
};

// Commands 1 through 8 follow N20K-SYS-0.4. Arguments use native words;
// the driver builds wire packets and owns sequence numbers and replies.
enum NativeGpuCommandV1 : uint32_t
{
  NARM_GPU_GET_CAPS = 0x0001,
  NARM_GPU_GET_STATUS = 0x0002,
  NARM_GPU_WRITE_HEAP = 0x0003,
  NARM_GPU_SUBMIT_PASS = 0x0004,
  NARM_GPU_COPY_RECT = 0x0005,
  NARM_GPU_FENCE = 0x0006,
  NARM_GPU_PRESENT = 0x0007,
  NARM_GPU_READ_MEMORY = 0x0008,
  NARM_GPU_BACK_TARGET = 0x0100,
  NARM_GPU_ENCODE_PASS = 0x0101,
  NARM_GPU_ENCODE_TILE = 0x0102,
  NARM_GPU_LINK_STATUS = 0x0104,
  NARM_GPU_ABORT = 0x0105,
  NARM_GPU_RESET = 0x0106,
  NARM_GPU_FRAME_READY = 0x0107,
  NARM_GPU_TRY_PRESENT = 0x0108,
  // Overlapped present (GPU images with overlapped PRESENT): BEGIN sends PRESENT
  // without reading its reply; WRITE_HEAP and SUBMIT_PASS may follow and
  // reach the GPU during the swap wait. END reads the reply (blocking); any
  // other command ends the present first. END with none open does nothing.
  NARM_GPU_PRESENT_BEGIN = 0x0109,
  NARM_GPU_PRESENT_END = 0x010A,
  // WRITE_HEAP that the GPU runs while a pass draws. The program promises
  // that no submitted, unfinished pass reads the bytes.
  NARM_GPU_WRITE_HEAP_DURING_PASS = 0x010B
};

struct NativeContextV1;
struct NativeKeyboardApiV1;
struct NativeMouseApiV1;
struct NativeAudioApiV1;
struct NativeFileApiV1;
struct NativeGpuApiV1;

typedef int32_t (*NativeInvokeFn)(NativeContextV1 *ctx,
                                  uint32_t service_id,
                                  const uint32_t *args,
                                  uint32_t arg_words);
typedef void (*NativeYieldFn)(NativeContextV1 *ctx, uint32_t reason);
typedef void (*NativeExitFn)(NativeContextV1 *ctx, int32_t status);
typedef const void *(*NativeGetInterfaceFn)(NativeContextV1 *ctx,
                                            uint32_t interface_id,
                                            uint16_t interface_major,
                                            uint16_t minimum_minor);

struct NativeApiV1
{
  uint32_t struct_bytes;
  uint16_t api_major;
  uint16_t api_minor;
  uint32_t capabilities_low;
  uint32_t capabilities_high;
  NativeInvokeFn invoke;
  NativeYieldFn yield_fn;
  NativeExitFn exit_fn;
  NativeGetInterfaceFn get_interface;
};

// Stable key values, actions, and modifier flags are declared in
// keyboard_runtime.h. This ABI record deliberately contains only fixed-width
// fields so NARM programs do not depend on firmware compiler layout choices.
struct NativeKeyboardEventV1
{
  uint16_t key;
  uint8_t action;
  uint8_t modifiers;
  uint32_t character;
  uint16_t physical_code;
  uint16_t reserved;
};

typedef int32_t (*NativeKeyboardKeyDownFn)(NativeContextV1 *ctx,
                                           uint32_t key);
typedef int32_t (*NativeKeyboardPollEventFn)(NativeContextV1 *ctx,
                                             NativeKeyboardEventV1 *event);
typedef uint32_t (*NativeKeyboardDroppedEventsFn)(NativeContextV1 *ctx);
typedef int32_t (*NativeKeyboardPs2KeyDownFn)(NativeContextV1 *ctx,
                                              uint32_t scan_code,
                                              uint32_t extended);

struct NativeKeyboardApiV1
{
  uint32_t struct_bytes;
  uint16_t interface_major;
  uint16_t interface_minor;
  NativeKeyboardKeyDownFn key_down;
  NativeKeyboardPollEventFn poll_event;
  NativeKeyboardDroppedEventsFn dropped_events;
  // Added in keyboard interface 1.1 for source compatibility with legacy
  // programs. New programs should prefer stable HID key identifiers.
  NativeKeyboardPs2KeyDownFn ps2_key_down;
};

enum NativeMouseButtonV1 : uint32_t
{
  NARM_MOUSE_BUTTON_LEFT = 1u,
  NARM_MOUSE_BUTTON_RIGHT = 2u,
  NARM_MOUSE_BUTTON_MIDDLE = 4u,
  NARM_MOUSE_BUTTON_BACK = 8u,
  NARM_MOUSE_BUTTON_FORWARD = 16u
};

enum NativeMouseFlagV1 : uint32_t
{
  NARM_MOUSE_CONNECTED = 1u << 0,
  NARM_MOUSE_FOCUSED = 1u << 1,
  NARM_MOUSE_RELATIVE = 1u << 2,
  NARM_MOUSE_CURSOR_VISIBLE = 1u << 3
};

// Event types are a bitmask: a report can move and change buttons together.
enum NativeMouseEventTypeV1 : uint32_t
{
  NARM_MOUSE_EVENT_MOVE = 1u << 0,
  NARM_MOUSE_EVENT_PRESS = 1u << 1,
  NARM_MOUSE_EVENT_RELEASE = 1u << 2,
  NARM_MOUSE_EVENT_WHEEL = 1u << 3,
  NARM_MOUSE_EVENT_CONNECT = 1u << 4,
  NARM_MOUSE_EVENT_DISCONNECT = 1u << 5,
  NARM_MOUSE_EVENT_RESYNC = 1u << 6
};

struct NativeMouseStateV1
{
  int32_t x;
  int32_t y;
  uint32_t buttons;
  uint32_t flags;
};

struct NativeMouseMotionV1
{
  int32_t dx;
  int32_t dy;
  int32_t wheel;
};

struct NativeMouseEventV1
{
  uint32_t type;
  int32_t x;
  int32_t y;
  int32_t dx;
  int32_t dy;
  int32_t wheel;
  uint32_t buttons;
  uint32_t changed_buttons;
  uint32_t timestamp_us;
};

struct NativeMouseApiV1
{
  uint32_t struct_bytes;
  uint16_t interface_major;
  uint16_t interface_minor;
  int32_t (*get_state)(NativeContextV1 *, NativeMouseStateV1 *);
  int32_t (*poll_event)(NativeContextV1 *, NativeMouseEventV1 *);
  int32_t (*read_motion)(NativeContextV1 *, NativeMouseMotionV1 *);
  int32_t (*set_cursor_visible)(NativeContextV1 *, uint32_t);
  int32_t (*set_relative_mode)(NativeContextV1 *, uint32_t);
  uint32_t (*dropped_events)(NativeContextV1 *);
};

static_assert(sizeof(NativeMouseStateV1) == 16, "Mouse state ABI drift");
static_assert(sizeof(NativeMouseMotionV1) == 12, "Mouse motion ABI drift");
static_assert(sizeof(NativeMouseEventV1) == 36, "Mouse event ABI drift");

typedef uint32_t (*NativeAudioStatusFn)(NativeContextV1 *ctx);
typedef int32_t (*NativeAudioVoicesFn)(NativeContextV1 *ctx,
                                       NativeAudioVoiceV2 *table,
                                       uint32_t count);
typedef uint32_t (*NativeAudioCounterFn)(NativeContextV1 *ctx);

// Audio 2.0: the program registers a table of its own voices (count 0
// unregisters); the Core-1 mixer plays them. The firmware reserves no sample
// memory. A table is unregistered before the program's memory is released.
struct NativeAudioApiV2
{
  uint32_t struct_bytes;
  uint16_t interface_major;
  uint16_t interface_minor;
  NativeAudioStatusFn status;
  NativeAudioVoicesFn voices;
  NativeAudioCounterFn underruns;
};

typedef int32_t (*NativeFileSubmitFn)(NativeContextV1 *ctx,
                                      uint32_t command,
                                      const uint32_t *args,
                                      uint32_t arg_words);

struct NativeFileApiV1
{
  uint32_t struct_bytes;
  uint16_t interface_major;
  uint16_t interface_minor;
  NativeFileSubmitFn submit;
};

typedef int32_t (*NativeGpuSubmitFn)(NativeContextV1 *ctx,
                                    uint32_t command,
                                    const uint32_t *args,
                                    uint32_t arg_words);

struct NativeGpuApiV1
{
  uint32_t struct_bytes;
  uint16_t interface_major;
  uint16_t interface_minor;
  NativeGpuSubmitFn submit;
};

struct NativeContextV1
{
  uint32_t struct_bytes;
  uint16_t abi_major;
  uint16_t abi_minor;
  const NativeApiV1 *api;
  void *process_handle;
  uint8_t *text_base;
  uint32_t text_bytes;
  uint8_t *data_base;
  uint32_t data_bytes;
  uint8_t *heap_base;
  uint32_t heap_bytes;
  volatile uint32_t *yield_requested;
  uint32_t granted_capabilities_low;
  uint32_t granted_capabilities_high;
  // Cached interface pointers for keyboard and GPU calls.
  const NativeKeyboardApiV1 *keyboard_api;
  const NativeGpuApiV1 *gpu_api; // API 1.18, capability bit 6.
  // Added in API 1.6.
  const NativeAudioApiV2 *audio_api;  // interface 2.0 since API 1.20
  // Added in API 1.7.
  const NativeFileApiV1 *file_api;
};

#if defined(__cplusplus) && UINTPTR_MAX == 0xffffffffu
static_assert(sizeof(NativeAudioVoiceV2) == 72, "NativeAudioVoiceV2 size drift");
static_assert(offsetof(NativeAudioVoiceV2, rate) == 20, "NativeAudioVoiceV2 ABI drift");
static_assert(offsetof(NativeAudioVoiceV2, start) == 32, "NativeAudioVoiceV2 ABI drift");
static_assert(offsetof(NativeAudioVoiceV2, state) == 44, "NativeAudioVoiceV2 ABI drift");
static_assert(offsetof(NativeAudioVoiceV2, applied_left) == 64, "NativeAudioVoiceV2 ABI drift");
static_assert(offsetof(NativeApiV1, invoke) == 16, "NativeApiV1 ABI drift");
static_assert(offsetof(NativeApiV1, yield_fn) == 20, "NativeApiV1 ABI drift");
static_assert(offsetof(NativeApiV1, exit_fn) == 24, "NativeApiV1 ABI drift");
static_assert(offsetof(NativeApiV1, get_interface) == 28, "NativeApiV1 ABI drift");
static_assert(sizeof(NativeApiV1) == 32, "NativeApiV1 size drift");

static_assert(sizeof(NativeKeyboardEventV1) == 12,
              "NativeKeyboardEventV1 size drift");
static_assert(offsetof(NativeKeyboardApiV1, key_down) == 8,
              "NativeKeyboardApiV1 ABI drift");
static_assert(offsetof(NativeKeyboardApiV1, poll_event) == 12,
              "NativeKeyboardApiV1 ABI drift");
static_assert(offsetof(NativeKeyboardApiV1, dropped_events) == 16,
              "NativeKeyboardApiV1 ABI drift");
static_assert(offsetof(NativeKeyboardApiV1, ps2_key_down) == 20,
              "NativeKeyboardApiV1 ABI drift");
static_assert(sizeof(NativeKeyboardApiV1) == 24,
              "NativeKeyboardApiV1 size drift");
static_assert(offsetof(NativeMouseApiV1, get_state) == 8, "Mouse API ABI drift");
static_assert(offsetof(NativeMouseApiV1, poll_event) == 12, "Mouse API ABI drift");
static_assert(offsetof(NativeMouseApiV1, read_motion) == 16, "Mouse API ABI drift");
static_assert(offsetof(NativeMouseApiV1, set_cursor_visible) == 20, "Mouse API ABI drift");
static_assert(offsetof(NativeMouseApiV1, set_relative_mode) == 24, "Mouse API ABI drift");
static_assert(offsetof(NativeMouseApiV1, dropped_events) == 28, "Mouse API ABI drift");
static_assert(sizeof(NativeMouseApiV1) == 32, "Mouse API size drift");

static_assert(offsetof(NativeAudioApiV2, status) == 8, "NativeAudioApiV2 ABI drift");
static_assert(offsetof(NativeAudioApiV2, voices) == 12, "NativeAudioApiV2 ABI drift");
static_assert(offsetof(NativeAudioApiV2, underruns) == 16, "NativeAudioApiV2 ABI drift");
static_assert(sizeof(NativeAudioApiV2) == 20, "NativeAudioApiV2 size drift");
static_assert(offsetof(NativeFileApiV1, submit) == 8,
              "NativeFileApiV1 ABI drift");
static_assert(sizeof(NativeFileApiV1) == 12,
              "NativeFileApiV1 size drift");

static_assert(offsetof(NativeGpuApiV1, submit) == 8, "NativeGpuApiV1 ABI drift");
static_assert(sizeof(NativeGpuApiV1) == 12, "NativeGpuApiV1 size drift");

static_assert(offsetof(NativeContextV1, api) == 8, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, process_handle) == 12, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, text_base) == 16, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, data_base) == 24, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, heap_base) == 32, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, yield_requested) == 40, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, keyboard_api) == 52, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, gpu_api) == 56, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, audio_api) == 60, "NativeContextV1 ABI drift");
static_assert(offsetof(NativeContextV1, file_api) == 64, "NativeContextV1 ABI drift");
static_assert(sizeof(NativeContextV1) == 68, "NativeContextV1 size drift");
#endif

#endif
