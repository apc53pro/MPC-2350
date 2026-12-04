# DRIVE LAB settings tabs, per-car setup and car detail levels: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give DRIVE LAB a three-tab Esc menu (VEHICLES, PHYSICS, GRAPHICS),
a separate setup and paint for each car, a 240/120 Hz step rate and three
car detail levels chosen by screen size.

**Architecture:**
- **Car setup:** it moves into `struct CsCar` behind the existing
  `cs*`-on-`csC` macro pattern, so the physics code is unchanged in shape.
- **Step rate:** a variable `csStep` replaces the `CS_STEP` constant.
- **Car models:** one Python generator emits LOW, MEDIUM and HIGH bodies
  and wheels.
- **Detail level:** a pure, host-tested function picks each car's level.
- **Menu:** it becomes a generic row engine, where each tab describes its
  rows through query functions.

**Tech stack:** NARM C subset (NARMCC), `.tch` headers, host `gcc` tests,
Python 3 + Pillow mesh generator, emulator + GPU-oracle checks
(`check_car_sim.py`).

**Spec:** `docs/superpowers/specs/2026-11-30-car-sim-settings-and-car-detail-design.md`

All paths below are relative to `programs/car_sim/` unless they start with
`docs/` or `programs/`.

## Global Constraints

- **NARMCC subset:**
  - no struct assignment;
  - no pointer constants in global initializers;
  - arrays passed as `&a[0]`;
  - float literals need the `f` suffix.
- Hot per-frame code and data stay `CS_HOT`.
- **No compatibility code:** no shared-setup fallback and no old one-page
  menu path. Every caller is ported.
- **240 Hz results stay identical:** at 240 Hz with equal setups, every
  existing `physics_test` line prints the same value as the baseline
  captured in Task 1, Step 1.
- **Idle menu frames send no records:** redraw only when `csMenuDirty`.
- **Text and screen:** text scale 2 (12 px per character), screen
  640×480. All of a tab's controls are visible without scrolling.
- **Defaults:** MAP DETAIL 48 px, DRAW DISTANCE 190 m, YOUR CAR MEDIUM,
  OTHER CARS MEDIUM, SHADOWS on, GROUND CHECKER on, STEP RATE 240,
  WHEEL CONTACT SHAPE. Settings are not saved between launches.
- **Hysteresis:** car level thresholds S (cap) and S/2 (one below), each
  with 10% hysteresis.
- **Git:** do not commit or push; the user commits. Each task ends with
  its checks passing instead.
- **Board testing:** only the user tests on the board. Never claim board
  results.
- **Docs:** no GPU guide changes (nothing in the GPU or its protocol
  changes). The car_sim README is updated in Task 6.

## Review Focus

1. **Changing STEP RATE while cars move or fly:** no jump, no lost or
   doubled time, and the cars stay finite. Test: Task 2,
   `step_rate_switch_midair`.
2. **A typed value pending when the tab or car changes:** the value
   commits to the row and car it was typed for, never to the newly shown
   one. Test: Task 5, `menu_edit_commits_to_original_car` (host test of
   the row engine).
3. **DEFAULTS on VEHICLES resets only the selected car,** paint included.
   The other car keeps its setup. Test: Task 5, `menu_defaults_one_car`.
4. **A car partly behind the camera or very close** (distance ≤ near
   plane) gets its cap level, with no division by zero or negative size.
   Test: Task 4, `level_near_and_behind`.
5. **No mesh material other than the paint equals `CS_PAINT`**, so an
   interior or wheel never takes the car's paint. Test: Task 3, a
   generator assert.

---

### Task 1: Per-car setup

**Files:**
- Modify: `cs_physics.tch:224-275`. The globals block becomes struct
  fields plus macros; `cs_cars_init` sets each car's defaults.
- Modify: `cs_collide.tch`. Every `csMass` in a two-car contact becomes
  each car's own `c->mass`. Inertia already comes from the car pointer via
  `cs_car_angular_k`; check it uses that car's inertia.
- Modify: `car_sim.tc`. The T hotkey and the HUD read the active car,
  which works unchanged through the macros; verify.
- Modify: `cs_menu.tch:73-102`. For now `cs_menu_apply`/`cs_menu_defaults`
  act on `csC`; Task 5 replaces them.
- Test: `tests/physics_test.c`.

**Interfaces:**
- Produces:
  - `struct CsCar` fields `mass, ixx, iyy, izz, springF, springR, damp,
    arbF, arbR, rideOffset, torqueScale, redline, finalDrive, brakeScale,
    brakeBias, brakeF, brakeR, mu, steerMax, abs, tc, lsd, drive,
    rest[4], staticComp[4]`.
  - Macros with the same names as today's globals (`csMass`, `csSpringF`,
    …, `csDrive`, `csRest`, `csStaticComp`) on `csC`.
  - `void cs_car_defaults(struct CsCar *c)`: the setup defaults, then
    `cs_apply_params()` for that car (it sets and restores `csC`).
  - `void cs_apply_params()`, unchanged signature, acting on `csC`.

- [ ] **Step 1: Capture the baseline.** Build and run the tests and save
  the output to the scratchpad as `baseline.txt`:
  `cd tests && gcc -O2 -std=c99 -I.. physics_test.c -o physics_test -lm && ./physics_test > baseline.txt`.
  Expected: `PASS: all checks`.
- [ ] **Step 2: Write the failing tests** in `physics_test.c`, called from
  `main` after the two `vehicle_checks()` runs:
  - `two_setups`:
    - car 1 gets `mass = 1800`, `springF = 70000`, `springR = 60000` and
      `drive = CS_DRIVE_FWD`; car 0 keeps the defaults;
    - both are launched far apart (x 300 and x 400) at full throttle for
      the 0–100 km/h time;
    - `check("two setups: car 0 0-100 equals its solo time", fabs(t0 - solo0), 0, 0.001, "s")`;
    - `check("two setups: car 1 0-100 equals its solo time", fabs(t1 - solo1), 0, 0.001, "s")`,
      where the solo times come from the same setup run with the other car
      parked far away.
  - `unequal_mass_momentum`:
    - car 0 at 1250 kg and car 1 at 2500 kg, head-on at 10 m/s each,
      `world_run(1.0)`;
    - `check("unequal masses: momentum change / initial |p|", fabs(p_after - p_before) / p0, 0, 0.02, "")`,
      using the horizontal momentum Σ m·v of both cars, taken before tyre
      forces matter (measured over the contact steps only: the steps where
      `impact > 0`).
- [ ] **Step 3: Run and confirm they fail:** `two_setups` fails because
  the setup is shared, or the test doesn't compile because there are no
  fields yet.
- [ ] **Step 4: Implement.** Move the setup into `struct CsCar` and add
  the macros. `cs_cars_init` calls `cs_car_defaults` for each car.
  Collisions use each car's mass. The test helper `restore_defaults` calls
  `cs_car_defaults(csC)`.
- [ ] **Step 5: Run all the tests.** Expected: `PASS: all checks`, and
  `diff <(grep -v "two setups\|unequal" out.txt) baseline.txt` is empty.
- [ ] **Step 6: Build the NARM program** with
  `powershell -ExecutionPolicy Bypass -File programs/build_car_sim.ps1` from the firmware root. Expected: it
  builds with no errors.

### Task 2: Variable step rate

**Files:**
- Modify: `cs_physics.tch:50`. `CS_STEP` becomes `float csStep`, plus
  `int csStepHz`.
- Modify: `cs_physics.tch:370`, and every other `CS_STEP` user. Each
  step-count threshold becomes time divided by `csStep`.
- Modify: `car_sim.tc:68,592-606`. `CS_MAX_STEPS` becomes a time cap
  (0.058 s): `csMaxSteps = (int)(0.058f / csStep)`.
- Test: `tests/physics_test.c`.

**Interfaces:**
- Consumes: Task 1's per-car setup.
- Produces:
  - `void cs_set_step_rate(int hz)`, which accepts 240 or 120. It sets
    `csStepHz` and `csStep`, wakes every car (`cs_wake_all()`), and sets
    `csStepReset = 1` so `cs_step_physics` zeroes its accumulator.
  - `float csStep`, `int csStepHz`.

- [ ] **Step 1: Write the failing tests.**
  - `main` runs `vehicle_checks()` four times: ray 240, shape 240,
    ray 120, shape 120. `modeName` becomes `"ray 240  "` and so on.
  - Every test helper steps with `csStep`.
  - Add `wall_tunnel_120`: at 120 Hz, car 0 drives into the long wall
    head-on at 200 km/h.
    `check("120 Hz: 200 km/h into the wall, deepest bumper past the face", depth, -1, 0.15, "m")`.
  - Add the same check for two cars closing at 150 km/h each:
    `check("120 Hz: cars closing at 300 km/h pass through", passed, 0, 0, "")`.
  - Add `step_rate_switch_midair`:
    - launch off the kicker at 60 km/h;
    - switch 240 → 120 at the top of the arc, and 120 → 240 one second
      later;
    - `check("rate switch: finite and lands upright", ok, 1, 1, "")`;
    - `check("rate switch: airtime vs no switch", fabs(air - air0), 0, 0.03, "s")`.
- [ ] **Step 2: Run them** and confirm they fail: `cs_set_step_rate` is
  undefined.
- [ ] **Step 3: Implement** `cs_set_step_rate` and replace every
  `CS_STEP`. The 240 Hz values must not change.
- [ ] **Step 4: Run the tests.** Expected:
  - The ray 240 and shape 240 lines match `baseline.txt` exactly.
  - The 120 Hz lines: each one outside its range gets fixed. Allowed
    fixes are substepping the collision pass or making a step-dependent
    term rate-independent. If a fix would change 240 Hz results, stop and
    report it with the numbers.
  - Any 120 Hz check still failing after a reasonable attempt is reported
    in the task summary with its value and range. It is never hidden by
    widening a range.
- [ ] **Step 5: Build the NARM program** (as in Task 1, Step 6).

### Task 3: Car meshes for three levels

**Files:**
- Modify: `tools/make_car_mesh.py`.
- Generated: `cs_car_mesh.tch`.

**Interfaces:**
- Produces, in `cs_car_mesh.tch`:
  - Meshes `low`, `mid` and `high` for the bodies, and `wheellow`,
    `wheelmid` and `wheelhigh` for the wheels. Each has the arrays
    `cs<Name>Vertex`, `cs<Name>Index`, `cs<Name>Plane` and `cs<Name>Colour`,
    plus the defines `CS_<NAME>_VERTICES` and `CS_<NAME>_FACES`.
  - `CS_CAR_MAX_BODY_VERTICES` and `CS_CAR_MAX_WHEEL_VERTICES`, the
    largest of the levels.
  - Level constants `CS_LEVEL_LOW 0`, `CS_LEVEL_MEDIUM 1` and
    `CS_LEVEL_HIGH 2`.

**Meshes:**
- **mid:** today's body.
- **wheellow:** today's 8-sided wheel.
- **wheelmid:** option B: 10 sides; black tread and sidewall
  (radius 0.31 down to 0.215); a 10-segment fan with alternating silver
  `(0.74,0.75,0.78)` and dark `(0.05,0.05,0.06)` wedges; hub 0.03 proud.
- **wheelhigh:** option C: 12 sides; tread to x = h − 0.03; outer shoulder
  cone to r = 0.28 at x = h; sidewall down to r = 0.215; lip
  `(0.82,0.83,0.86)` from 0.215 to 0.195; a barrel recessed 0.03; a
  12-segment spoke fan dished to the hub. Its shapes and colours are
  exactly those of the mockup script
  `C:\Users\enzob\AppData\Local\Temp\claude\05974455b8cd23c2\f0d5189f-b829-4561-9cf1-40f5c4ba63fd\scratchpad\wheel\mock.py`
  (`option_b`, `option_c`; copy those functions).
- **Wheel width:** 0.205 m for both new wheels, matching the physics tyre.
- **low:** a body with fewer loft sections. Keep:
  - the silhouette;
  - paint, glass, lights and plate;
  - arches as simple notches.

  Budget ≤ 110 triangles.
- **high:** today's body with:
  - every GLASS face removed;
  - A, B and C pillars as solid quads (paint colour outside, dark
    `(0.10,0.10,0.11)` inside) between the belt line and the roof edge,
    filling the old window outline's pillar strips;
  - inward-facing dark lining for the doors, roof, floor, firewall and
    rear bulkhead (`(0.12,0.11,0.10)`);
  - two seats (cushion and back boxes), a dashboard slab and a steering
    wheel (an 8-sided ring of quads).

  Report its count (no budget).

- [ ] **Step 1: Add generator asserts:**
  - `assert low_tris <= 110`;
  - `assert mid_body_tris == 238`;
  - every face colour is either `BODY` or not equal to `colour_word(BODY)`
    (no accidental paint);
  - `high` has no `GLASS` face.
- [ ] **Step 2: Implement the meshes.** `emit` writes all six, then the
  max-vertex defines and the level constants. It prints the per-level
  totals: body + 4 × wheel.
- [ ] **Step 3: Run**
  `python tools/make_car_mesh.py --preview <scratch>/car.png`. The
  `--preview` option writes one image per level, side and rear views.
  Expected:
  - the asserts pass;
  - LOW ≈ 140, MEDIUM ≈ 438, HIGH reported;
  - the preview images show the interior through the window holes, and
    no see-through gaps from outside.
  Send the previews to the user.

### Task 4: Graphics settings and car level selection in the renderer

**Files:**
- Create: `cs_detail.tch`. It holds the graphics settings variables and
  the pure level function, with no GPU calls, so the host test can include
  it.
- Modify: `cs_render.tch:24-39`:
  - `CS_DRAW_DISTANCE` and `CS_LOD_PIXELS` become variables;
  - the slots are sized with `CS_CAR_MAX_*`;
  - `cs_draw_car` (line 440 on) draws the body and wheel meshes of the
    car's level;
  - the shadow and checker obey their switches.
- Modify: `car_sim.tc`:
  - the F3 profiler line `CARS L n M n H n  TRIS n`;
  - test defines `CS_CAR_CAP_PLAYER` and `CS_CAR_CAP_OTHER`, which default
    to MEDIUM.
- Test: `tests/physics_test.c`, which includes `../cs_detail.tch`.

**Interfaces:**
- Consumes: Task 3's meshes and level constants.
- Produces, in `cs_detail.tch`:
  - `float csGfxMapPixels = 48.0f`, `float csGfxDrawDistance = 190.0f`,
    `int csGfxCapPlayer = CS_LEVEL_MEDIUM`,
    `int csGfxCapOther = CS_LEVEL_MEDIUM`, `float csGfxCarSize`,
    `int csGfxShadows = 1`, `int csGfxChecker = 1`.
    The `csGfxCarSize` default is measured in Step 5.
  - `int cs_car_level(int cap, int previous, float pixels, float size)`.
    Its result:
    - `cap` when `pixels ≥ size`;
    - `cap − 1` when `size/2 ≤ pixels < size`;
    - LOW below that;
    - never above `cap`, and never below LOW.

    Hysteresis: once at a level, the car moves to a lower level only when
    `pixels` falls below 0.9 × that level's threshold, and to a higher
    level only when `pixels` rises to 1.1 × the threshold. `previous < 0`
    means no history.
  - `float cs_car_pixels(float distance)`: `CS_FOCAL * 4.12f / distance`
    (4.12 m is the car's length), returning 1e9 when
    `distance <= CS_NEAR`.
  - `int csCarLevel[CS_CARS]`, initialised to −1.

- [ ] **Step 1: Write the failing tests** (`level_checks` in
  `physics_test.c`):
  - `cs_car_level(2, -1, 200, 160) == 2`;
  - `cs_car_level(2, -1, 100, 160) == 1`;
  - `cs_car_level(2, -1, 50, 160) == 0`;
  - `cs_car_level(1, -1, 500, 160) == 1`;
  - `cs_car_level(0, -1, 500, 160) == 0`;
  - hysteresis: `cs_car_level(2, 2, 150, 160) == 2` (above 144) and
    `cs_car_level(2, 2, 140, 160) == 1`; `cs_car_level(2, 1, 170, 160) == 1`
    (below 176) and `cs_car_level(2, 1, 180, 160) == 2`;
  - `level_near_and_behind`: `cs_car_pixels(0.0f)` and
    `cs_car_pixels(-3.0f)` are ≥ 1e8, and `cs_car_level(2, -1, cs_car_pixels(-3.0f), 160) == 2`.
- [ ] **Step 2: Run them** and confirm they fail: `cs_detail.tch` is
  missing.
- [ ] **Step 3: Implement** `cs_detail.tch` and the renderer changes. The
  distance is from the camera to the car's centre along `csCamFwd`. Count
  the cars per level and the car triangles sent, for the profiler.
- [ ] **Step 4: Run the host tests.** Expected: `PASS: all checks`.
- [ ] **Step 5: Measure S.** Run `check_car_sim.py ... --camera 0` and
  `--camera 1` (chase and far chase) with `--stats`. Print the player
  car's `cs_car_pixels` for each. Set the `csGfxCarSize` default to 90%
  of the far-chase value, so both chase views draw the player car at its
  cap. Record both values in the task summary.
- [ ] **Step 6: Emulator renders.** Render scene 1 with
  `CS_CAR_CAP_PLAYER` = 0, 1 and 2, cameras 0 and 4 (trackside), with
  `--count`. Expected:
  - every frame is valid;
  - the profiler line shows the right counts;
  - the car records go LOW < MEDIUM < HIGH.
  Send the renders to the user. Build the NARM program.

### Task 5: Tabbed menu

**Files:**
- Modify: `cs_menu.tch`. It becomes the engine:
  - state, tab bar, bottom buttons;
  - generic row hit-testing and drawing by row kind;
  - typed editing, held repeat and the mouse wheel;
  - `cs_menu_frame`.
- Create: `cs_menu_rows.tch`. It describes the three tabs' rows through
  query functions and applies the values. It has no GPU calls, so the
  host test can include it.
- Modify: `car_sim.tc`. The `CS_MENU` test defines gain `CS_MENU_TAB=n`
  and `CS_MENU_CAR=n`. Startup calls `cs_menu_defaults_all()`.
- Test: `tests/physics_test.c`, which includes `../cs_menu_rows.tch`.

**Interfaces:**
- Consumes:
  - Task 1's `cs_car_defaults` and per-car fields;
  - Task 2's `cs_set_step_rate`;
  - Task 4's `csGfx*` variables.
- Produces, in `cs_menu_rows.tch`:
  - Tabs: `CS_TAB_VEHICLES 0`, `CS_TAB_PHYSICS 1`, `CS_TAB_GRAPHICS 2`.
  - Row kinds: `CS_ROW_NUMBER`, `CS_ROW_SWITCH`, `CS_ROW_CHOICE`,
    `CS_ROW_SWATCH` and `CS_ROW_RGB`.
  - `int csMenuTab`, and `int csMenuCar` (the car index shown on
    VEHICLES).
  - `int cs_tab_rows(int tab)` and `int cs_row_kind(int tab, int row)`.
  - `const char *cs_row_label(int tab, int row)`.
  - `float cs_row_get(int tab, int row, int car, int part)` and
    `void cs_row_set(int tab, int row, int car, int part, float v)`:
    - `part` is the RGB channel 0–2, otherwise 0;
    - set clamps and snaps to the step, then applies: per-car rows write
      car `car` and call `cs_apply_params` for it; PHYSICS calls
      `cs_set_step_rate` or sets `csWheelShape` and calls `cs_wake_all`;
      GRAPHICS writes `csGfx*`.
  - `float cs_row_min/max/step(int tab, int row)` and
    `int cs_row_decimals(int tab, int row)`.
  - `int cs_row_choices(int tab, int row)` and
    `const char *cs_row_choice(int tab, int row, int k)`.
  - `void cs_tab_defaults(int tab, int car)`: VEHICLES resets only that
    car, paint included; the other tabs reset their globals.
  - `void cs_menu_defaults_all()`.
  - Swatches: `uint cs_swatch(int k)` and `#define CS_SWATCHES 10`. The
    swatches include the two current paints, 0x121acc and 0xc05a1e.

**Rows:**
- **VEHICLES:** a car selector row drawn by the engine (not a row), the
  14 numbers, ABS / TRACTION CONTROL / LIMITED SLIP DIFF (switches),
  DRIVETRAIN (a choice of RWD/FWD/AWD), PAINT (swatches), and PAINT RGB
  (rgb, 0–255).
- **PHYSICS:** WHEEL CONTACT (RAY/SHAPE) and STEP RATE (240 HZ/120 HZ).
- **GRAPHICS:**
  - MAP DETAIL PX (number, 16–128, step 8);
  - DRAW DISTANCE M (number, 60–300, step 10);
  - YOUR CAR and OTHER CARS (choices LOW/MEDIUM/HIGH);
  - CAR DETAIL PX (number, 40–400, step 10);
  - SHADOWS and GROUND CHECKER (switches).

**The engine:**
- **Hit IDs:** `tab*10000 + row*16 + part`, plus fixed IDs for the tab
  buttons, the car buttons, RESUME, DEFAULTS and QUIT.
- **Typed edits:** an edit stores the tab, row, car and part it was opened
  for, and commits to exactly those. Switching the tab or car commits a
  pending edit first.
- **Opening:** the menu opens on the last tab used, with
  `csMenuCar = csActive`.

- [ ] **Step 1: Write the failing tests** (`menu_checks`):
  - `menu_edit_commits_to_original_car`: car 1's mass is set through
    `cs_row_set(CS_TAB_VEHICLES, massRow, 1, 0, 2000)`.
    `csCars[1].mass == 2000` and `csCars[0].mass == 1250`.
  - `menu_defaults_one_car`:
    - change both cars' springs and car 1's paint;
    - call `cs_tab_defaults(CS_TAB_VEHICLES, 1)`;
    - car 1 is back to its defaults and paint 0xc05a1e, and car 0 keeps
      its change.
  - Clamping: `cs_row_set` of RGB channel 0 to 300 gives 255, and to −5
    gives 0. The paint word updates in the 0xBBGGRR order.
  - Step rate: `cs_row_set(CS_TAB_PHYSICS, rateRow, 0, 0, 1)` gives
    `csStepHz == 120`.
  - Graphics: `cs_row_set(CS_TAB_GRAPHICS, mapRow, 0, 0, 50)` gives
    `csGfxMapPixels == 48` (snapped to the step of 8).
- [ ] **Step 2: Run them** and confirm they fail: `cs_menu_rows.tch` is
  missing.
- [ ] **Step 3: Implement** `cs_menu_rows.tch`. Then rewrite the
  `cs_menu.tch` engine on top of it:
  - keep the colours;
  - keep `-`/`+` held repeat at 400/70 ms, the mouse wheel over number
    rows, typed editing (Enter/Esc/Backspace), and Esc closing on a fresh
    press only;
  - keep the dirty-only redraw and the saved-background pointer.
  - Layout: the panel may span the screen (x 8–631, y 4–475). Row pitch
    is at most 20 px; choose it so VEHICLES fits all 20 rows plus the tab
    bar, the car selector and the buttons.
- [ ] **Step 4: Run the host tests.** Expected: `PASS: all checks`.
- [ ] **Step 5: Emulator screenshots.** Render each tab
  (`CS_MENU=1 CS_MENU_TAB=0/1/2`), plus VEHICLES with `CS_MENU_CAR=1` and
  with `CS_MENU_EDIT` on an RGB channel. Expected:
  - every control is inside the panel;
  - no text overlaps;
  - the selected car shows "YOU" only if it is `csActive`.
  Then run the menu-idle frame check (`--stats`) and confirm 0 records
  per idle frame. Send the screenshots to the user. Build the NARM
  program.

### Task 6: README, final build and cost table

**Files:**
- Modify: `README.md`, in these sections:
  - Files table: add `cs_detail.tch` and `cs_menu_rows.tch`.
  - Menu: rewrite it for the three tabs.
  - Car model: add the three levels with their triangle counts and the
    screen-size rule.
  - Physics: add the step rate.
  - Results table: show values at 240 and 120 Hz.
  - Test defines: add `CS_MENU_TAB`, `CS_MENU_CAR`, `CS_CAR_CAP_PLAYER`
    and `CS_CAR_CAP_OTHER`.
  - Profiler: add the new line.
  - Limits.
- Modify: the memory note `car-sim-drive-lab.md`.

- [ ] **Step 1: Measure the cost table.** Run `check_car_sim.py --count`
  on scenes 1, 4 and 5 with each player cap (LOW/MEDIUM/HIGH). Record
  logic and build instructions and the car records per frame, in a README
  table per level.
- [ ] **Step 2: Update the README sections** listed above.
- [ ] **Step 3: Final checks.**
  - Host tests: expected `PASS: all checks`.
  - `powershell -ExecutionPolicy Bypass -File programs/build_car_sim.ps1`: report the `car_sim.narm` size and
    its SRAM text, data and bss.
  - Every emulator frame from Tasks 4 and 5 is valid.
