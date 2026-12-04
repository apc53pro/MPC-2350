# DRIVE LAB: manual gearbox, stalling and engine start/stop

Date: 2026-12-02. Program: `programs/car_sim` (DRIVE LAB), a NARM 3D car
physics sandbox on the MPC-2350 that the user plans to grow into a racing
game.

## Intent

The player drives the car the way a real manual car is driven. They choose
gears with a gear stick shown on the HUD, moved with the mouse while the
right mouse button is held (as in the game Sub Rosa). Poor gear choices have
real consequences:

- **Stall:** too tall a gear at low speed.
- **Over-rev:** too low a gear at high speed.

The engine is started with a starter key and stopped with the same key. A
stalled engine can be restarted with the starter, or by push-starting the
car in gear.

Everything should behave "like a normal car". So the behaviour comes from a
physical model of the engine, clutch and starter, not from special-case rules.

## Goals

- **Manual gearbox:** an H-pattern stick on the HUD with R, N and 1–6. The
  automatic gearbox is removed; the car only moves in gear.
- **Controls:**
  - W is the only key that drives the car, forwards in 1–6 and backwards in R.
  - S is only the brake, in every gear.
  - Holding S at a standstill no longer engages reverse.
- **Starter key E:**
  - Holding E cranks the engine with a starter motor. The engine catches only
    once it turns at a minimum speed.
  - In gear, cranking moves the car, at whatever speed the starter can manage.
  - In a tall gear or uphill, the load can keep the starter below the
    minimum, so the car crawls but the engine does not start.
- **E stops a running engine:** pressing E while the engine runs turns the
  ignition off, and the engine spins down naturally.
- **Stalling leaves the ignition on.** In gear, a car rolled or pushed fast
  enough spins the engine past the minimum speed, and it starts again (a push
  start). With the ignition off, it does not.
- **Over-rev:** a gear too low for the speed forces the engine past the
  redline. The rev limiter cannot stop it, because the wheels drive the
  engine. It brakes hard and can lock the driven wheels. There is no damage.
- **Invisible clutch:** there is no clutch key. W is only the throttle (it
  revs the engine); a clutch the player never sees reacts on its own. It
  pulls away from rest when W is pressed, opens for the player when they
  brake to a stop in gear (so stopping in gear does not stall), and opens
  while the handbrake or brake locks the driven wheels with W held (a
  handbrake turn on the throttle does not stall). Otherwise it never saves a
  poor gear choice under throttle.

## Non-goals

- A clutch key or pedal, gear grinding, refused shifts and synchromesh.
- Engine damage, starter overheating and battery charge.
- An automatic gearbox option.
- AI drivers.
- Changing the tyre, suspension or collision models.

## Anti-goals

These would make it a failure even if it works:

- **Special-case rules** (the rejected approach B, below), so that
  combinations behave wrong. Example: cranking uphill in 4th while the other
  car pushes.
- **A stall when braking to a stop in gear.** The user chose that the
  invisible clutch opens.
- **Instability or jitter** at 240 Hz or 120 Hz physics in the clutch's lock
  and slip changes, or an engine that runs backwards or reaches NaN.
- **The stick moving the camera,** or the camera moving while the stick is
  held.
- **Clicks or restarts in the engine sound** when it stalls, cranks or catches.

## Approaches

- **A. The engine as its own spinning mass (chosen by the user).** The engine
  has its own speed and inertia and is joined to the gearbox by a clutch. The
  clutch either slips, passing a limited friction torque, or locks solid. The
  engine's speed is changed by:
  - combustion torque;
  - the starter;
  - friction and pumping losses;
  - the clutch.

  Stalling, over-rev, starter creep, a failed start in a tall gear and push
  starts all follow from the physics. The cost is a little more arithmetic
  per step, plus care at the lock/slip switch.
- **B. Rules on today's model (rejected).** The engine speed would still come
  from the wheels, with thresholds for stall, over-rev, starter and push
  start. It is cheaper, but every case is its own rule and combinations go
  wrong.

## Design

### Controls

| Input | Action |
| --- | --- |
| W | Throttle. In R the car drives backwards. |
| S | Brake, in every gear. |
| Space | Handbrake (unchanged). |
| E, hold | Ignition on and starter cranking. |
| E, press while the engine runs | Ignition off. Holding E on does not crank again until E is released. |
| Right mouse button, held | Mouse motion moves the gear stick, not the camera. Releasing it leaves the stick where it is. |

- Mouse motion turns the camera only while the right button is up. The mouse
  wheel still zooms.
- The F1 help and the README list the new controls.

### Gear stick and HUD

**Gate.** The gate has four columns on one neutral rail: R | 1 2 | 3 4 | 5 6.
R is up in the left column. 1, 3 and 5 are up; 2, 4 and 6 are down.

**Movement.**
- The stick moves sideways only along the neutral rail.
- It moves up and down only within a column. The down slot of the R column
  is blocked.
- A gear engages when the stick is past about 70% of its column travel, and
  disengages when it is pulled back from there.
- Anywhere else is neutral.
- There is no spring: the stick stays where it was released.

**HUD.** The pattern is a small drawing of a few rectangles: the gate, the
knob, and gear labels where they fit. It sits in a corner that does not
cover the road ahead. The knob is highlighted while the right button is held.

**Gear readout.** It shows N in neutral. The tachometer's scale reaches past
the redline, so an over-rev is visible in red. The HUD also shows
"STALLED — E START" when the ignition is on and the engine is dead, and
"ENGINE OFF" when the ignition is off.

### Engine, clutch and starter (physics, per car)

**Engine speed.** It is a state with inertia `CS_ENGINE_INERTIA`. Each
physics step adds:

- **Combustion torque:** only while the ignition is on and the engine is
  turning at or above the firing speed (about 200 rpm, the builder's
  number).
  - The torque curve below idle falls to near zero towards the firing speed.
    So an engine dragged down by a tall gear loses the fight and stops: that
    is a stall.
  - An idle governor adds throttle to hold idle (900 rpm) when the player is
    off the throttle.
  - The rev limiter cuts combustion above the redline, as today.
- **Friction and pumping:** the existing engine-braking term. It always
  opposes rotation, and the engine never turns backwards.
- **Starter (while E is held):** torque that falls linearly from its stall
  torque at 0 rpm to zero at its free speed. In neutral, the starter's free
  speed is above the firing speed.
- **Clutch torque:** the torque passed between the engine and the gearbox.

**Clutch, locked.** The engine and the gearbox input turn together. As today,
the engine's inertia is added through the ratio to the driven wheels. So a
locked clutch stays stable at the physics rate.

**Clutch, slipping.** It passes a friction torque up to its current capacity,
in the direction of the slip.
- It locks when the slip changes sign within a step.
- It unlocks when holding the two sides together would need more torque than
  its capacity.

**Invisible clutch: capacity and when it opens.**

- **Engine not running** (stalled or off) and in gear: the clutch is closed at
  full capacity. So the starter drives the car, and rolling the car turns the
  engine.
- **Engine compression and friction resist turning both ways.** A
  stopped engine holds against a breakaway torque before it turns at all.
  So a car left in gear with the engine off holds on a moderate slope and
  creeps down a steep one, and the wheels can turn a stopped engine
  backwards only slowly and against that torque. Combustion never happens
  backwards. Selecting R while rolling forwards, or 1st at speed, makes the
  closing clutch fight the motion: the wheels skid and the engine stalls or
  over-revs. No shift is refused.
- **Engine running, pulling away:** in gear, throttle pressed, the clutch
  slipping. Its capacity rises at a fixed rate, about 0.8 s from open to
  full, like a driver letting the clutch out the same way every time.
  - In 1st or 2nd, the car speeds up before the capacity is full, the slip
    ends and the clutch locks without a stall.
  - In a tall gear the clutch reaches full capacity while the engine is still
    being pulled down, and the engine stalls.
- **Engine running, off the throttle:** while it is locked and the gearbox
  side would drag the engine below about idle + 100 rpm, the clutch opens.
  This is "opens for you" when braking to a stop in gear. It closes again (at
  the pulling-away rate) when the throttle is pressed, or when the gearbox
  side turns faster than idle + 300 rpm (rolling in gear, so engine braking
  returns). The gap between the two points stops it switching back and
  forth.
- **Engine running, W held, driven wheels locked by the handbrake or
  brake** (the gearbox side would drag the engine below idle): the clutch
  opens, as a driver's foot would, and the engine revs freely. When the
  handbrake and brake are released it closes again at the pulling-away
  rate. This was the user's choice: handbrake turns on the throttle do not
  stall.
- **New gear selected while moving:** the clutch closes from open over a short
  time (about 0.15 s, like a quick clutch release). A gear too low for the
  speed therefore spins the engine past the redline.
- **Neutral:** nothing is joined to the gearbox.
- **On the throttle,** the clutch never opens to save the engine. Lugging in
  too tall a gear stalls it.

**Ignition and start.**

- **Ignition off:** no combustion.
- **Ignition on:** the engine fires whenever it turns at or above the firing
  speed, whatever made it turn (the starter or the wheels).
- **"Running"** means the ignition is on and the engine is firing.
- **"Stalled"** means the ignition is on and the engine is below the firing
  speed.

### Targets (host physics tests)

- **Starter, in neutral:** the engine catches within 1 s of holding E, and
  settles at idle.
- **Starter, in 1st, flat ground, from rest:** the car creeps forwards while E
  is held, and the engine catches within about 2 s.
- **Starter, in 6th, flat ground, from rest:** after 3 s of holding E, the
  engine has not reached the firing speed. The car has moved, but by less than
  it moves in 1st.
- **Starter, uphill in a tall gear:** the engine never catches.
- **Pulling away from rest, full throttle:**
  - 1st and 2nd pull away without a stall.
  - 4th, 5th and 6th stall within 3 s.
  - 3rd is the builder's tuning call.
- **Lugging:** 6th at 20 km/h on full throttle stalls; 6th at 50 km/h on full
  throttle speeds up.
- **Braking to a stop in 3rd** with the throttle released: the engine keeps
  idling.
- **Handbrake turn with W held** (1st or 2nd, about 40 km/h): the engine
  keeps running, and the car pulls away again afterwards.
- **Clutch hysteresis:** coasting in 1st from 20 km/h down to a stop off the
  throttle, the clutch opens once and does not switch back and forth.
- **Parked in gear:** engine off, in 1st, no handbrake, on a moderate slope:
  the car holds. On a steep slope it creeps.
- **Over-rev:** shifting into 1st at 100 km/h drives the engine well past
  the redline and slows the car faster than coasting in neutral. Every value
  stays finite.
- **Push start:** stalled with the ignition on, in 2nd, rolling at 15 km/h,
  the engine catches. With the ignition off it does not, and the car slows
  through engine braking.
- **Ignition off while driving:** the engine spins down, and the car slows
  through engine braking.
- **W in R** drives the car backwards. **S in R** brakes.
- **Stability:** no NaN and no oscillation at the lock/slip switch, at 240 Hz
  and at 120 Hz.
- **The existing tests still pass** (0–100 km/h, braking, skidpad,
  handbrake, jumps and so on), with a scripted test driver that shifts up at
  about 6,700 rpm through the gear API. The ranges are adjusted only where
  shift timing legitimately changes the result, and each change is recorded.

### Start states

- **Program start and R (reset):** ignition on, engine idling, stick in
  neutral.
- **The other car** at program start: ignition off, engine stopped, neutral,
  handbrake on.
- **X (swap cars) and P (place the other car):** a car you leave stays
  exactly as you left it: its gear, ignition, engine and handbrake are kept
  (the user's choice). X and P no longer pull the handbrake on. So a car left
  stalled in gear with the ignition on can be push-started by ramming it
  with the other car, and then idles on its own.
- **Sleeping:** a car falls asleep only when its engine is stopped, or
  idling steadily with the clutch open or in neutral, so a sleeping car
  never holds a spinning-down engine (or its sound) at one pitch.
- **Teleports:** keep the engine state.

### Sound

- **Engine loops:** they follow the engine's own speed, which can now be
  below 900 rpm while cranking or stalling, and above the redline on an
  over-rev. The playback rate is clamped as today.
- **Ignition off or stalled:** the on-throttle loops fade out, and the
  off-throttle loop's level follows the engine speed down to silence. So a
  stall or a switch-off winds down without a click.
- **Starter:** a new loop that plays while E cranks.
  - A recording at `programs/car_sim/sounds/starter.*` is used if the user
    supplies one; the tool's recording path is extended to accept it.
  - Otherwise a generated whine is used.
  - It fades in and out over a few milliseconds, so it never clicks.
- **The shift clunk** plays when a gear engages. The old automatic shift-time
  dip goes, because there is no shift timer.
- The existing audio rules and tests are updated to match.

### Other changes

- **Scripts:** the emulator scripts (`CS_SCRIPT`), the PC preview and the
  crash test put the car in gear through the same gear API as the stick, and
  shift with the test driver.
- **Documentation:** the README covers the controls, the gear stick, the
  engine model and the limits, and the F3 profiler lines still fit.
- **Cost:** physics stays within the current per-step budget, give or take a
  few hundred instructions. The HUD stick costs a few rectangles. There is no
  new GPU residency.

## Left to the builder

- **Numbers:**
  - the firing speed;
  - the shape of the torque curve below idle;
  - the starter's stall torque and free speed;
  - clutch capacities and rates;
  - mouse counts for a full stick travel;
  - the HUD's place and size.

  The builder tunes them against the targets above.
- **The generated starter sound,** if no recording is supplied.
- **How the physics code is split into files.**
