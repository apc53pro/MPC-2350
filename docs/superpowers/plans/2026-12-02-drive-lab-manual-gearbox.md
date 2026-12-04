# DRIVE LAB Manual Gearbox Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** DRIVE LAB's car is driven with a manual gearbox. The player moves an
H-pattern stick on the HUD with the mouse while holding the right mouse
button. The engine is a physical spinning mass that can stall and over-rev,
and it is started and stopped with E. Starter creep and push starts work.

**Architecture:**
- **Drivetrain:** a new `cs_drivetrain.tch` owns the engine's own speed, the
  invisible clutch (locked or slipping), the ignition and the starter.
  `cs_car_step` calls it in place of today's automatic box and launch clutch.
- **Stick:** a new `cs_stick.tch` turns mouse counts into a stick position
  and a selected gear, as pure functions.
- **Game side:** `car_sim.tc` reads the input and draws the HUD.
- **Sound:** sound gains a starter loop and follows the engine's own speed.

**Tech Stack:** NARM C subset (NARMCC), host tests with gcc/g++ (C99),
Python 3 + numpy for the sound bank tool, the Unicorn/GPU-oracle harness
`check_car_sim.py`.

**Spec:** `docs/superpowers/specs/2026-12-02-drive-lab-manual-gearbox-design.md`

Paths below are relative to `programs/car_sim` unless they start with
`programs/` or `docs/`. Run host tests from `programs/car_sim`.

## Global Constraints

**Rules:**
- Nothing is committed. The user commits, so where a task's last step would
  commit, it lists the changed files instead.
- **NARM C subset:**
  - no struct assignment;
  - one field per line in struct definitions;
  - no address constants in global initializers;
  - no global arrays of string pointers;
  - `f` suffixes on float literals.
- The audio code must not call `narm_micros` or `narm_millis`. `check_car_sim.py`
  splits F3 stages by exactly 7 micros calls per profiled frame.
- There is no backward compatibility. Replace the automatic, reverse-by-holding-S
  and `shiftTimer` outright, and port every caller.
- `CS_HOT` (`__prefer_sram`) goes on per-step and per-frame functions. The
  SRAM data+bss total must stay under 210,000 bytes (it is 207,712 now, from
  the build's "SRAM preference" line).
- Physics runs at `csStepHz` 240 or 120. Every drivetrain test runs at both
  rates.

**Values fixed by the spec:**

| Quantity | Value |
| --- | --- |
| Idle | 900 rpm (`CS_IDLE_RPM`) |
| Redline | 7,000 rpm (`csRedline`); the limiter cuts combustion above redline + 200 |
| Engine inertia | `CS_ENGINE_INERTIA` (0.16) |
| Firing speed | about 200 rpm (`CS_FIRE_RPM`, the builder's number) |
| Clutch opens (off the throttle) | when the gearbox side would pull the engine below idle + 100 |
| Clutch closes again | when the gearbox side turns above idle + 300 rpm, or the throttle is pressed |
| Pull-away ramp | about 0.8 s, from open to full capacity |
| New gear while moving | closes over about 0.15 s |
| Gear engages | at 70% of the stick's column travel |
| Gate | R \| 1 2 \| 3 4 \| 5 6. R up in the left column; its down slot is blocked; 1, 3 and 5 up; 2, 4 and 6 down |

**Keys:**
- W: throttle, in every gear (R drives backwards).
- S: brake, in every gear.
- Space: handbrake.
- E: hold to crank. Pressing it while the engine is firing turns the
  ignition off.
- Right mouse button: hold to move the stick.

**Start states:**
- **Program start and R:** ignition on, idling, neutral.
- **The other car at program start:** ignition off, stopped, neutral,
  handbrake on.
- **X and P:** the car you leave keeps its gear, ignition, engine and
  handbrake.

## Review Focus

1. **Gear changed during a physics step boundary at 120 Hz while the clutch is
   locked and the engine is near the firing speed.** Expected: no NaN, no
   negative rpm, no oscillation between locked and slipping. Test: Task 2,
   `dt_shift_storm`, which changes gear every 3 steps for 5 s at both rates.
2. **E held through a successful start.** Expected: once the engine fires,
   holding E further changes nothing (the starter adds no torque above its
   free speed), and releasing E does not stop the engine. Test: Task 3,
   `dt_starter_held_after_catch`.
3. **E pressed while cranking a stalled engine** (not firing). Expected: it
   keeps cranking; only a press while firing turns the ignition off.
   Test: Task 3, `dt_key_press_while_cranking`.
4. **The right mouse button held while the Esc menu opens or focus is lost.**
   Expected: the stick stops following the mouse, the camera does not jump,
   and the gear stays. Test: Task 5, `stick_release_on_menu` (host, through
   `cs_stick_input`).
5. **The driven car asleep.** The other car (left idling in neutral) falls
   asleep; its sound must not hold a spinning-down pitch. Expected: a car
   whose engine speed is changing never sleeps. Test: Task 4,
   `dt_sleep_only_steady`.

---

### Task 1: Manual gear selection, W/S controls, no automatic

**Files:**
- Modify: `cs_physics.tch`
  - struct CsCar: remove `shiftTimer` and `inReverseHold`; `gear` gains
    neutral;
  - the macros (`csShiftTimer`, `csInReverseHold` go);
  - `cs_car_reset`;
  - `cs_update_controls` (lines ~429–482);
  - `cs_car_step`, where it reads `csGearRatio[csGear]`.
- Modify: `tests/physics_test.c`: a scripted test driver; `launch` (line 76)
  and `handbrake_turn` (line 136) use it.
- Test: create `tests/drivetrain_test.c`.

**Interfaces:**
- Produces:
  - `#define CS_GEAR_N (-1)` and `#define CS_GEAR_R 0`; forward gears are
    1..6, and `csGearRatio[]` is unchanged;
  - `void cs_select_gear(struct CsCar *c, int gear)`: the only way gears
    change. It accepts `CS_GEAR_N`, `CS_GEAR_R` and 1..6, and ignores
    anything else;
  - `float cs_gear_ratio(const struct CsCar *c)` returns 0 in neutral,
    otherwise `csGearRatio[gear] * finalDrive`;
  - in `tests/drivetrain_test.c`: `static void test_driver(void)`, which upshifts
    through `cs_select_gear` when the engine passes 6,700 rpm in 1..5 with the
    throttle held, and pulls away in 1st.

- [ ] **Step 1: Write the failing tests** in `tests/drivetrain_test.c`.

  - **Header:** a copy of physics_test.c's includes and `check()`/`run()`
    helpers.
  - **`main`:** runs every check at 240 Hz then at 120 Hz.
  - **The checks:**
    - `dt_neutral_no_drive`: reset, `cs_select_gear(csC, CS_GEAR_N)`, full
      W for 3 s; |speed| < 0.1 m/s.
    - `dt_reverse_with_w`: `CS_GEAR_R`, full W for 3 s; `csSpeed < -2.0f`.
    - `dt_s_brakes_in_reverse`: in R at -5 m/s, S only; |speed| < 0.5 m/s
      within 3 s, and the speed never turns positive.
    - `dt_s_never_selects_reverse`: in 1st at a standstill, S held for 2 s;
      `csGear == 1`.
    - `dt_gear_stays`: in 3rd, full W for 20 s; `csGear == 3`, because nothing
      shifts on its own.

- [ ] **Step 2: Run it to make sure it fails**

  Run: `gcc -O2 -std=c99 -I.. tests/drivetrain_test.c -o ../../build/car_sim/drivetrain_test -lm && ../../build/car_sim/drivetrain_test`
  Expected: a compile error, because `cs_select_gear` and `CS_GEAR_N` are
  not defined.

- [ ] **Step 3: Implement it in `cs_physics.tch`.**

  - Remove the automatic gearbox, `CS_SHIFT_UP_RPM`, `CS_SHIFT_DOWN_RPM`,
    `CS_SHIFT_TIME`, and the reverse swap and hold logic.
  - `cs_update_controls` now does only this: `tThrottle = csInThrottle`,
    `tBrake = csInBrake`, the pedal rates, and steering as today.
  - `cs_car_reset` sets `gear = CS_GEAR_N`.
  - `cs_car_step` uses `cs_gear_ratio()`. In neutral there is no axle drive
    and no reflected inertia. The existing launch-clutch block stays for now
    (Task 2 replaces it).

- [ ] **Step 4: Port the callers.**
  - `tests/physics_test.c`:
    - add the same `test_driver()`, called each step in `launch`,
      `braking`, `skidpad`, `handbrake_turn` and `launch_time`, wherever
      the throttle is driven;
    - each of those starts with `cs_select_gear(csC, 1)`;
    - `check("RWD: gear after 60 s", ...)` stays at 6, because the driver
      reaches 6th.
  - `tests/audio_test.c` lines 295–299: the shift test reads
    `csCars[0].gear` changes, not `shiftTimer`.
  - `cs_audio_rules.tch` lines 354 and 384: remove the `shiftTimer`
    conditions.
  - `tests/audio_preview.c`, `tests/audio_crash_test.c`: replace
    `csGear = n` with `cs_select_gear(csC, n)`, and shift with the same
    driver rule in the full-throttle run.
  - `car_sim.tc` `cs_script`: scripts 1–4 call `cs_select_gear(csC, 1)` on
    frame 0 and use the 6,700 rpm upshift rule.

- [ ] **Step 5: Run everything.**

  Run, from `programs/car_sim`:
  ```
  gcc -O2 -std=c99 -I.. tests/drivetrain_test.c -o ../../build/car_sim/drivetrain_test -lm && ../../build/car_sim/drivetrain_test
  gcc -O2 -std=c99 -I.. tests/physics_test.c -o ../../build/car_sim/physics_test -lm && ../../build/car_sim/physics_test
  gcc -O2 -std=c99 -I.. tests/audio_test.c -o ../../build/car_sim/audio_test -lm && ../../build/car_sim/audio_test
  ```
  Expected: each one prints `PASS: all checks`.
  - **0–100 times:** if a time moves because of the driver's shift timing,
    widen that range only. Ledger it as a ruling with the old and new
    numbers.

- [ ] **Step 6: List the changed files** (no commit).

---

### Task 2: The engine as a spinning mass, and the invisible clutch

**Files:**
- Create: `cs_drivetrain.tch`, included by `cs_physics.tch` after the engine
  torque function.
- Modify: `cs_physics.tch`:
  - struct CsCar fields;
  - `cs_engine_torque` (line 416);
  - `cs_car_step` (lines ~756–790): the launch-clutch block is replaced.
- Test: `tests/drivetrain_test.c`.

**Interfaces:**
- Consumes: `cs_select_gear` and `cs_gear_ratio` (Task 1).
- Produces (struct CsCar fields, one per line):
  - `float engineRpm;`: now a state, the engine's own speed, never below 0;
  - `int firing;`: 1 while combustion runs;
  - `int ignition;`: Task 3 drives it; Task 2 sets it to 1 in reset;
  - `float clutchCap;`: the capacity, 0..1 of `CS_CLUTCH_MAX_TORQUE`;
  - `float clutchRate;`: the capacity per second while it closes;
  - `int clutchLocked;`
  - `int clutchOpened;`: the "opened for you" latch, which gives the
    hysteresis.
- Produces (functions):
  - `CS_HOT float cs_engine_torque(float rpm, float throttle)` covers
    combustion plus pumping, for `rpm >= CS_FIRE_RPM`. The full-load curve
    falls linearly from its idle value to 0 at `CS_FIRE_RPM`.
  - `CS_HOT float cs_engine_friction(float rpm)` covers friction and
    compression. It opposes rotation. Near 0 rpm it is a breakaway torque
    `CS_ENGINE_BREAKAWAY`, applied as a steep viscous term below
    `CS_BREAKAWAY_RPM`.
  - `CS_HOT void cs_clutch_update(float dt, float gearboxRpm)` sets
    `clutchCap`, `clutchRate` and `clutchOpened` by the spec's rules.
  - `CS_HOT void cs_drivetrain_step(float dt, float gearboxRpm, float *axleTorque, float *reflectedInertia)`
    integrates the engine and returns what `cs_car_step` applies to the
    driven wheels.

- [ ] **Step 1: Write the failing tests** in `tests/drivetrain_test.c`.

  Each test starts from reset (the engine is firing at idle, neutral). It
  selects the gear, then drives on the flat straight at (300, -900) facing
  +z, unless the test says otherwise.

  - **Pulling away from rest:**
    - `dt_pull_away_1st_2nd`: in 1st, full W for 3 s; `firing` and
      speed > 15 km/h. In 2nd, the same, with speed > 8 km/h.
    - `dt_pull_away_tall_stalls`: in 4th, 5th and 6th each, full W from
      rest; `firing == 0` within 3 s.
  - **Lugging:**
    - `dt_lug_6th_20_stalls`: rolling at 20 km/h in 6th
      (`csVel[2] = 20/3.6`, wheel spin matched), full W; `firing == 0`
      within 3 s.
    - `dt_6th_50_pulls`: at 50 km/h in 6th, full W for 3 s; speed rises and
      the engine is still `firing`.
  - **Braking to a stop:**
    - `dt_brake_to_stop_in_3rd`: at 50 km/h in 3rd, W released, full S until
      stopped, plus 2 s; the engine is `firing` and its rpm is within ±150 of
      idle.
    - `dt_clutch_hysteresis`: coasting in 1st from 20 km/h to a stop with
      neither W nor S; `clutchOpened` changes from 0 to 1 exactly once (count
      the transitions).
  - **Handbrake turn:** `dt_handbrake_turn_w_held`: in 2nd at about 40 km/h,
    W held, handbrake plus full steer for 1.2 s, then the handbrake released
    with W still held for 2 s; the engine stays `firing` throughout and the
    speed rises again.
  - **Over-rev:** `dt_overrev_1st_at_100`: coasting at 100 km/h in neutral, then
    1st selected.
    - The peak `engineRpm` exceeds redline + 1,000.
    - The speed after 1 s is lower than the same run left in neutral.
    - Every value stays finite.
  - **Wrong direction:** `dt_reverse_while_rolling_forward`: at 30 km/h in
    2nd, R selected, W released; finite, and `engineRpm` stays ≥ 0. The
    stall is allowed.
  - **Parked in gear:**
    - `dt_parked_in_gear_moderate_slope`: engine stopped
      (`ignition = 0; engineRpm = 0; firing = 0`), in 1st, no handbrake,
      facing up the 11° side slope at (38, 85) heading +x; creep over 10 s
      under 0.25 m.
    - `dt_parked_in_gear_steep`: the same on the steepest flank of the hill at
      (60, 30) (find a point whose ground normal's y is at most 0.94, which
      is 20° or more); it creeps more than in the moderate case.
  - **Stability:** `dt_shift_storm`: in 2nd at 30 km/h, cycling the gear
    N, 1, 2, 3 every 3 steps for 5 s with W toggling every 7 steps; finite,
    `engineRpm >= 0`, and the locked/slipping flips number fewer than one per
    2 steps on average.

- [ ] **Step 2: Run it to make sure it fails.** Run the drivetrain_test
  command from Task 1. Expected: a compile error on `firing` and
  `clutchOpened`.

- [ ] **Step 3: Implement `cs_drivetrain.tch`** and wire it into `cs_car_step`.

  The algorithm, per step:

  ```
  gearboxRpm = driven-wheel spin (share-weighted) * cs_gear_ratio * 60/2pi
  throttleEff = throttle; if firing: throttleEff = max(throttle, idle governor
      ramp (idle - rpm) / 200 clamped 0..1)
  Te = firing ? cs_engine_torque(rpm, throttleEff) : 0;
  Te += starter torque (Task 3; 0 here)
  Tf = cs_engine_friction(rpm)
  cs_clutch_update(dt, gearboxRpm)            // capacity, from the spec's rules
  neutral or clutchCap == 0: free engine: rpm += (Te - Tf) / I * dt; no axle
  locked:   engine rides with the wheels: rpm = gearboxRpm;
            axleTorque = (Te - Tf) * ratio * CS_DRIVELINE_EFF;
            reflectedInertia = I * ratio^2;
            unlock if |Te - Tf - I * alphaGearbox| > capacity torque
            (alphaGearbox from the last step's gearboxRpm change)
  slipping: Tc = capacity torque toward the slower side;
            rpm += (Te - Tf - Tc) / I * dt;
            axleTorque = Tc * ratio * eff;
            lock when (rpm - gearboxRpm) changes sign within the step
  rpm = max(rpm, 0); firing = ignition && rpm >= CS_FIRE_RPM (firing stops
      below CS_FIRE_RPM - 20, for hysteresis)
  ```

  **`cs_clutch_update`, in this order:**
  1. Neutral: cap 0, not locked.
  2. Not firing: cap 1, `clutchOpened = 0`.
  3. W held, and the handbrake (`inHandbrake`) or brake (`brake > 0.5`) holds
     the gearbox side below idle: cap 0, opened.
  4. W up, locked, and gearboxRpm < idle + 100: cap 0, `clutchOpened = 1`.
  5. Opened, and (W pressed, or gearboxRpm > idle + 300): start closing at
     1/0.8 s⁻¹; `clutchOpened = 0`.
  6. A gear just selected while |speed| > 1 m/s: cap from 0 at 1/0.15 s⁻¹.

  **Reset:** `cs_car_reset` sets `ignition = 1`, `firing = 1`,
  `engineRpm = CS_IDLE_RPM`, the clutch open and `clutchOpened = 1`.

- [ ] **Step 4: Run the drivetrain, physics and audio tests** (the commands
  from Task 1 Step 5).

  Expected: `PASS: all checks` for each. Tune `CS_FIRE_RPM`, the low-rpm
  curve, `CS_CLUTCH_MAX_TORQUE`, `CS_ENGINE_BREAKAWAY` and
  `CS_BREAKAWAY_RPM` against the targets. Ledger each final value.

- [ ] **Step 5: List the changed files.**

---

### Task 3: Ignition, starter, push start

**Files:**
- Modify: `cs_drivetrain.tch` and `cs_physics.tch` (fields and macros).
- Test: `tests/drivetrain_test.c`.

**Interfaces:**
- Consumes: Task 2's fields and `cs_drivetrain_step`.
- Produces:
  - fields `int inStarter;` (E held this step, set by the game) and
    `int starterLatch;` (E pressed while firing: no cranking until E is
    released);
  - `void cs_engine_key(struct CsCar *c, int down, int pressed)`, called once
    per frame with E's state and its press edge:
    - a press while firing sets `ignition = 0` and `starterLatch = 1`;
    - `down` while not latched sets `ignition = 1` and `inStarter = 1`;
    - release clears the latch and `inStarter`;
  - `CS_HOT float cs_starter_torque(float rpm)`: falls linearly from
    `CS_STARTER_STALL_TORQUE` at 0 to 0 at `CS_STARTER_FREE_RPM`, and is never
    negative.

- [ ] **Step 1: Write the failing tests.**

  Each starts from a stalled state: `ignition = 1`, `firing = 0`,
  `engineRpm = 0`, at rest. "Hold E" means `cs_engine_key(csC, 1, first)`
  every frame (1/60 s) while stepping.

  - **Starter:**
    - `dt_starter_neutral`: neutral, hold E; `firing` within 1.0 s, then
      rpm within ±150 of idle 2 s after E is released.
    - `dt_starter_first_creeps`: in 1st, flat, hold E for up to 2.5 s; the car
      moved forward (> 0.05 m) and `firing` within 2.5 s.
    - `dt_starter_sixth_fails`: in 6th, flat, hold E for 3 s; `firing == 0`,
      the peak `engineRpm < CS_FIRE_RPM`, and the distance moved is greater
      than 0 but less than `dt_starter_first_creeps`'s distance at the same
      time.
    - `dt_starter_uphill_tall`: in 4th, facing up the 11° slope at (32, 85)
      heading +x, hold E for 5 s; never `firing`.
    - `dt_starter_held_after_catch`: neutral, hold E for 3 s; it fires, the
      rpm settles at idle ±150, and releasing E leaves it firing.
  - **The key:**
    - `dt_key_press_while_cranking`: neutral, ignition on, not firing.
      Press, hold for 0.3 s and press again (release in between); it is still
      cranking (`inStarter`) and `ignition == 1`.
    - `dt_key_off_while_driving`: in 3rd at 60 km/h, firing; press E once.
      Then `ignition == 0`, it stops firing, `engineRpm` follows the road (the
      clutch is locked, by the not-firing rule), and the car slows faster
      than in neutral.
  - **Push start:**
    - `dt_push_start`: stalled, ignition on, 2nd, rolling at 15 km/h; it is
      `firing` within 1 s.
    - `dt_push_no_ignition`: the same with `ignition = 0`; never firing, and
      the car slows faster than in neutral.
  - **Two cars:** `dt_push_by_other_car`: car 1 stalled in 2nd with the
    ignition on and the handbrake off; car 0 (in `csActive`) hits its back at
    20 km/h through `cs_world_step`. Car 1 is `firing` within 2 s.

- [ ] **Step 2: Run it to make sure it fails.** Expected: a compile error on
  `cs_engine_key`.

- [ ] **Step 3: Implement it.** The starter torque joins `Te` in
  `cs_drivetrain_step` while `inStarter`. `firing` follows only
  `ignition && rpm >= CS_FIRE_RPM`. Tune `CS_STARTER_STALL_TORQUE` and
  `CS_STARTER_FREE_RPM` (free speed above `CS_FIRE_RPM`) against the targets,
  and ledger the values.

- [ ] **Step 4: Run the three host tests.** Expected: PASS.

- [ ] **Step 5: List the changed files.**

---

### Task 4: Cars keep their state; sleeping

**Files:**
- Modify:
  - `cs_collide.tch`: `cs_park` (line 473) and the sleep rule in
    `cs_world_step` (lines ~486–495);
  - `car_sim.tc`: `cs_switch_car` (line 242), `cs_place_other` (line 255),
    and the start-up at line ~780.
- Test: `tests/drivetrain_test.c`.

**Interfaces:**
- Consumes: Task 3's `ignition`, `firing`, `engineRpm` and `cs_engine_key`.
- Produces:
  - `void cs_park(struct CsCar *c)` now means "nobody drives it": inputs 0,
    `inStarter = 0`, and the handbrake left as it was;
  - `void cs_engine_off(struct CsCar *c)`: ignition 0, rpm 0, not firing,
    neutral. It is used for the other car at start-up, together with
    `inHandbrake = 1`;
  - `void cs_car_move(float x, float z, float dx, float dz)` is
    `cs_car_reset` for the current car, but it keeps `gear`, `ignition`,
    `firing`, `engineRpm`, `inHandbrake` and the clutch fields. With the car
    at rest, the clutch opens if the engine is firing. It is used by
    `cs_teleport` and `cs_place_other`. R (`cs_reset_here`) keeps the full
    reset: idling, neutral.

- [ ] **Step 1: Write the failing tests.**
  - `dt_sleep_only_steady`: car 1 not active, ignition off, spinning down from
    2,000 rpm in neutral at rest; it does not sleep before
    `engineRpm == 0`. With the engine idling steadily in neutral, it sleeps
    after 1 s at rest.
  - `dt_park_keeps_state`: set car 0 to 2nd, stalled, ignition on,
    handbrake off; `cs_park(&csCars[0])`; gear, ignition and handbrake are
    unchanged.
  - `dt_move_keeps_engine`: firing in 3rd, then `cs_car_move` elsewhere; it
    is still firing in 3rd, at rest, and 1 s later still firing (the clutch
    opened, no stall).

- [ ] **Step 2: Run it to make sure it fails.** Expected: FAIL in both.

- [ ] **Step 3: Implement it.**
  - **Sleep rule:** sleep needs rest *and* (`engineRpm == 0`, or firing with
    |rpm − idle| < 20 and the clutch open or neutral).
  - **Asleep:** a sleeping car's engine is not stepped. Its idle is steady,
    so its sound stays right.
  - **`cs_switch_car` and `cs_place_other`:** they no longer pull the handbrake
    and no longer force `inHandbrake = 0` on the car you enter.
    `cs_place_other` and `cs_teleport` use `cs_car_move`.
  - **Start-up:** car 1 gets `cs_engine_off` plus the handbrake. Car 0 gets
    reset (idling, neutral).

- [ ] **Step 4: Run the three host tests.** Expected: PASS.

- [ ] **Step 5: List the changed files.**

---

### Task 5: Gear stick, keys and HUD

**Files:**
- Create: `cs_stick.tch` (pure functions, no NARM calls).
- Modify: `car_sim.tc`:
  - input at lines ~560–610: the right button, E and the camera;
  - `cs_draw_hud` (line 493);
  - the help text (line ~537);
  - the header comment.
- Test: create `tests/stick_test.c`.

**Interfaces:**
- Consumes: `cs_select_gear` and `cs_engine_key`.
- Produces:
  - `struct CsStick { float x; float y; }` (one per car, in a
    `csSticks[CS_CARS]` array in `cs_stick.tch`):
    - `x` runs 0..3 across the columns R, 1/2, 3/4 and 5/6, and is
      continuous along the neutral rail;
    - `y` runs −1 (down) to +1 (up), and is 0 on the rail.
  - `void cs_stick_move(struct CsStick *s, float dx, float dy)` takes mouse
    counts. Full column travel is `CS_STICK_COUNTS` counts (start at 120).
    The stick moves sideways only while |y| < 0.05 (snapping to the rail),
    and up or down only within 0.08 of a column centre. Down is blocked in
    column 0.
  - `int cs_stick_gear(const struct CsStick *s)` returns `CS_GEAR_N`
    unless |y| ≥ 0.7 within 0.08 of a column centre. Otherwise: R (column 0
    up), 1/2, 3/4, 5/6.
  - `void cs_stick_input(struct CsStick *s, int held, float dx, float dy, float *camDx, float *camDy)`:
    while held, the motion goes to the stick and the camera gets 0;
    otherwise the camera gets the motion.

- [ ] **Step 1: Write the failing tests** in `tests/stick_test.c`.

  Build: `gcc -O2 -std=c99 -I.. tests/stick_test.c -o ../../build/car_sim/stick_test -lm`.
  The checks:
  - `stick_gate_path`: from neutral at x = 1, moving up 120 counts gives
    gear 1; 240 down gives gear 2; up to the rail, right 1 column and up
    gives 3.
  - `stick_blocked`: down in column 0 stays N; sideways while in a gear does
    not move x.
  - `stick_threshold`: at y = 0.69, N; at y = 0.70, gear.
  - `stick_r`: left to column 0 then up gives `CS_GEAR_R`.
  - `stick_release_on_menu`: with `held = 0`, the motion goes to the camera
    and the stick and gear are unchanged.
  - `stick_stays`: the gear is unchanged after release with no motion.

- [ ] **Step 2: Run it to make sure it fails.** Expected: a compile error,
  because `cs_stick.tch` is missing.

- [ ] **Step 3: Implement `cs_stick.tch`, then wire `car_sim.tc`.**
  - **Mouse input:** `narm_mouse_get_state(&st)` gives
    `held = (st.buttons & NARM_MOUSE_BUTTON_RIGHT) && !csMenuOpen && focused`.
    Mouse motion goes through `cs_stick_input`, and the result's camera part
    goes to `csMouseDx`/`csMouseDy`.
  - **Gear:** each frame, `cs_select_gear(csC, cs_stick_gear(&csSticks[csActive]))`.
    R (`cs_reset_here`) puts that car's stick back to neutral (x = 1,
    y = 0). Teleports and swaps keep the stick.
  - **E key:** `cs_engine_key(csC, narm_key_down(NARM_KEY_E), cs_pressed(<free slot>, NARM_KEY_E))`.
    E applies only to the driven car.
  - **Physics steps:** they read `csC->inStarter` from the frame's input.
  - **HUD:**
    - the gear letter shows N, R or 1–6;
    - the tachometer is scaled to 10,000 rpm, so an over-rev shows in red;
    - "STALLED - E START" while `ignition && !firing`; "ENGINE OFF" while
      `!ignition`; these sit at y 110, x 16, avoiding the IMPACT line at
      x 220;
    - the H-pattern sits bottom-left, about 100×80 px from x 16, y 360:
      gate rectangles, labels at scale 2, and the knob 10×10, brighter while
      held.
  - **Text:** the help text lists W, S, E, holding the right mouse button,
    and the stick. The header comment matches.

- [ ] **Step 4: Run the stick test, then build and run the emulator.**

  Run:
  - `../../build/car_sim/stick_test`
  - from the firmware root:
    ```
    powershell -ExecutionPolicy Bypass -File programs/build_car_sim.ps1
    PYTHONPATH=build/mmbasic-gpu/python python programs/car_sim/check_car_sim.py --gpu ../../Tang_Nano_20K_GPU/Nano-20K-GPU --replay build/draw-sdk/replay_frames.exe --frames 3 --scene 1 --script 1 --warmup 90 --camera 0 --stats
    ```

  Expected:
  - `PASS: all checks`;
  - the build prints an SRAM data+bss total under 210,000;
  - `PASS DRIVE LAB`;
  - the frame PNGs in `build/car_sim/frames` show the H-pattern and the
    gear. Look at one.

- [ ] **Step 5: List the changed files.**

---

### Task 6: Sound: starter loop, engine below idle, no shift dip

**Files:**
- Modify:
  - `tools/make_car_sounds.py`: a `STARTER = 9` effect loop; a `starter()`
    generator; `"starter"` in `RECORDABLE`; a high-pass of 0 for it.
  - `tools/test_make_car_sounds.py`: the effect ids are 1..9, and the starter
    is a seamless loop.
  - `cs_audio_rules.tch`:
    - `CS_SND_STARTER 9`, and `effect[10]` in `CsBank`;
    - `cs_bank_parse` accepts ids 1..9 and requires 1–4 and 9 to loop;
    - the engine gains below.
  - `cs_audio.tch`: `CS_CAR_VOICES` 10 (`CS_V_STARTER 9`), `CS_VOICES` 23,
    `CS_V_IMPACT` 20; the starter voice is set per frame.
  - `check_car_sim.py`, `tests/audio_test.c` and `tests/audio_crash_test.c`:
    the voice counts.
- Test: `tests/audio_test.c` and `tools/test_make_car_sounds.py`.

**Interfaces:**
- Consumes: the `firing`, `ignition`, `inStarter` and `engineRpm` fields.
- Produces:
  - `CS_HOT float cs_engine_level(const struct CsCar *c)`: 1 while firing.
    While not firing it is `min(1, engineRpm / CS_IDLE_RPM) * 0.6f` (a
    mechanical turnover, falling to 0 at 0 rpm).
  - The CsCarSound throttle target is 0 while not firing.
  - `CsCarSound` gains `float starter;` (0..1, following `inStarter` with
    5 ms attack and release).

- [ ] **Step 1: Write the failing tests.**
  - **Bank tool:**
    - the `effect ids 1..9 once each` check;
    - `starter loop seamless`, covered by the loop check;
    - recording `sounds/starter.*` replaces it (reuse the recording test's
      pattern with name `"starter"`).
  - **`tests/audio_test.c`:**
    - `rules_engine_level_stall`: firing gives 1; not firing at 450 rpm gives
      0.3 (±0.01); at 0 rpm gives 0;
    - `rules_starter_follows_key`: `inStarter` 1 for 0.1 s gives
      `starter ≥ 0.99`; then 0 for 0.1 s gives `≤ 0.01`;
    - `rules_no_onthrottle_when_dead`: not firing with throttle 1 gives a
      smoothed throttle share of 0 after 0.3 s;
    - `parse` with ids 1..9, and the bad-bank cases include a missing
      id 9.

- [ ] **Step 2: Run them to make sure they fail.**

  Run: `python tools/test_make_car_sounds.py` and the audio_test build.
  Expected: FAIL on the id count, and a compile error on
  `cs_engine_level`.

- [ ] **Step 3: Implement it.**
  - **Generated starter:** a 0.6 s loop of a ~180 Hz geared whine with
    harmonics and light noise, built circularly like the other loops.
  - **The starter voice's gain:** `starter × effectVolume × CS_MIX_STARTER`
    (start at 0.9), with pitch 1.
  - **Engine voices:** their gains are multiplied by `cs_engine_level`.
  - **Rebuild the bank** with `python tools/make_car_sounds.py`. The squeal
    recording stays in use.

- [ ] **Step 4: Run all host tests, the crash test, the preview and the
  emulator** (with and without the bank).
  - `audio_crash_test`: PASS, peaks ≤ 29,000.
  - `audio_preview`: PASS, 0 rejections.
  - The emulator prints "23 voices registered".

- [ ] **Step 5: List the changed files.**

---

### Task 7: Scripts, previews, docs and final checks

**Files:**
- Modify:
  - `tests/audio_preview.c`: its drive starts with a crank from stalled in
    neutral (E held until it fires), shifts by the test driver, and adds a
    stall in 4th from rest;
  - `README.md`: the controls, the "Gearbox and engine" section, the HUD, the
    tests table and the limits;
  - the memory note `car-sim-drive-lab.md`.
- Test: every suite.

- [ ] **Step 1: Update `audio_preview.c`.** Render
  `build/car_sim/drive_preview.wav`. Expected: `PASS`, a peak under 32,767
  and 0 rejections. The printed events include "fires" and "stall".

- [ ] **Step 2: Write the README.**
  - **"Gearbox and engine" section:**
    - the controls table;
    - the gate drawing in text;
    - the engine/clutch model in a few lines;
    - the clutch rules with their numbers;
    - the starter, the push start and ignition off;
    - the start states;
    - the tuned constants.
  - **Also update:** the files table (`cs_drivetrain.tch`, `cs_stick.tch`,
    `tests/drivetrain_test.c`, `tests/stick_test.c`), the 0–100 figures if
    they changed, and the voice count 23.
  - **Limits:** not board-tested; no clutch key; no damage.

- [ ] **Step 3: Run the final checks**, from `programs/car_sim`:
  - drivetrain_test, stick_test, physics_test, audio_test, host_mix_test,
    audio_crash_test and `python tools/test_make_car_sounds.py`;
  - then, from the firmware root, the build and `check_car_sim.py` for scripts
    1 and 3, with and without `--no-sound-bank`.

  Expected: every one passes, and the SRAM data+bss total is under 210,000.

- [ ] **Step 4: List every changed file for the user.** Remind them to copy
  `car_sim.narm` and `car_sim.snd`.
