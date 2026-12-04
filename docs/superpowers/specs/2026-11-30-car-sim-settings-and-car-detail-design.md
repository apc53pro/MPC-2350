# DRIVE LAB: tabbed settings menu, per-car setup and car detail levels

Date: 2026-11-30. Program: `programs/car_sim` (NARM, Nano GPU).

## Intent

The wheels look out of place on an otherwise good car. You liked all
three wheel designs that were mocked up, and you want players to choose
their own balance between graphics and frame rate rather than have one
fixed. At the same time the Esc menu should become coherent: physics
settings, graphics settings and the setup of each car on the map, each on
its own tab.

Success: a player can open Esc, set up each car separately (including its
paint), switch the simulation's step rate and wheel contact, and pick how
detailed the map, their own car and the other cars are drawn, then see the
frame cost change on the F3 profiler.

## Goals

1. An Esc menu with three tabs: **VEHICLES**, **PHYSICS**, **GRAPHICS**.
2. **Per-car setup.** Every car on the map has its own setup and paint.
   Today one setup is shared by both cars.
3. **STEP RATE**, 240 Hz (today) or 120 Hz, beside WHEEL CONTACT on the
   Physics tab.
4. **Three car detail levels** (your definitions):
   - **LOW:** a new simplified body and today's 8-sided wheel.
   - **MEDIUM:** today's body and wheel option B: 10 sides, black
     sidewall, a 5-spoke rim (silver spokes, dark gaps).
   - **HIGH:** today's body modified with a very simple modelled interior.
     The A, B and C pillars are modelled and the windows are holes. It uses
     wheel option C: 12 sides, a rounded outer shoulder, a black sidewall,
     a bright rim lip and a recessed 6-spoke rim.
5. **Car detail switches by screen size**, the way the map's detail
   already does, capped by a separate setting for your car and for the
   other cars.
6. **Graphics settings** for the map detail, draw distance, both car
   classes, the car switch size, shadows and the ground checker.

## Non-goals

- A cockpit camera. The bonnet camera keeps skipping your own car.
- Textures. Everything stays flat-shaded triangles.
- Tyre-against-tyre contact between cars.
- More physics settings than the two above (no gravity or collision
  switches).
- **Saving settings to the SD card (my call).** Settings reset to their
  defaults each launch, as they do today. Saving them is a separate piece
  of work.

## Anti-goals: these would be failures even if everything technically works

- LOW is not actually cheaper than today on the profiler.
- An idle menu frame sends records. Today it sends none, and that must stay
  true on every tab.
- Changing one car's setup changes the other car's.
- 120 Hz is offered but makes the car unstable on the stiffest springs or
  lets it pass through walls, without anyone noticing.
- Compatibility code: no old one-page menu path and no shared-setup
  fallback (per the repository policy). Every caller is ported.

## Constraints

- The NARMCC subset applies: no struct assignment, float literals with an
  `f` suffix, and arrays passed as `&a[0]`. Hot code and data stay in SRAM
  (`CS_HOT`).
- The menu panel's frame cost: records are drawn only when something
  changes, and the pointer uses the saved-background pointer.
- The menu must stay usable with the mouse alone. Number fields keep the
  existing behaviour: `-`/`+`, held repeat, the mouse wheel and typed
  values.
- The screen is 640×480 and text is scale 2 (12 px per character). Every
  control on a tab must be visible without scrolling.
- Host tests (`tests/physics_test.c`) and the emulator oracle
  (`check_car_sim.py`) must pass, and `car_sim.narm` must be rebuilt. Only
  you test on the board.

## Approaches considered

**How car detail switches (you picked screen size):**

1. **By size on screen (picked).** Each car uses the finest level it still
   needs at its projected size, up to the cap for its class. This matches
   the map's detail switching and behaves the same in every camera view.
2. **A fixed level for each class.** Simplest, but far-away cars spend
   triangles on detail nobody can see.
3. **By distance in metres.** Easy to understand, but the right distance
   changes with the camera (bonnet versus chase).

**What the Physics tab holds (you picked both):**

1. **Wheel contact and step rate (picked).** The step rate is a real
   balance between CPU time and accuracy.
2. **Wheel contact only.** That would leave a tab with one row.

## Design

### Menu structure

- A tab bar across the top of the panel: VEHICLES | PHYSICS | GRAPHICS.
  The current tab is highlighted.
- **Which tab opens (my call):** the menu opens on the tab last used while
  the program has been running, VEHICLES the first time.
- Bottom buttons on every tab: RESUME, DEFAULTS and QUIT.
- **DEFAULTS (my call)** resets only what the current tab shows. On
  VEHICLES that is the selected car, paint included.
- Esc, pausing, typed values, held repeat and dirty-only redraws work as
  today.

### VEHICLES tab

- **A car selector row:** one button per car in `csCars` (CS_CARS cars, so
  added cars appear automatically). Each button shows a paint swatch, the
  car's number and "YOU" on the car you are driving (`csActive`).
- **The selected car's setup:**
  - today's 14 number fields;
  - ABS, TRACTION CONTROL and LIMITED SLIP DIFF;
  - DRIVETRAIN (RWD, FWD, AWD).
- **PAINT:** a row of preset swatches, plus R, G and B number fields
  (0–255) for any colour. The swatch of the current colour is marked.
- **Selection (my call):** the menu selects the car you are driving each
  time it opens.
- **Layout:** the panel may grow to the full screen width, and the row
  pitch may shrink to fit everything. The builder confirms the fit on an
  emulator screenshot.

### Per-car setup (physics code)

- The parameters move into `struct CsCar`:
  - mass;
  - inertias;
  - springs, damping, anti-roll bars, ride offset;
  - torque scale, redline, final drive;
  - brake scale and bias, plus the derived per-wheel brake torques;
  - grip;
  - steering lock;
  - ABS, TC, LSD and drivetrain;
  - rest lengths and static compressions.
- The existing `cs*` names become macros on `csC`, the same pattern the
  physics state already uses, so the physics code reads as before.
- `cs_apply_params()` works on the current car.
- Collisions must use each car's own mass and inertia. Today
  `cs_collide.tch` uses `csMass` for both cars in a car-car contact, which
  becomes wrong once the masses differ.
- The T hotkey changes the drivetrain of the car you are driving, and the
  HUD shows that car's setup.
- **Tests:**
  - two cars with different setups behave as they do alone;
  - a car-car collision with unequal masses conserves momentum.

### PHYSICS tab

- **WHEEL CONTACT:** RAY or SHAPE (moved here unchanged).
- **STEP RATE:** 240 Hz or 120 Hz.
  - `CS_STEP` becomes a variable step, with everything derived from it:
    the step-count thresholds such as the reverse hold, the
    fixed-timestep accumulator and the maximum steps per frame.
  - Changing it resets the accumulator and wakes the cars.
- **Tests:** the vehicle suite runs at both rates and with both contact
  models (four runs).
  - Wherever 120 Hz falls outside a check's expected range, the builder
    fixes it if possible, or else reports the failing check and how far
    out it is.
  - The README's no-tunnelling argument ("at most 0.3 m per step") must be
    rechecked for 0.6 m per step against wall and car thicknesses. If it
    no longer holds, it needs a fix such as substepping the collisions.

### GRAPHICS tab

| Setting | Values | Default (my call) | Today |
| --- | --- | --- | --- |
| MAP DETAIL | coarser terrain level once its cells span N px | 48 | fixed 48 |
| DRAW DISTANCE | metres | 190 | fixed 190 |
| YOUR CAR | LOW / MEDIUM / HIGH (the cap) | MEDIUM | — |
| OTHER CARS | LOW / MEDIUM / HIGH (the cap) | MEDIUM | — |
| CAR DETAIL SIZE | the screen size S in px (below) | builder measures; about a car length of 160 px | — |
| SHADOWS | on / off | on | always on |
| GROUND CHECKER | on / off | on | always on |

**Car level each frame:**
- The car's projected size is CS_FOCAL × car length / distance.
- If that is at least S, the car is drawn at its class cap.
- From S/2 to S, it is drawn one level lower.
- Below S/2, it is drawn at LOW.
- About 10% hysteresis stops a car at a threshold from flickering between
  levels.

### Car models (`tools/make_car_mesh.py`)

- **One generator for all levels.** It emits the LOW, MEDIUM and HIGH
  bodies and the three wheels into `cs_car_mesh.tch`, with a triangle
  count for each level. The single 300-triangle budget becomes one budget
  per level:
  - LOW: well under today's car;
  - MEDIUM: about 440;
  - HIGH: whatever the interior needs, reported.
- **It renders a preview of each level.**
- **LOW body:** fewer loft sections, keeping:
  - the silhouette;
  - paint, glass and the lights;
  - arches simple enough that the wheels still sit in them.
  The target is about 100 triangles.
- **HIGH body:**
  - The glass faces are removed, so the windows are holes.
  - The A, B and C pillars are modelled as solid posts between the belt
    line and the roof.
  - The cabin gets inward-facing dark lining faces (door insides, roof
    lining, floor and firewall). Without them back-face culling would let
    you see straight through the car.
  - Simple seats, a dashboard and a steering wheel.
- **Vertex cache slots** for the car are sized to the largest level.
- **Drawing:** `cs_draw_car()` picks the body and wheel meshes for the
  car's level. Shadows don't depend on the level.

### Profiler and docs

- **F3 gains a line:** the cars drawn at each level, and the car
  triangles sent this frame.
- **README:**
  - the menu;
  - per-car setup;
  - the step rate;
  - the car levels and their triangle counts;
  - a cost table of emulator instructions and records per level;
  - results at both rates.
- **No GPU guide changes:** nothing in the GPU or its control protocol
  changes.

## Left to the builder

- Exact pixel layout, swatch colours and the label wording.
- The LOW body's exact shape, and the shapes and colours of the HIGH
  interior.
- The CAR DETAIL SIZE default, from measured screen sizes in the chase
  views.
- How the step-rate variable is threaded through the code, as long as the
  240 Hz results stay identical to today's.

## Calls I made that you should check

- Settings are not saved between launches.
- The menu opens on the last-used tab, with the car you drive selected.
- DEFAULTS resets only the current tab, or the selected car.
- Both car classes default to MEDIUM.
- Shadows and the checker become switches (they were only build flags).
