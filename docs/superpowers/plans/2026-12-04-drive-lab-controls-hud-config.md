# DRIVE LAB Controls, HUD and Saved Settings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give DRIVE LAB a tap/hold ignition key, a looser and faster stick, rebindable controls, saved settings and a new compact HUD.

**Architecture:** The rules (E key, stick, bindings, config text, HUD numbers) are plain C in `.tch` files that host tests compile with gcc. `car_sim.tc` connects them to the keyboard, mouse, files and GPU. The HUD's art is made by a Python tool into a header and drawn as resident sprites.

**Tech Stack:** NARMCC C (`.tc`/`.tch`), NARM draw SDK, gcc host tests, Python (Pillow) tools, Unicorn + GPU oracle checks.

**Spec:** `docs/superpowers/specs/2026-12-04-drive-lab-controls-ignition-config-design.md`

## Global Constraints

- Never commit or push: the user commits. Each task ends with a copy of the changed files in this plan's `.superpowers/sdd/` workspace instead.
- No firmware, GPU, compiler or SDK change. No backward compatibility.
- New code and data stay out of fast memory (no `CS_HOT`) unless old HUD code frees as much. The build's `SRAM preference` total must stay at or below 364,000 of 372,736 bytes.
- `check_psram.py` must pass (0.5 ms). The HUD's records and instructions per frame must not exceed Task 1's baseline.
- Art is uploaded once and drawn from VRAM; it uploads again only after focus loss.
- `float` literals end in `f`. NARMCC rejects `float a, b;` in structs, string-pointer arrays and address constants in initializers.
- Audio code must not call `narm_micros`/`narm_millis`; a profiled frame reads `narm_micros` exactly 7 times.
- Host tests run from `programs/car_sim`: `gcc -O2 -std=c99 -I. tests/X_test.c -o <scratch>/X -lm`.
- Never claim a board result. Only the user tests on the board.

## Review Focus

1. E held while X switches cars: the other car must not crank or toggle. (Task 2)
2. A stall while E is already held from the last start: no crank until a new press. (Task 2)
3. A config file cut off mid-line, or with CRLF line ends, loads what it can. (Task 6)
4. The gear stick bound to a keyboard key, or throttle to a mouse button, works. (Task 4)
5. A redline changed from 5000 to 8000 keeps the rpm bar's red zone and scale right. (Task 9)

---

### Task 1: Baseline

**Files:** Create: `.superpowers/sdd/2026-12-04-drive-lab-controls-hud-config/progress.md` and `baseline/`

**Produces:** the numbers later tasks compare with.

- [ ] **Step 1:** Copy `programs/car_sim/`, `programs/car_sim.narm` and `programs/build_car_sim.ps1` to `baseline/`.
- [ ] **Step 2:** Run every host test, `check_psram.py`, and `check_car_sim.py --count` for scenes 1 and 4, each with and without `--define CS_LAYERS=15`. Expected: all pass.
- [ ] **Step 3:** Record in `progress.md` the HUD's share (full minus `CS_LAYERS=15`) of records, references, bytes and BUILD instructions, and the `SRAM preference` line.

### Task 2: E key

**Files:** Modify: `cs_drivetrain.tch:43-60`, `cs_physics.tch:186,423`, `cs_collide.tch:489-512`, `car_sim.tc:652`, `tests/audio_preview.c`; Test: `tests/drivetrain_test.c`

**Produces:**
- `#define CS_KEY_HOLD 0.3f` (seconds)
- `struct CsCar` fields `int keyPhase; float keyTime;` replace `starterLatch`
- `void cs_engine_key(struct CsCar *c, int down, int pressed, float dt)`
- `void cs_engine_key_cancel(struct CsCar *c)`: ends a press in progress, starter off

Phases: `CS_KEY_IDLE`, `CS_KEY_WAIT` (ignition on, engine dead, under 0.3 s), `CS_KEY_CRANK`, `CS_KEY_DONE` (the rest of this press does nothing). A press from IDLE: ignition off → on, DONE; firing → off, DONE; else WAIT. In WAIT: released → ignition off; firing → DONE; 0.3 s → CRANK. In CRANK: firing or released → starter off, DONE. Any release → IDLE. `down` without `pressed` in IDLE does nothing.

- [ ] **Step 1: Write the failing tests** in `drivetrain_test.c` (replace the old key tests; neutral, 1/240 s steps, `cs_engine_key` every 1/30 s):
  - `key_off_tap`: ignition off, 0.1 s press → ignition 1, starter never 1.
  - `key_off_hold`: ignition off, 2 s hold → ignition 1, starter never 1, engine not firing.
  - `key_on_tap`: ignition on, dead, 0.1 s press → ignition 0, starter never 1.
  - `key_on_hold`: starter 0 at 0.25 s, 1 at 0.4 s, firing within 1 s, starter 0 on the call after it fires; 1 s more of holding and the release leave ignition 1 and firing 1.
  - `key_release_early`: hold to 0.4 s in 6th with the brake on, release → starter 0, ignition 1, not firing.
  - `key_running_tap` and `key_running_hold` (2 s): ignition 0, firing 0, starter never 1.
  - `key_push_start`: firing set to 1 at 0.1 s of a hold → release leaves ignition 1.
  - `key_stall_while_held`: start with a hold, force a stall while still held → starter 0 until released and held again.
  - `key_switch_car`: `cs_engine_key_cancel` at 0.4 s, then `down` without `pressed` on the other car → that car's ignition and starter unchanged.
- [ ] **Step 2:** Run. Expected: compile error (four arguments), then FAIL.
- [ ] **Step 3:** Implement. Call `cs_engine_key_cancel` where a car is parked, reset or left with X, and when the menu opens. `cs_read_input` takes the frame's `dt`.
- [ ] **Step 4:** Run drivetrain, audio and physics tests. Expected: `PASS: all checks`. Rebuild `audio_preview`.
- [ ] **Step 5:** Snapshot.

### Task 3: Stick

**Files:** Modify: `cs_stick.tch`; Test: `tests/stick_test.c`

**Produces:**
- `CS_STICK_COUNTS 50`, `CS_STICK_PLAY_X 0.15f`, `CS_STICK_PLAY_Y 0.10f`
- `float csStickSens = 100.0f;` (percent, used by `cs_stick_move`)
- `int cs_stick_state(const struct CsStick *s)` → `CS_STICK_NEUTRAL` (|y| ≤ PLAY_Y), `CS_STICK_LOOSE`, `CS_STICK_ENGAGED`
- `struct CsStick` gains `int column;`: the column held while off the rail, -1 on it

- [ ] **Step 1: Write the failing tests** (port the old ones to `CS_STICK_COUNTS`):
  - `stick_play_x`: in 3rd, dx +1000 → `x` in [2.14, 2.15], gear 3; dx −2000 → `x` in [1.85, 1.86], gear 3.
  - `stick_play_y`: on the rail between columns (x = 1.5), dy ±20 counts then dx → |y| ≤ 0.10 and x still moves.
  - `stick_no_cross`: in 1st, 1000 moves of (+40, −3) → gear stays 1.
  - `stick_funnel`: x = 1.4 on the rail, 60 counts up → 1st or between, column 1; x = 1.3 → never column 2.
  - `stick_sensitivity`: 25 % needs 4 × the counts of 100 %; 400 % needs a quarter.
  - `stick_no_wall_jump`: at 400 %, one motion of (9000, −9000) from R's column never passes through a wall; every gear reachable at 25, 100 and 400 %.
  - `stick_state`: neutral, loose (y = 0.4) and engaged (y = 0.8) give the three states; engaged exactly when `cs_stick_gear` is not N.
- [ ] **Step 2:** Run. Expected: FAIL.
- [ ] **Step 3:** Implement. A piece moves at most 0.05 of a travel after the sensitivity; the piece cap still covers the longest motion.
- [ ] **Step 4:** Run. Expected: `PASS: all checks`. Snapshot.

### Task 4: Bindings

**Files:** Create: `cs_controls.tch`, `tests/controls_test.c`; Modify: `car_sim.tc` (`cs_read_input`, `cs_pressed`, help text)

**Produces:**
- Actions `CS_ACT_THROTTLE, BRAKE, LEFT, RIGHT, HANDBRAKE, IGNITION, STICK, LOOK_LEFT, LOOK_RIGHT, LOOK_UP, LOOK_DOWN, RECENTRE, CAMERA, DRIVETRAIN, SWITCH, PLACE, RESET, LOCK30`, count `CS_ACTIONS 18`
- `int csBind[CS_ACTIONS];` a HID usage, or `CS_BIND_MOUSE (0x100) | button bit`
- `int cs_bind_default(int action)`: W, S, A, D, Space, E, right button, arrows, V, C, T, X, P, R, L
- `int cs_bind_allowed(int code)`: not Esc, F1, F3, 1–9, Alt (0xe2, 0xe6), Windows (0xe3, 0xe7), left button, or a code with no name
- `int cs_bind_set(int action, int code)`: 0 when not allowed; swaps with the action that had it
- `const char *cs_bind_name(int code)`, `const char *cs_act_label(int action)`, `const char *cs_act_key(int action)` (config name)
- In `car_sim.tc`: `int cs_act_down(int action)`, `int cs_act_pressed(int action)`

- [ ] **Step 1: Write the failing tests** in `controls_test.c`: defaults are distinct and allowed; every allowed code 0x04–0xe7 has a name of at most 9 characters that the HUD font can draw; `cs_bind_set(THROTTLE, KEY_S)` swaps throttle and brake; a refused code changes nothing; setting an action to its own key changes nothing.
- [ ] **Step 2:** Run. Expected: FAIL (no file).
- [ ] **Step 3:** Implement; route every key in `cs_read_input` through `cs_act_down`/`cs_act_pressed`. Esc, F1, F3 and 1–9 stay direct. Relative mouse motion feeds the stick while `CS_ACT_STICK` is down, whatever it is bound to. Help text and the stall hint use `cs_bind_name`.
- [ ] **Step 4:** In the emulator, a test define `CS_BIND_TEST` binds throttle to the middle mouse button and the stick to F; a scripted run with those down drives off in 1st. Run the host test. Expected: PASS. Snapshot.

### Task 5: CONTROLS tab

**Files:** Modify: `cs_menu_rows.tch`, `cs_menu.tch`; Test: `tests/physics_test.c` (rows), `tests/controls_test.c`

**Consumes:** Tasks 3 and 4. **Produces:** `CS_TAB_CONTROLS 4`, `CS_TABS 5`, `CS_ROW_BIND 5`; rows 0–17 bindings, row 18 STICK SENSITIVITY % (25–400, step 5, default 100); `int csMenuBindRow = -1` while listening.

- [ ] **Step 1: Write the failing tests:** the sensitivity row clamps 10 → 25 and 999 → 400, snaps 63 → 65; DEFAULTS on the tab restores bindings and 100 %, and touches no other tab; all 19 rows end above y 442.
- [ ] **Step 2:** Run. Expected: FAIL.
- [ ] **Step 3:** Implement. A click on a binding listens ("PRESS A KEY"): the next key press, or mouse button press other than the click itself, calls `cs_bind_set`; Esc cancels without closing the menu; clicking elsewhere, changing tab or losing focus cancels; a refused key flashes "NOT ALLOWED". Tabs are 100 px wide with a 102 px step; "ESC" replaces "PAUSED  ESC BACK".
- [ ] **Step 4:** Render the tab in the emulator (idle, listening, after a swap) and look at the PNGs. Expected: no overlap. Run the host tests. Snapshot.

### Task 6: Config text

**Files:** Create: `cs_config.tch`, `tests/config_test.c`

**Consumes:** `cs_row_get/cs_row_set`, `csBind`, `csStickSens`, `csLock30`.
**Produces:** `#define CS_CONFIG_CAP 4096`, `int cs_config_write(char *out)` (length), `void cs_config_read(const char *text, int length)`

Format: `name=value` lines, `#` comments. Names `car1.mass` … `car2.paint` (RRGGBB hex), `physics.*`, `graphics.*`, `audio.*`, `controls.*` (binding code in decimal), `drive.lock30`. Numbers use the row's decimals.

- [ ] **Step 1: Write the failing tests:**
  - `config_round_trip`: change every row of both cars and tabs, all bindings, sensitivity and the lock; write, reset to defaults, read, write again → the two texts are identical.
  - `config_damaged`: unknown names, missing `=`, letters as a number, empty lines, CRLF, no final newline, a last line cut in half, 4,096 bytes of 0xFF → no crash; good lines before and after still apply.
  - `config_range`: `car1.mass=99999` → 2200; `car1.mass=1` → 800; `controls.throttle=41` (Esc) ignored.
  - `config_duplicate_binding`: two actions given one key → all 18 bindings stay distinct.
  - `config_size`: the longest text fits the cap.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement. **Step 4:** Run. Expected: PASS. Snapshot.

### Task 7: Config file

**Files:** Modify: `car_sim.tc`, `cs_menu.tch`, `check_car_sim.py` (file service: create, delete, rename, write)

**Produces:** `void cs_config_load(void)` before the first frame; `int cs_config_save(void)`: 1 saved or unchanged, 0 failed; `uint csSaveNoticeUntil`.

Save: skip when the text equals the last saved one; write `car_sim.new` whole, check the count, delete `car_sim.cfg`, rename. Load: `.cfg`, or `.new` when `.cfg` is missing. Called on menu close, QUIT and a close request. A failure keeps the old file and shows "SETTINGS NOT SAVED" for 8 s.

- [ ] **Step 1: Write the failing emulator checks** in `check_car_sim.py --config-test`: first run without a file → defaults, no write; change the mass and close the menu → `.cfg` holds it, no `.new` left; second run → the mass is read; closing unchanged → no write; write returning short → old `.cfg` intact and the notice drawn; only `.new` present → it is loaded.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement. **Step 4:** Run. Expected: PASS. Snapshot.

### Task 8: HUD art

**Files:** Create: `tools/make_hud.py`, `tools/test_make_hud.py`, `cs_hud_art.tch` (generated)

**Produces:** one RGB565 atlas `csHudArt` (at most 256 × 256) and, per piece, `#define CS_ART_<NAME>_X/Y/W/H`: `PANEL_L` (122 × 64, gate and grey gear letters baked in), `PANEL_R` (200 × 64, "km/h" and "rpm" baked in), `KEY_OFF/ON/START` (28 × 36), `GEAR_<R,1..6>` lit green (small), `KNOB_N/LOOSE/IN`, big digits and gear letters, speed digits, rpm digits, `CHIP` end caps and the chip font. Key colour 0xF81F; no piece uses it inside. Anti-aliased edges are blended onto the panel colour. Look: `docs/superpowers/specs/2026-12-04-drive-lab-hud-B.png` and `-states.png`. The right panel keeps the mockup's 200 × 64.

- [ ] **Step 1: Write the failing test** `test_make_hud.py`: the pieces are inside the atlas and do not overlap; every size above is exact; the output is identical on a second run; no font file is written; the header matches the tool's output.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement with Pillow's bundled Aileron. **Step 4:** Run. Expected: PASS. Look at the atlas as a PNG. Snapshot.

### Task 9: HUD drawing

**Files:** Create: `cs_hud.tch` (pure helpers), `tests/hud_test.c`; Modify: `car_sim.tc` (`cs_draw_hud`, `cs_draw_stick`, `cs_draw_tyres`, help and notices)

**Consumes:** Tasks 2, 3, 4, 7 and 8.
**Produces:**
- `int cs_hud_key(const struct CsCar *c)` → 0 off, 1 on, 2 start
- `int cs_hud_rpm(float rpm)`: rounded to 10
- `int cs_hud_rpm_full(float redline)`: redline + 1000
- `int cs_hud_segments(float rpm, float redline)` 0–32 and `int cs_hud_zone(int segment, float redline)` → 0 blue, 1 yellow (last 1,200 rpm below the redline), 2 red
- `int cs_hud_tyre_fill(float load)`: 0–18 px, 18 at 8,000 N; `uint cs_hud_tyre_colour(int contact, float slip)`: grey, green below 0.8, yellow below 1.25, red

Layout (B): left panel at (12, 404), right panel at (428, 404); chips on the top row (car with paint, drivetrain, camera; FPS and 30 LOCK on the right); notices as chips below it; F1 help as a panel in the same style. Lit rpm segments are drawn as at most three rectangles with one sprite for the gaps. F3 keeps its lines in the middle and hides no panel.

- [ ] **Step 1: Write the failing tests** for the helpers: rpm 5234 → 5230; redlines 5000, 7000 and 8000 put the first red segment at the redline within one segment; 0 rpm → 0 segments, full scale → 32, above → 32; tyre fill and colours at their limits; the key's three states.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement.
- [ ] **Step 4:** Emulator PNGs: neutral and ignition off; starter; loose stick; 3rd at speed; above the redline; three digits of speed and five of rpm; F1; F3; each notice; the bonnet camera. Look at each one and compare with the mockup.
- [ ] **Step 5:** `check_car_sim.py`: no art uploads after the first frame, and again only after focus loss. HUD records, references and BUILD instructions at or below Task 1's. `check_psram.py` and the fast-memory limit pass. Snapshot.

### Task 10: Docs and final checks

**Files:** Modify: `programs/car_sim/README.md` (controls, gearbox, menu, HUD, saved settings, file table, limits), `programs/build_car_sim.ps1` if a tool step is needed

- [ ] **Step 1:** Update the README: plain language, the E table, the CONTROLS tab, `car_sim.cfg`, the HUD and the art tool.
- [ ] **Step 2:** Run every host test, `check_car_sim.py` (scenes 1, 3 and 4, with and without the sound bank, `--config-test`), `check_psram.py` and the SDK checks. Expected: all pass.
- [ ] **Step 3:** Build `programs/car_sim.narm`; record its size, SRAM use and SHA-1.
- [ ] **Step 4:** Final whole-change review against this plan's baseline, then the board checklist for the user: the 0.3 s tap, the feel of the stick, rebinding, a power cycle, the HUD's look.
