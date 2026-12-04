# Audio redesign: program-owned voice tables

Status: **implemented, 2026-11-30.** The firmware builds, and the mixer core
passes its host test (`tests/audio/audio_mixer_test.cpp`). It has not run on
the board yet.

Changes from the proposal:

- **Descriptor.** It is 72 bytes. Besides `seen_start` and `seen_stop`, the
  mixer keeps `fraction` and the gains it applied last (`applied_left`,
  `applied_right`) in the descriptor, so the firmware holds no per-voice
  state.
- **Validation every block.** The mixer reads and validates every field at
  every block instead of latching them at start. A program can therefore move
  a loop region live, and samples moved out of range mid-play are rejected.
- **Memory returned.** The NARM PSRAM arena is 8 MiB − 64 KiB (+1 MiB). The
  fast SRAM pool was raised to 292 KiB (+36 KiB of the about 38 KiB of static SRAM
  freed). The I2S library's 12 KiB heap queue and its per-buffer DMA
  interrupt were replaced by a static 16 KiB ring that two chained DMA
  channels play with no interrupt (`audio_ring.h`). The mixer keeps 1024 frames
  of it filled and zeroes what was played, so a Core-1 stall longer than the
  lead plays silence, not stale memory. It is tested on the PC by
  `tests/audio/audio_ring_test.cpp`.
- **`abort_if_stop_requested()`** (only the cooperative SD refill remained in
  it) was removed with every call to it.
- **`PLAY_SOUND_SD`** is removed. `AUDIO_VOICES` and `AUDIO_VOLUME <pid>
  [percent]` work per program.
- **SDK helper names.** `sdk/narm_audio.tch` uses the prefix `aud_`
  (`aud_play`, `aud_loop`, `aud_stop`, `aud_set_pitch`, `aud_set_gain`,
  `aud_playing`, and `aud_wav_*` for the streamer).
- **GCC images ported.** Super Mario Bros and Pac-Man were ported from their
  source archives, now in `programs/super_mario_bros` and
  `programs/pacman_gpu`.

The rest of this document is the proposal as approved. It is kept for its
reasoning. Where it differs from the list above, the list is what was built.

## Why

Today the firmware owns 32 mixer voices, each with a 32 KiB PSRAM ring for SD
WAV streaming. A NARM program may reserve one voice and play one WAV or one
PCM array on it. That is too little for game audio, which needs many sounds
whose pitch and volume change continuously (for example an engine sound that
follows the rpm). It also reserves memory most programs never use.

Decisions made with the user:

- The mixer stays on Core 1. Programs own their voices: an array of voice
  descriptors in their own memory, registered with the firmware.
- The firmware reserves no per-voice sample buffers.
- SD WAV streaming moves out of the firmware into programs, as an SDK
  helper.
- No backward compatibility. The old audio interface, its built-ins and
  services are removed. Every program with source is ported.

## Goals

- **Many voices.** Any number of independent voices per program, up to a
  firmware cap per program and in total.
- **Live control.** Pitch, volume and pan change by a plain memory write.
  The mixer applies the change at its next block, with gain ramped across the
  block.
- **Low latency.** About 20–25 ms from a parameter write to sound, instead of
  the 64 ms full output queue.
- **No dropouts on slow game frames.** The mixer runs on Core 1 independently
  of the program's frame rate.
- **Free memory.** The 1 MiB of PSRAM rings and about 43 KiB of SRAM
  (per-voice state, SD scratch, SD DMA buffers) go back to NARM.

Non-goals: effects (filters, reverb) in the firmware, compressed formats,
and SD streaming in the firmware. A program that needs any of these computes
it itself, for example into a looping ring voice.

## The interface

The audio interface `0x0700` moves to **major version 2**; version 1 is
removed. The firmware API minor goes to 1.20. New compiler built-ins (and
nothing else) in `narm.tch`:

```c
// One voice: 64 bytes, 4-byte aligned, in the program's own memory.
struct NarmAudioVoice {
    // Set by the program.
    const short *samples;    // signed 16-bit PCM, interleaved when stereo
    unsigned frames;         // frames in samples (1..2^24)
    unsigned channels;       // 1 or 2
    unsigned loop_start;     // loop region [loop_start, loop_end) in frames;
    unsigned loop_end;       //   loop_end 0 = no loop: play once to `frames`
    float rate;              // source frames per output frame (pitch); 0..8
    float gain_left;         // 0..4, live, ramped per block
    float gain_right;
    unsigned start;          // increment to (re)start at start_frame
    unsigned start_frame;
    unsigned stop;           // increment to stop
    // Written by the mixer.
    unsigned state;          // 0 idle, 1 playing, 2 ended, 3 rejected (bad fields)
    unsigned position;       // current frame
    unsigned fraction;       // sub-frame position, Q32
    unsigned seen_start;     // the last `start` the mixer applied
    unsigned seen_stop;
};

// Registers the program's voice table, or unregisters it with count 0.
// Returns 0 or a negative service error. At most NARM_AUDIO_MAX_VOICES.
int narm_audio_voices(struct NarmAudioVoice *table, unsigned count);
unsigned narm_audio_status(void);      // ready bits, as before
unsigned narm_audio_underruns(void);   // output blocks the mixer was late for
#define NARM_AUDIO_RATE_HZ 48000       // output rate: rate = source_hz / 48000
```

**Live changes.** `rate`, `gain_left` and `gain_right` are read at every
2.67 ms mix block. They are single 32-bit words, so a write is never torn.

**Starting a sound.** The program writes `samples`, `frames`, `channels`,
the loop fields and `start_frame`, then increments `start`. The mixer
validates and latches those fields only when it sees `start` change, so a
half-written sound is never played.

- A start with bad fields (out of the program's memory, frames 0, channels
  not 1 or 2, a bad loop) sets `state = 3` and plays nothing.
- `stop` works the same way, by incrementing it.
- `seen_start` and `seen_stop` tell the program its request was applied.

**Streaming and synthesis.** These are a looping voice over a ring buffer the
program keeps filling ahead of `position`. The SDK streamer below is one
example of this.

## Firmware

**Mixer (Core 1).** Each 128-frame block:

- Walk every registered table of every process, skipping processes that are
  paused (unfocused foreground-only) or stopped.
- Per active voice:
  - Check that the latched sample range still lies inside the owning
    process's allocations (two compares).
  - Interpolate linearly at its rate. This is the existing Q32 resampler; the
    rate is converted from float once per block.
  - Ramp the gain from last block's value to the current one.
  - Advance, wrapping inside the loop region.
- Each process's user volume (Alt+F5/F6) multiplies its whole table.
- Convert the sum to the existing 32-bit I2S words.

The latched fields, `position`, `fraction` and the previous gains live in
the program's descriptor. A program that corrupts them can only disturb its
own sound, because the range check runs every block.

**Caps.**

- 64 voices per table.
- 48 active voices mixed in total. Further voices are skipped in table order,
  and a counter reports them.
- The cost is about 40 cycles per voice per output frame, about 9 % of Core 1
  at 48 voices. To be measured on the board.

**Latency.** The mixer keeps only about 1024 frames (21 ms) queued ahead in
I2S instead of filling all 3072 frames (64 ms). The lead is one constant
(`kMixLeadFrames`). If underruns appear on the board while Core 1 is busy
(keyboard, flash checkpoint), it can be raised.

**Lifetime.**

- Registration checks that the table lies inside the caller's writable
  allocation.
- On exit, a fault, or a new registration, the firmware clears the process's
  table pointer. It then waits until Core 1 has finished its current block
  (an epoch counter) before freeing memory. This replaces today's
  `wait_for_audio_release`.
- Focus loss pauses foreground-only programs as today.

**Removed.**

- `play_sound_SD*` and the SD DMA streaming engine.
- `g_sdPcm` (1 MiB PSRAM).
- The SD read scratch (32 KiB) and SD DMA buffers.
- The two audio SPI DMA channels.
- Per-voice SD stream state.
- The command queue for play/stop.
- `play_sound_array*`.
- The position, pause and allocation services.
- `NativeAudioApiV1`.
- The gate entries `NARM_GATE_AUDIO_*` (5 → 3).
- `audio_core0_poll` and its calls in the `.ino`, in `gpu_display.cpp` (3
  calls) and in `abort_if_stop_requested`.

**Memory returned.**

- `NARM_PSRAM_ARENA_BYTES` grows by 1 MiB (6.94 → 7.94 MiB).
- `NARM_FAST_SRAM_BYTES` grows by what the linker report shows was freed,
  expected about 40 KiB (256 → about 296 KiB).

**Terminal.**

- `AUDIO_VOICES` lists each audio program with its voice count and active
  voices.
- `AUDIO_VOLUME <pid> [pct]` sets a program's volume. The per-voice form goes
  away.
- `PLAY_SOUND_SD` is **removed**.
- Alt+F5/F6 and the volume overlay are unchanged.

## SDK (`sdk/narm_audio.tch`)

- **`audio_play(voice, samples, frames, channels, source_hz, gain)`** and
  **`audio_loop(...)`** set the fields and trigger a start.
- **`audio_set_pitch(voice, source_hz)`** and **`audio_set_gain(voice, l, r)`**
  set live values.
- **WAV streamer:**
  - `wav_open(&stream, path, ring, ring_frames)` parses the header.
  - `wav_play(&stream, voice)` and `wav_seek(&stream, frame)` start and seek.
  - `wav_pump(&stream)` is called once per frame. It refills the ring from SD
    ahead of the voice's `position`, converting 8/24/32-bit and mono to the
    16-bit ring.
  - `wav_position` and `wav_pause` (pause sets the gains to 0 and holds the
    position).

Each SD read call is slow (milliseconds), so the streamer reads in large
chunks with a ring of about 0.5–1 s. It is meant for music players and menus,
not per-frame game sounds.

## What must be ported or removed

| Item | Action |
| --- | --- |
| `programs/filemgr/filemgr640.tc` (WAV player: play, seek, pause, position) | Port to the SDK streamer |
| `programs/synthStudio/synthStudio.tc` (WAV playback, stop, starvation display) | Port to the SDK streamer |
| `Compiler_For_NARM/examples/narmcc_audio_test.tc`, `narmcc_filemgr_api_test.tc` | Rewrite for the new interface |
| `MPC3D_Engine/engine/platform_narm.tch` (already stale: calls a nonexistent `narm_audio_set_volume`) | Port |
| `narm.tch` copies in filemgr, mc10, tinycraft and ZX80 | Replace their audio declarations |
| `programs/audio_test.narm`, `programs/narmcc_audio_offset_test.narm` (old test binaries, no source) | Delete |
| **`programs/SuperMarioBros.narm`, `programs/pacman.narm` (no source in the repo)** | **Will stop loading** (the loader rejects the removed interface); decision needed |
| `PACMAN-source.zip` (an older API 1.11 GCC build, not the shipped binary) | Leave, or port if it is to replace the binary |

Compiler (`narmcc.cpp`):

- Remove the 15 old `narm_audio_*` built-ins.
- Add `narm_audio_voices`, `narm_audio_status` and `narm_audio_underruns`.
- Import `0x0700` v2 and require API 1.20.
- Update `narmcc_tests.py`, then run the compiler's test suites.

Tests:

- **New host test:** the mixer core compiled on the PC against a fake I2S
  sink. It checks:
  - mixing sums and gains, and the gain ramp;
  - pitch changes, looping and one-shots;
  - start/stop handshakes and rejection of bad ranges;
  - unregistering mid-block;
  - the caps.
- **Rewrite** the audio parts of `tests/filemgr/test_filemgr_runtime_contracts.py`
  (it inspects the current mixer's internals), plus the filemgr host mocks,
  `tests/native/native_image_tests.cpp` and the stale
  `tests/terrain/test_audio_startup_heap.py`.

Documentation:

- `NARMCC_README.md` audio section (it also wrongly says "eight-voice").
- Firmware `README.md` audio and volume sections (Alt+F5/F6 steps are
  documented as 10 % but the code uses 1 %).
- `NATIVE_ARM_RUNTIME_SPEC.md` interface section and API history.
- `filemgr/README.md`.

## Delivery

The firmware is source for the user to build and upload with the Arduino IDE.
After the user confirms the firmware on the board, DRIVE LAB gets its sound
engine (engine loops crossfaded by rpm and pitched live, tyre squeal, wind,
impacts, gear shifts) as a separate step.

## Decisions taken

1. **`SuperMarioBros.narm` and `pacman.narm`.** The user supplied their
   source. Both were ported to interface 2.0 and rebuilt.
2. **`PLAY_SOUND_SD`.** Removed, with no terminal-side player.
