# DRIVE LAB sound engine: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give DRIVE LAB generated sound. An inline-4 engine made of
crossfaded rpm loops, plus squeal, scrape, impacts, road, wind and a shift
clunk, positioned per car, with an AUDIO tab.

**Architecture:**
- **The generator:** a Python tool writes one bank file (`car_sim.snd`) of
  20 kHz mono loops and one-shots.
- **The game:** loads the bank once into PSRAM and drives a 21-voice audio
  2.0 table each frame.
- **The rules:** every decision (which rpm points, weights, pan, distance,
  Doppler, events) is a pure function in `cs_audio_rules.tch`. Host tests and
  a host preview renderer use the same functions; the preview mixes through
  the firmware's own `audio_mixer.h`.

**Tech stack:** Python 3 + numpy (generator), NARM C subset (NARMCC), host
`gcc`/`g++` tests, the firmware's `audio_mixer.h`, `check_car_sim.py`
(Unicorn).

**Spec:** `docs/superpowers/specs/2026-12-02-drive-lab-audio-design.md`

All paths are relative to `programs/car_sim/` unless they start with
`programs/`, `tests/`, `sdk/` or `docs/` at the firmware root.

## Global Constraints

- **Format:** sounds are 16-bit mono PCM at 20,000 Hz. The voice rate is
  `20000 / 48000 × pitch`, clamped to 0–8.
- **Engine:** an inline-4, as a parameter set (`ENGINES["inline4"]`), with
  rpm points from idle to about 7,500, each on and off throttle.
- **Bank:** `car_sim.snd` beside `car_sim.narm`, loaded once at start-up in
  one `narm_file_read`. Nothing reads the SD during play.
- **Voices:** 21 in one table: 9 per car (4 engine, squeal, scrape, road,
  wind, shift) plus 3 shared impact voices.
- **Volume defaults:** MASTER 80, ENGINE 100, EFFECTS 100; not saved.
- **Distance gain:** `1 / (1 + (d / 8)²)`.
- **Doppler:** `343 / (343 + v_away)`, limited to 0.7–1.3.
- **The menu** mutes every voice while open.
- **Budget:** audio work under 0.2 ms per frame. Target under 20k Thumb
  instructions per frame in the emulator.
- **NARMCC subset:** no struct assignment, `f` float suffixes, one field per
  declaration in structs. Per-frame code and the voice table are `CS_HOT`;
  the PCM bank is in PSRAM.
- **No compatibility layers.**
- **Git:** do not commit or push; the user commits.
- **Board testing:** the user does it. Never claim board results.

## Review Focus

1. **Missing or damaged bank:** the game runs silently, shows "NO SOUND
   BANK" once, and does not crash. Test: Task 3,
   `cs_bank_parse` rejection cases. Task 4: the emulator run with no bank
   file.
2. **Teleport, reset and car swap (X):** no click and no leftover sound.
   Smoothing restarts from the new state and one-shots stop. Test: Task 3,
   `rules_reset_after_teleport`.
3. **Rpm beyond the top point, Doppler at its limit, or a stalled engine
   below idle:** the pitch stays within 0–8 and the weights stay finite.
   Test: Task 3, `rules_extremes`.
4. **Rpm crossing an rpm point back and forth (hunting):** no voice ever
   changes its sound while its weight is above 0.01, so no restart is
   heard. Test: Task 3, `rules_pair_swap_silent`.
5. **Bonnet camera on the driven car:** that car's sounds are centred, at
   distance 0 (gain 1, no Doppler), not undefined. Test: Task 3,
   `rules_listener_inside`.

---

### Task 1: Generator, bank format and previews

**Files:**
- Create: `tools/make_car_sounds.py`.
- Create: `tools/test_make_car_sounds.py`, run as a script with plain
  asserts.
- Output: `programs/car_sim.snd`, and preview WAVs in
  `build/car_sim/sounds/`.

**Interfaces:**
- **The bank format** (little-endian):
  - Header, 32 bytes: magic `CSND`, u32 version `1`, u32 sample rate
    `20000`, u32 sound count, u32 table offset, u32 PCM offset, 8 reserved
    zero bytes.
  - Table, 32 bytes per sound: u32 id, u32 kind, f32 rpm, u32 first frame
    (from the PCM start), u32 frames, u32 loop start, u32 loop end (0 = a
    one-shot), u32 reserved.
  - Kinds: `0` engine on throttle, `1` engine off throttle, `2` effect loop,
    `3` one-shot.
  - Effect ids: `1` squeal, `2` scrape, `3` road, `4` wind, `5` shift,
    `6` impact light, `7` impact medium, `8` impact heavy.
  - Engine entries: id `0x100 + index`, sorted by rpm within each kind, with
    the same rpm points for both kinds.
- **The engine model:** `ENGINES = {"inline4": {...}}`. Parameters:
  - `cylinders` 4;
  - firing angles `[0, 180, 360, 540]`, with small per-cylinder spread;
  - pulse shape for on and off throttle;
  - three exhaust formants;
  - intake noise;
  - saturation.

  The engine is chosen with `--engine`.
- **The command:**
  `python tools/make_car_sounds.py [--engine inline4] [--out ../car_sim.snd] [--previews DIR]`.

**Steps:**

- [ ] **Step 1: Write the failing checks** in `test_make_car_sounds.py`. The
  checks import the tool's `build_bank(engine)` → `(header, entries, pcm)`
  and `write_bank(path)`:
  - `check_header`: the magic, version, rate and count are as above;
    `entries` covers kinds 0 and 1 with equal rpm lists of at least 8 points,
    the lowest ≤ 1,000 rpm and the highest ≥ 7,400 rpm; every effect id
    1–8 appears exactly once.
  - `check_loops_seamless`: for every loop, the step from its last sample
    to the first sample of the loop is at most the largest step inside the
    loop.
  - `check_no_clipping`: no sample reaches ±32,767; the peak is between
    20,000 and 31,000.
  - `check_fundamental`: for each engine loop, the strongest FFT peak below
    the third harmonic of the firing frequency (`rpm / 60 × 2`) is within 3%
    of that frequency or its double.
  - `check_size`: the whole bank is under 600,000 bytes.
  - `check_roundtrip`: `write_bank` then parse with the same layout gives
    identical entries and PCM.
- [ ] **Step 2: Run** `python tools/test_make_car_sounds.py`. Expected: it
  fails on the import or the missing `build_bank`.
- [ ] **Step 3: Implement `make_car_sounds.py`:**
  - **Engine loops:** each loop is a whole number of 720° cycles, about
    0.5 s. Nudge each point's rpm so one cycle is a whole number of samples
    (`20000 × 120 / rpm`), and store the nudged rpm.
  - **Effects:** effect loops are generated cyclically, or crossfaded over
    their last 10 ms into their start.
  - **Previews:** `--previews` writes one WAV per sound.
- [ ] **Step 4: Run the checks.** Expected: `PASS` for all six.
- [ ] **Step 5: Write the bank and previews.** Run
  `python tools/make_car_sounds.py --previews ../../build/car_sim/sounds`.
  Expected: `car_sim.snd` is written and its size is printed. Send the
  engine previews (on and off throttle at a few rpm) and the effects to the
  user to listen to.

### Task 2: Firmware mixer for the host preview

**Files:**
- Create: `tests/audio_host.h`. It holds the host stand-ins for the NARM
  audio built-ins: the `struct NarmAudioVoice` layout from `narm.tch`,
  `narm_audio_voices()` storing the table, and `narm_audio_status()`
  returning ready. Then it includes `sdk/narm_audio.tch`'s voice helpers.
- Create: `tests/host_mix.h`. Each 128-frame block, it copies the program's
  voices into `NativeAudioVoiceV2` records and runs the firmware's
  `audio_mix_table()` from `../../audio_mixer.h`. Sample pointers are mapped
  through a table of host buffers, and the mixer's words
  (`state, position, fraction, seen_start, seen_stop`) are copied back. It
  writes stereo 16-bit 48 kHz WAV.

**Interfaces:**
- Produces:
  - `void host_mix_begin(const char *wav_path)`;
  - `void host_mix_run(struct NarmAudioVoice *table, unsigned count, unsigned blocks)`;
  - `void host_mix_end(void)`;
  - `unsigned host_mix_peak(void)`, the largest absolute output sample.

**Steps:**

- [ ] **Step 1: Write the failing test** `tests/host_mix_test.c`:
  - a 1 kHz sine voice at rate 1.0 and gain 1 for 100 blocks;
  - `check(peak within 1% of the sine's amplitude)`;
  - stopping the voice makes later blocks silent: peak 0 after the
    fade-out block;
  - a looping voice keeps playing past its length.
- [ ] **Step 2: Run** `gcc -O2 -I.. tests/host_mix_test.c -o host_mix_test`.
  Expected: it fails to compile (`host_mix.h` missing).
- [ ] **Step 3: Implement** both headers.
- [ ] **Step 4: Run.** Expected: `PASS`.

### Task 3: Playback rules (pure) and host tests

**Files:**
- Create: `cs_audio_rules.tch`. It has no audio calls and no GPU code, and
  includes nothing but plain C.
- Create: `tests/audio_test.c`. It includes `../cs_terrain.tch`,
  `../cs_physics.tch`, `../cs_collide.tch` and `../cs_audio_rules.tch`.

**Interfaces:**
- **`struct CsBank`:** `unsigned count; const unsigned char *table;
  const short *pcm; int engine_on[16]; int engine_off[16];
  float engine_rpm[16]; int engine_points; int effect[9];`.
  - `effect[id]` is the table index, or -1 if absent.
- **`int cs_bank_parse(const unsigned char *data, unsigned bytes, struct CsBank *bank)`:**
  returns 1 if valid. It rejects:
  - a wrong magic, version or rate;
  - a table or PCM outside `bytes`;
  - frames of 0;
  - a loop outside the sound;
  - fewer than 2 engine points, or unequal on and off lists;
  - a missing effect id.
- **`void cs_sound_entry(const struct CsBank *b, int index, unsigned *first, unsigned *frames, unsigned *loop_start, unsigned *loop_end)`.**
- **`void cs_engine_pick(const struct CsBank *b, float rpm, int *lo, int *hi, float *t)`:**
  `t` in 0..1 between the two points; it clamps to the end pairs.
- **`void cs_equal_power(float t, float *a, float *b)`:** `a = cos(t·π/2)`,
  `b = sin(t·π/2)`, so `a² + b² = 1`.
- **`float cs_voice_rate(float pitch)`:** `20000/48000 × pitch`, clamped to
  0–8.
- **`void cs_spatial(const float *cam, const float *right, const float *pos, const float *vel, float *left, float *right_gain, float *doppler)`:**
  distance gain, equal-power pan, Doppler as in the Global Constraints. At
  `d < 0.5 m` it is centred, gain 1 and Doppler 1.
- **`struct CsEngineVoices`:** two slots, each with `int point` (rpm index,
  -1 if free) and `float weight`.
- **`void cs_engine_assign(struct CsEngineVoices *v, int lo, int hi, float t, int *starts)`:**
  - writes slot weights `(1 - t, t)` mapped to the slots holding `lo` and
    `hi`;
  - a needed point not held by either slot takes the slot whose current
    weight is ≤ 0.01, and marks it in `starts`;
  - if neither slot is that quiet, it keeps the old pair and weights until
    one is.
- **`struct CsCarSound`:**
  - smoothed throttle, shift dip, squeal, scrape, road and wind levels;
  - last impact time;
  - `CsEngineVoices engine`.
- **`void cs_car_sound_step(struct CsCarSound *s, const struct CsCar *c, float dt, float now, int *impact_variant, float *impact_gain)`:**
  - updates the levels from the car;
  - sets `*impact_variant` to 6, 7 or 8 and `*impact_gain` when the car's
    `impact` is ≥ 1.5 m/s and 0.15 s have passed since the last one,
    otherwise -1.
- **`void cs_car_sound_reset(struct CsCarSound *s, const struct CsCar *c)`.**

**Steps:**

- [ ] **Step 1: Write the failing tests** in `tests/audio_test.c`. They use
  a synthetic bank built in memory with rpm points 900, 2000, …, 7500:
  - `bank_parse_good` accepts the bank. `bank_parse_bad`: each rejection
    case above (one byte changed each) returns 0.
  - `rules_pick`: at rpm 3,200, `lo` is the 3,000 point, `hi` the 4,000
    point and `t ≈ 0.2`; at 500 and at 9,000 it clamps to the end pairs.
  - `rules_equal_power`: `a² + b² = 1 ± 1e-5` for `t` = 0, 0.25, 0.5, 1.
  - `rules_extremes`: `cs_voice_rate` of 30, -1 and NaN gives 8, 0 and 0.
    Doppler at 200 m/s towards and away is limited to 0.7 and 1.3.
  - `rules_spatial`: a car 8 m to the right has an amplitude gain of 0.5
    (`left² + right² = 0.25 ± 1e-4`), right louder than left. A car straight
    ahead has equal gains. A car approaching at 20 m/s has Doppler ≈ 1.062.
  - `rules_listener_inside`: at a distance of 0, both gains are
    `sqrt(0.5)` and Doppler is 1.
  - `rules_pair_swap_silent`: sweep rpm up and down across 4,000 ten times
    in 1 ms steps. Never does a slot whose weight was > 0.01 on the
    previous step change its `point`.
  - `rules_shift_dip`: in a physics run accelerating through 1→2, the
    on-throttle share falls below 0.3 during `shiftTimer > 0` and recovers
    after.
  - `rules_impact_events`: crash tests from the physics suite (wall at 30
    and 150 km/h) give variants 6/7 and 8 respectively, at most one event
    per 0.15 s.
  - `rules_reset_after_teleport`: after `cs_car_sound_reset`, the smoothed
    throttle equals the car's input and the levels are at their targets.
- [ ] **Step 2: Run**
  `gcc -O2 -std=c99 -I.. tests/audio_test.c -o audio_test -lm`. Expected:
  it fails to compile (no `cs_audio_rules.tch`).
- [ ] **Step 3: Implement `cs_audio_rules.tch`:**
  - smoothing is exponential with a 50 ms time constant for throttle;
  - squeal starts above a combined slip of 0.12, its gain follows the
    excess × load;
  - scrape follows the body or tyre contacts with sliding speed;
  - road follows speed, wind follows speed².
- [ ] **Step 4: Run.** Expected: `PASS: all checks`.
- [ ] **Step 5: Physics suite.** Run `tests/physics_test.c` too. Expected:
  `PASS: all checks` (unchanged).

### Task 4: Runtime, game integration and the emulator

**Files:**
- Create: `cs_audio.tch`:
  - the voice table, `CS_HOT struct NarmAudioVoice csVoices[21]`;
  - bank loading through `narm_get_program_path` and `narm_file_read` into a
    PSRAM buffer;
  - the per-frame update;
  - events, mute, reset and the F3 counters.
- Modify: `car_sim.tc`:
  - `cs_audio_init()` after start-up;
  - `cs_audio_frame(dt)` after `cs_update_camera`;
  - `cs_audio_mute(1/0)` on menu open and close;
  - `cs_audio_reset()` on teleport, reset (R), park (P) and swap (X);
  - an F3 line `AUDIO VOICES n  BANK KB n`, or `AUDIO OFF: NO SOUND BANK`.
- Modify: `check_car_sim.py` (`Machine.setup`):
  - serve the audio interface: `narm_audio_voices` returns 0 and records the
    table address and count; status is ready; underruns 0;
  - serve `narm_get_program_path` as `/car_sim.narm`;
  - serve `narm_file_size` and `narm_file_read` for `/car_sim.snd` from
    `programs/car_sim.snd`, or "not found" with `--no-sound-bank`.

**Interfaces:**
- Consumes: Task 3's rules and `struct CsBank`.
- Produces:
  - `int cs_audio_init()`: returns 1 with sound, 0 when silent;
  - `void cs_audio_frame(float dt)`;
  - `void cs_audio_mute(int on)`;
  - `void cs_audio_reset()`;
  - `float csVolMaster = 0.8f`, `float csVolEngine = 1.0f`,
    `float csVolEffects = 1.0f`.

**Steps:**

- [ ] **Step 1: Teach the harness the audio and file services.** Run
  `check_car_sim.py --frames 2 --scene 1` on the current program.
  Expected: still `PASS` (the program calls no audio yet).
- [ ] **Step 2: Implement `cs_audio.tch` and the integration:**
  - engine voices loop their sounds and are started only by
    `cs_engine_assign`'s `starts`;
  - effect loops start once at init and are controlled by gains;
  - impacts rotate over 3 voices;
  - a voice whose total gain is 0 keeps looping silently;
  - the mixer cost of silent voices is the firmware's; no stopping and
    restarting.
- [ ] **Step 3: Emulator, with the bank.** Run
  `check_car_sim.py --frames 3 --scene 1 --script 1 --warmup 60 --count --stats`.
  Expected:
  - `PASS`;
  - the harness reports 21 voices registered;
  - the frame's logic instructions rise by under 20k against the run
    before this task.
- [ ] **Step 4: Emulator, without the bank.** The same with
  `--no-sound-bank`. Expected: `PASS`, and the F3 frame shows
  `AUDIO OFF: NO SOUND BANK`.
- [ ] **Step 5: Build** with `powershell -ExecutionPolicy Bypass -File
  programs/build_car_sim.ps1`. Expected: it builds, and the SRAM sections
  still fit (fast data under 210,000 bytes).

### Task 5: AUDIO tab

**Files:**
- Modify: `cs_menu_rows.tch`:
  - `CS_TAB_AUDIO 3`, `CS_TABS 4`;
  - three number rows MASTER %, ENGINE % and EFFECTS % (0–100, step 5,
    defaults 80/100/100);
  - `cs_row_get/set/defaults` for them, writing the `csVol*` variables.
- Modify: `cs_menu.tch`: the tab bar for 4 tabs (about 100 px each plus
  `PAUSED ESC BACK`), with no overlap.
- Test: `tests/physics_test.c` `menu_checks`.

**Steps:**

- [ ] **Step 1: Write the failing checks:**
  - `cs_row_set(CS_TAB_AUDIO, master, 0, 0, 57)` gives `csVolMaster == 0.55`
    (snapped to 55);
  - `cs_tab_defaults(CS_TAB_AUDIO, 0)` restores 0.8, 1.0 and 1.0;
  - `cs_tab_rows(CS_TAB_AUDIO) == 3`.
- [ ] **Step 2: Run** the physics test. Expected: it fails to compile (no
  `CS_TAB_AUDIO`).
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run.** Expected: `PASS`.
- [ ] **Step 5: Screenshot.** Run `check_car_sim.py ... --define CS_MENU=1
  --define CS_MENU_TAB=3`, and also check `CS_MENU_TAB=0`. Expected: four
  tabs and `PAUSED ESC BACK` fit with no overlap. Send the screenshot.

### Task 6: Scripted drive preview, docs and final build

**Files:**
- Create: `tests/audio_preview.c`. It uses the physics, `cs_audio_rules.tch`,
  the runtime's per-frame logic (`cs_audio.tch` compiled with
  `audio_host.h`) and `host_mix.h`. It writes
  `build/car_sim/drive_preview.wav`. The script, at 60 frames per second:
  - idle for 2 s;
  - full throttle to 100 km/h with shifts;
  - lift off for 2 s;
  - a handbrake slide;
  - a 60 km/h wall hit;
  - and the other car passing at 80 km/h, 5 m to the side.
- Modify: `README.md`: a Sound section (bank, generator, rules, voices,
  AUDIO tab, preview, cost); the files table; the test defines
  (`--no-sound-bank`).
- Modify: memory note `car-sim-drive-lab.md`.

**Steps:**

- [ ] **Step 1: Render the preview.**
  `gcc -O2 -I.. tests/audio_preview.c -o audio_preview -lm && ./audio_preview`.
  Expected:
  - the WAV is written;
  - its peak is under full scale;
  - the program prints the rpm, gear and voice weights at each scripted
    event.
- [ ] **Step 2: Send it.** Send the WAV and the previews to the user to
  listen to.
- [ ] **Step 3: README and memory note.**
- [ ] **Step 4: Final checks:**
  - `audio_test`, `host_mix_test`, `physics_test` and
    `test_make_car_sounds.py`: all `PASS`;
  - the final build;
  - the emulator with and without the bank: `PASS`.
