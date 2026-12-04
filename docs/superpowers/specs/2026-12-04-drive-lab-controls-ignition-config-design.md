# DRIVE LAB: ignition sprite, E key, looser stick, CONTROLS tab, saved settings, new HUD

Status: approved by the user on 2026-12-04, with HUD layout B. The user confirmed the
playback of all six requests ("Yes, all correct"), including the calls marked
"call" below.

## Why

The user drives DRIVE LAB on the MPC-2350 and plans a racing game on it. The
HUD, with the ignition and the stick, should be readable at a glance, the stick should feel
like a real loose shifter, and the settings should survive a restart.

## Not part of this

Gamepads, rebinding Esc/F1/F3/1-9, more than one key per action, saving the
cars' positions or the camera, reading older config formats.

## 1. Ignition sprite

- A key-switch image of 28 x 36 in three states: OFF (key upright, grey),
  ON (key turned, green), START (key turned further, orange, with a starter
  gear). One image, drawn with `gpu_draw_sprite_part`; three dots under the key
  repeat the state by position. It is part of the HUD panel (section 7).
- It shows the state of the car being driven: `!ignition`, `ignition`,
  `inStarter`. It stays visible with F3 open.
- Uploaded once, on first use; drawn from VRAM afterwards. Uploaded again only
  when the GPU memory was lost (focus change), like the glyph masks.
- Replaces the text "ENGINE OFF". Call: "STALLED" stays as text.

## 2. E key

Per car, one press of E at a time:

| When E goes down | Released before 0.3 s | Held past 0.3 s |
| --- | --- | --- |
| Ignition off | Ignition on (at the press) | Ignition on, no starter |
| Ignition on, engine dead | Ignition off | Starter runs until the engine fires or E is let go |
| Engine running | Ignition off (at the press) | Same; no starter |

- Turning the ignition on and cranking are always two presses.
- The starter stops by itself when the engine fires; the rest of that hold and
  its release do nothing. A stall leaves the ignition on, so the next hold of
  E restarts it.
- If the engine fires during the first 0.3 s of a hold (push start), the
  release does nothing.
- Time is simulated frame time, so the menu's pause does not count. Switching
  car or a reset cancels a press in progress.

## 3. Stick

- Sideways play in a column: 0.15 of the distance between columns, at every
  height. Vertical play on the rail: 0.10 of a gear's travel (call). Play is
  clearance, not spring: the stick stays where the mouse leaves it.
- A column is entered from anywhere within its play; beside it, pushing up or
  down still slides the stick into the nearest column (the funnel).
- A gear is in from 70% of the travel, as today. Sideways play never drops it.
- The column is fixed while the stick is off the rail: play cannot cross into
  the next column.
- Baseline 50 mouse counts per column or gear travel (was 120) at 100%.
- STICK SENSITIVITY %: 25 to 400, step 5, default 100.
- Long motions still run in pieces short enough not to jump a wall at 400%.

## 4. Gear-engaged indicator

On the stick diagram:

| State | Knob | Extra |
| --- | --- | --- |
| In gear | Green | The gear's number is lit green; the others are grey |
| Between gears (off the rail, not in) | Yellow | No number lit |
| Neutral rail | Grey | No number lit |

While the right button holds the stick, the knob gets a white frame (today it
changes colour, which the states now need).

## 5. CONTROLS tab

- A fifth tab, after AUDIO. 18 binding rows plus STICK SENSITIVITY %:
  throttle, brake, steer left, steer right, handbrake, ignition/starter, gear
  stick (hold), look left/right/up/down, recentre camera, change camera,
  drivetrain, switch car, place other car, reset, 30 FPS lock.
- Clicking a binding shows "PRESS A KEY". The next key or mouse button becomes
  the binding. Esc cancels. Any key or mouse button can be bound except Esc,
  F1, F3, 1-9 (call), Alt, the Windows key, and the left button, which clicks
  the menu.
- Binding a key that another action uses swaps the two.
- DEFAULTS on this tab restores the bindings and the sensitivity.
- The help overlay and the "STALLED" hint show the bound names.

## 6. Saved settings

- `car_sim.cfg` in the program's folder. Text, one `name=value` per line.
  Both cars' setup and paint, PHYSICS, GRAPHICS, AUDIO, CONTROLS and the 30
  FPS lock (call).
- Read at start, before the first frame. Missing file: defaults. An unknown
  line or a bad value is ignored; a number outside its range is clamped.
- Written when the menu closes, on QUIT and on a close request, and only if
  something changed. T and L while driving are written at the next of these.
- Written to `car_sim.new`, then the old file is deleted and the new one
  renamed. If the power is cut in between, the start reads `car_sim.new`.
  A failed write leaves the old file and says "SETTINGS NOT SAVED" in the HUD.

## 7. HUD

The user asked, with the approval pending, for a much more compact rev bar,
speed and slip indicator, a real rpm number, a coherent layout and a much
better look. It need not be the last version. Mockups on a real game frame:
`2026-12-04-drive-lab-hud-A.png`, `-B.png` and `-states.png`. The user picked
**layout B**.

- Dark rounded panels with one style: a thin border, the same colours and one
  clean anti-aliased font for numbers and labels.
- Layout A (not chosen): one dashboard at the bottom centre, 308 x 64. From left: ignition
  key, gear gate, big gear number, speed, rpm bar and rpm number, tyres.
- Layout B (**chosen**): the same pieces in two corners: key and gate at the bottom left
  (122 x 64), the rest at the bottom right (200 x 64).
- The rpm bar: 136 x 9 px (was 200 x 15), 32 segments, blue, then
  yellow near the redline, then red above it; scale from 0 to 1,000 rpm above
  the car's redline. The rpm number next to it is rounded to 10.
- Speed: km/h, large. Gear: large, green when engaged; N in grey otherwise.
- Tyres: four 10 x 18 px boxes (were 22 x 40 plus a bar). Colour is slip
  (green, yellow, red; grey without contact); the fill height is load.
- Top left: small chips for the car (its paint), drivetrain and camera. Top
  right: FPS, with 30 LOCK when on. Messages (STALLED, IMPACT, SOUND OFF,
  SETTINGS NOT SAVED) are chips below the top row. F1 help becomes a panel in
  the same style.
- Panels, digits, labels and the key are images made at build time by a
  Python tool into a header, uploaded once. The font is Aileron (CC0, bundled
  with Pillow); no font file ships. Corners use the colour key, because the GPU
  cannot blend.
- Cost: no more records or CPU time than today's HUD (measured with
  `check_car_sim.py` and `check_psram.py`), none of it in fast memory beyond
  what is freed by the old HUD code.

## Approaches considered

- **Config format:** text (chosen: you can fix or delete a line on a PC, and a
  damaged line costs only itself) or a binary block (smaller, all or nothing).
- **E key:** tap versus hold by time (chosen: it is what the user asked for)
  or a separate starter key (would not need the 0.3 s rule).
- **Sprite:** one image drawn by the GPU from VRAM (chosen, as the project
  rules require for reusable art) or rectangles each frame (more records).

## Limits that shape it

Only 10 KB of fast memory is free, so new code stays in PSRAM except the few
per-frame lines, and `check_psram.py` must still pass. No firmware or GPU
change: the program uses `narm_file_*` and the draw SDK as they are.

## Tests

- Host tests (written first): the E key table above; stick play, gear
  engagement at every sensitivity, no wall jumped; bindings and swaps; config
  round trip, missing, damaged and out-of-range lines.
- Emulator: the three sprite states, the indicator states, the CONTROLS tab,
  a save then a load through mocked files, no repeated sprite upload.
- On the board (by the user): feel of the stick, the 0.3 s tap, and that the
  settings survive a power cycle.

## Left to the builder

Exact sprite pixels, colour values, row order and file key names.
