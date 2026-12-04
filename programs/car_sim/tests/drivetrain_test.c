// Host checks of DRIVE LAB's manual gearbox and engine: gear selection, the
// W (throttle) and S (brake) controls, the engine as its own spinning mass,
// the invisible clutch, the ignition and starter, push starts, and the
// state cars keep. The same cs_*.tch files the NARM program uses, compiled
// with gcc. Every check runs at 240 Hz and again at 120 Hz.
//
//   gcc -O2 -std=c99 -I.. tests/drivetrain_test.c -o drivetrain_test -lm && ./drivetrain_test
//
// (from programs/car_sim). Spec:
// docs/superpowers/specs/2026-12-02-drive-lab-manual-gearbox-design.md
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"

static int failures;
static const char *modeName = "";

static void check(const char *what, double value, double lo, double hi, const char *unit) {
    int ok = value >= lo && value <= hi;
    if (!ok) ++failures;
    printf("%s%-58s %10.3f %-5s [%g .. %g] %s\n", modeName, what, value, unit, lo, hi, ok ? "ok" : "FAIL");
}

static int finite_state(void) {
    for (int i = 0; i < 3; ++i) if (!isfinite(csPos[i]) || !isfinite(csVel[i])) return 0;
    for (int w = 0; w < 4; ++w) if (!isfinite(csWheelSpin[w])) return 0;
    return 1;
}

static void inputs(float throttle, float brake, float steer, int handbrake) {
    csInThrottle = throttle; csInBrake = brake; csInSteer = steer; csInHandbrake = handbrake;
}

// Steps `seconds`; returns 0 as soon as the state is not finite.
static int run(double seconds) {
    int steps = (int)(seconds / csStep + 0.5);
    for (int i = 0; i < steps; ++i) {
        cs_car_step(csStep);
        if (!finite_state()) return 0;
    }
    return 1;
}

// The car on the flat straight at (300, -900), facing +z, at rest.
static void on_straight(void) {
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    run(1.0);
}

// ---- Task 1: gear selection and the W/S controls -------------------------------------

static void dt_neutral_no_drive(void) {
    on_straight();
    cs_select_gear(csC, CS_GEAR_N);
    inputs(1, 0, 0, 0);
    int ok = run(3.0);
    check("dt_neutral_no_drive: |speed| after 3 s of W", ok ? fabs(csSpeed) : 99.0, 0.0, 0.1, "m/s");
}

static void dt_reverse_with_w(void) {
    on_straight();
    cs_select_gear(csC, CS_GEAR_R);
    inputs(1, 0, 0, 0);
    int ok = run(3.0);
    check("dt_reverse_with_w: speed after 3 s of W in R", ok ? csSpeed : 99.0, -100.0, -2.0, "m/s");
}

static void dt_s_brakes_in_reverse(void) {
    on_straight();
    cs_select_gear(csC, CS_GEAR_R);
    inputs(1, 0, 0, 0);
    for (int i = 0; i < (int)(10.0 / csStep) && csSpeed > -5.0f; ++i) if (!run(csStep)) break;
    inputs(0, 1, 0, 0);
    double maxSpeed = -100.0;
    int steps = (int)(3.0 / csStep + 0.5);
    for (int i = 0; i < steps; ++i) {
        cs_car_step(csStep);
        if (csSpeed > maxSpeed) maxSpeed = csSpeed;
    }
    check("dt_s_brakes_in_reverse: |speed| after 3 s of S", fabs(csSpeed), 0.0, 0.5, "m/s");
    // The body rocks back a little after a hard stop (about 0.06 m/s); S
    // driving the car forwards would show far more.
    check("dt_s_brakes_in_reverse: never forwards (rock only)", maxSpeed, -100.0, 0.1, "m/s");
}

static void dt_s_never_selects_reverse(void) {
    on_straight();
    cs_select_gear(csC, 1);
    inputs(0, 1, 0, 0);
    run(2.0);
    check("dt_s_never_selects_reverse: gear after 2 s of S", csGear, 1, 1, "");
}

static void dt_gear_stays(void) {
    on_straight();
    cs_select_gear(csC, 3);
    inputs(1, 0, 0, 0);
    run(20.0);
    check("dt_gear_stays: gear after 20 s of W in 3rd", csGear, 3, 3, "");
}

// ---- Task 2: the engine as a spinning mass, the invisible clutch ---------------------

// On the straight, rolling forwards at kmh with matched wheel spin, then the
// gear selected (so a gear selected while moving).
static void rolling(int gear, float kmh) {
    on_straight();
    csVel[2] = kmh / 3.6f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
    cs_select_gear(csC, gear);
}

// Steps until the engine stops firing or `seconds` pass; returns 1 if it stalled.
static int stalls_within(double seconds) {
    int steps = (int)(seconds / csStep + 0.5);
    for (int i = 0; i < steps; ++i) {
        cs_car_step(csStep);
        if (!finite_state()) return 0;
        if (!csC->firing) return 1;
    }
    return 0;
}

// Steps `seconds`; returns 0 if the engine stopped firing at any step.
static int keeps_firing(double seconds) {
    int fired = 1;
    int steps = (int)(seconds / csStep + 0.5);
    for (int i = 0; i < steps; ++i) {
        cs_car_step(csStep);
        if (!csC->firing) fired = 0;
    }
    return fired;
}

static void dt_pull_away_1st_2nd(void) {
    on_straight();
    cs_select_gear(csC, 1);
    inputs(1, 0, 0, 0);
    check("dt_pull_away_1st_2nd: 1st, firing throughout 3 s of W", keeps_firing(3.0), 1, 1, "");
    check("dt_pull_away_1st_2nd: 1st, speed after 3 s", csSpeed * 3.6, 15.0, 200.0, "km/h");
    on_straight();
    cs_select_gear(csC, 2);
    inputs(1, 0, 0, 0);
    check("dt_pull_away_1st_2nd: 2nd, firing throughout 3 s of W", keeps_firing(3.0), 1, 1, "");
    check("dt_pull_away_1st_2nd: 2nd, speed after 3 s", csSpeed * 3.6, 8.0, 200.0, "km/h");
}

static void dt_pull_away_tall_stalls(void) {
    const char *names[3] = { "dt_pull_away_tall_stalls: 4th stalls within 3 s",
                             "dt_pull_away_tall_stalls: 5th stalls within 3 s",
                             "dt_pull_away_tall_stalls: 6th stalls within 3 s" };
    for (int g = 4; g <= 6; ++g) {
        on_straight();
        cs_select_gear(csC, g);
        inputs(1, 0, 0, 0);
        check(names[g - 4], stalls_within(3.0), 1, 1, "");
    }
}

static void dt_lug_6th_20_stalls(void) {
    rolling(6, 20.0f);
    inputs(1, 0, 0, 0);
    check("dt_lug_6th_20_stalls: stalls within 3 s", stalls_within(3.0), 1, 1, "");
}

static void dt_6th_50_pulls(void) {
    rolling(6, 50.0f);
    inputs(1, 0, 0, 0);
    int fired = keeps_firing(3.0);
    check("dt_6th_50_pulls: firing throughout 3 s of W", fired, 1, 1, "");
    check("dt_6th_50_pulls: speed after 3 s", csSpeed * 3.6, 52.0, 200.0, "km/h");
}

static void dt_brake_to_stop_in_3rd(void) {
    rolling(3, 50.0f);
    inputs(0, 1, 0, 0);
    for (int i = 0; i < (int)(10.0 / csStep) && fabs(csSpeed) > 0.05; ++i) cs_car_step(csStep);
    int fired = keeps_firing(2.0);
    check("dt_brake_to_stop_in_3rd: firing after the stop + 2 s", fired, 1, 1, "");
    check("dt_brake_to_stop_in_3rd: rpm after the stop + 2 s", csEngineRpm, CS_IDLE_RPM - 150.0, CS_IDLE_RPM + 150.0, "rpm");
}

static void dt_clutch_hysteresis(void) {
    rolling(1, 20.0f);
    inputs(0, 0, 0, 0);
    int prev = csC->clutchOpened, opens = 0;
    for (int i = 0; i < (int)(30.0 / csStep); ++i) {
        cs_car_step(csStep);
        if (csC->clutchOpened && !prev) ++opens;
        prev = csC->clutchOpened;
        if (fabs(csSpeed) < 0.05 && i > (int)(1.0 / csStep)) break;
    }
    check("dt_clutch_hysteresis: clutch opens (0 -> 1) coasting to a stop", opens, 1, 1, "");
}

static void dt_handbrake_turn_w_held(void) {
    rolling(2, 40.0f);
    inputs(1, 0, 0, 0);
    int fired = keeps_firing(0.5);
    inputs(1, 0, 1, 1);
    fired &= keeps_firing(1.2);
    double released = csSpeed;
    inputs(1, 0, 0, 0);
    fired &= keeps_firing(2.0);
    check("dt_handbrake_turn_w_held: firing throughout", fired, 1, 1, "");
    check("dt_handbrake_turn_w_held: speed gained 2 s after the release", (csSpeed - released) * 3.6, 2.0, 200.0, "km/h");
}

// The wheels locked from speed in gear, W released (w 0) or held (w 1): the
// clutch has slipped on the way down when the wheels stop, and still opens
// for the driver.
static void dt_locked_wheels(int w) {
    int stalls = 0, cases = 0;
    for (int gear = 1; gear <= 6; ++gear)
        for (int kmh = 30; kmh <= 150; kmh += 30)
            for (int hand = 0; hand < 2; ++hand) {
                if (kmh > 40 * gear) continue;          // above the redline
                rolling(gear, (float)kmh);
                inputs(0, 0, 0, 0);
                run(0.5);
                if (!csC->firing) continue;             // too slow for the gear
                inputs((float)w, hand ? 0.0f : 1.0f, hand ? 0.6f : 0.0f, hand);
                ++cases;
                if (!keeps_firing(1.5)) ++stalls;
            }
    check(w ? "dt_locked_wheels: W held, cases run" : "dt_locked_wheels: W released, cases run", cases, 20, 100, "");
    check(w ? "dt_locked_wheels: W held, stalls" : "dt_locked_wheels: W released, stalls", stalls, 0, 0, "");
}

static void dt_overrev_1st_at_100(void) {
    rolling(CS_GEAR_N, 100.0f);
    inputs(0, 0, 0, 0);
    run(1.0);
    double neutralSpeed = csSpeed;
    rolling(CS_GEAR_N, 100.0f);
    inputs(0, 0, 0, 0);
    cs_select_gear(csC, 1);
    // The driven wheels skid first (the engine's reflected inertia is far
    // larger than theirs), then the road spins the engine up: the peak comes
    // within 2.5 s.
    double peak = 0.0, after1 = 0.0;
    int ok = 1;
    for (int i = 0; i < (int)(2.5 / csStep + 0.5); ++i) {
        cs_car_step(csStep);
        if (!finite_state() || !isfinite(csEngineRpm)) ok = 0;
        if (csEngineRpm > peak) peak = csEngineRpm;
        if (i == (int)(1.0 / csStep + 0.5) - 1) after1 = csSpeed;
    }
    check("dt_overrev_1st_at_100: peak rpm within 2.5 s", peak, CS_REDLINE_RPM + 1000.0, 1e9, "rpm");
    check("dt_overrev_1st_at_100: speed below neutral's after 1 s", (neutralSpeed - after1) * 3.6, 1.0, 200.0, "km/h");
    check("dt_overrev_1st_at_100: every value finite", ok, 1, 1, "");
}

static void dt_reverse_while_rolling_forward(void) {
    rolling(2, 30.0f);
    inputs(0, 0, 0, 0);
    run(0.3);
    cs_select_gear(csC, CS_GEAR_R);
    double minRpm = 1e9;
    int ok = 1;
    for (int i = 0; i < (int)(3.0 / csStep + 0.5); ++i) {
        cs_car_step(csStep);
        if (!finite_state() || !isfinite(csEngineRpm)) ok = 0;
        if (csEngineRpm < minRpm) minRpm = csEngineRpm;
    }
    check("dt_reverse_while_rolling_forward: every value finite", ok, 1, 1, "");
    check("dt_reverse_while_rolling_forward: lowest rpm", minRpm, 0.0, 1e9, "rpm");
}

// Engine stopped and off, in 1st, no handbrake, at (x, z) facing (dx, dz):
// the distance it creeps in 10 s after a 1 s settle.
static double parked_creep(float x, float z, float dx, float dz) {
    cs_car_reset(x, z, dx, dz);
    csC->ignition = 0; csC->firing = 0; csEngineRpm = 0.0f;
    cs_select_gear(csC, 1);
    inputs(0, 0, 0, 0);
    run(1.0);
    float p0x = csPos[0], p0z = csPos[2];
    if (!run(10.0)) return 99.0;
    return sqrt((csPos[0] - p0x) * (csPos[0] - p0x) + (csPos[2] - p0z) * (csPos[2] - p0z));
}

static void dt_parked_in_gear(void) {
    float n[3];
    cs_ground(38.0f, 85.0f, n);
    check("dt_parked_in_gear_moderate_slope: ground normal y (11 deg)", n[1], 0.975, 0.985, "");
    double moderate = parked_creep(38.0f, 85.0f, 1.0f, 0.0f);
    check("dt_parked_in_gear_moderate_slope: creep in 10 s", moderate, 0.0, 0.25, "m");
    // The steepest point of the hill near (60, 30), facing up its slope.
    float bx = 60.0f, bz = 30.0f, by = 1.0f;
    for (int i = -15; i <= 15; ++i)
        for (int j = -15; j <= 15; ++j) {
            float x = 60.0f + (float)i, z = 30.0f + (float)j;
            cs_ground(x, z, n);
            if (n[1] < by) { by = n[1]; bx = x; bz = z; }
        }
    cs_ground(bx, bz, n);
    float hl = sqrtf(n[0] * n[0] + n[2] * n[2]);
    check("dt_parked_in_gear_steep: ground normal y (20 deg or more)", n[1], 0.0, 0.94, "");
    double steep = parked_creep(bx, bz, -n[0] / hl, -n[2] / hl);
    check("dt_parked_in_gear_steep: creeps more than the moderate slope", steep - moderate, 0.001, 1e9, "m");
}

// W tapped at rest in 1st, 2nd, 3rd and R, for 0.1 to 0.5 s: the clutch
// stops closing and opens again when W is released, so the engine idles on.
static void dt_tap_w_keeps_idling(void) {
    int gears[4] = { 1, 2, 3, CS_GEAR_R };
    int stalls = 0;
    for (int g = 0; g < 4; ++g)
        for (int k = 1; k <= 5; ++k) {
            on_straight();
            cs_select_gear(csC, gears[g]);
            inputs(1, 0, 0, 0);
            int fired = keeps_firing(0.1 * k);
            inputs(0, 0, 0, 0);
            fired &= keeps_firing(3.0);
            if (!fired) ++stalls;
        }
    check("dt_tap_w_keeps_idling: stalls in 20 taps", stalls, 0, 0, "");
}

static void dt_shift_storm(void) {
    rolling(2, 30.0f);
    int gears[4] = { CS_GEAR_N, 1, 2, 3 };
    int steps = (int)(5.0 / csStep + 0.5), flips = 0, ok = 1;
    double minRpm = 1e9;
    int prev = csC->clutchLocked;
    for (int i = 0; i < steps; ++i) {
        if (i % 3 == 0) cs_select_gear(csC, gears[(i / 3) % 4]);
        if (i % 7 == 0) inputs(csInThrottle > 0.0f ? 0.0f : 1.0f, 0, 0, 0);
        cs_car_step(csStep);
        if (!finite_state() || !isfinite(csEngineRpm)) ok = 0;
        if (csEngineRpm < minRpm) minRpm = csEngineRpm;
        if (csC->clutchLocked != prev) ++flips;
        prev = csC->clutchLocked;
    }
    check("dt_shift_storm: every value finite", ok, 1, 1, "");
    check("dt_shift_storm: lowest rpm", minRpm, 0.0, 1e9, "rpm");
    check("dt_shift_storm: lock/slip flips per 2 steps", 2.0 * flips / steps, 0.0, 0.999, "");
}

// ---- Task 3: ignition, starter, push start --------------------------------------------

// The ignition on and the engine dead, as after a stall.
static void stall_engine(struct CsCar *c) {
    c->ignition = 1; c->firing = 0; c->engineRpm = 0.0f;
}

// One 60 Hz frame with E up or down, then its physics steps.
static int eHeld;
static int eStarter;        // the starter ran in any frame since it was cleared
static void e_frame(int down) {
    cs_engine_key(csC, down, down && !eHeld, 1.0f / 60.0f);
    eHeld = down;
    if (csC->inStarter) eStarter = 1;
    run(1.0 / 60.0);
}

static void e_frames(double seconds, int down) {
    for (int f = 0; f < (int)(seconds * 60.0 + 0.5); ++f) e_frame(down);
}

static double moved_from(const float *p) {
    double dx = csPos[0] - p[0], dz = csPos[2] - p[2];
    return sqrt(dx * dx + dz * dz);
}

static void stalled_on_straight(int gear) {
    on_straight();
    stall_engine(csC);
    cs_select_gear(csC, gear);
    eHeld = 0;
}

static void dt_starter_neutral(void) {
    stalled_on_straight(CS_GEAR_N);
    e_frames(1.0, 1);
    check("dt_starter_neutral: firing within 1 s of E", csC->firing, 1, 1, "");
    e_frames(2.0, 0);
    check("dt_starter_neutral: firing 2 s after release", csC->firing, 1, 1, "");
    check("dt_starter_neutral: rpm 2 s after release", csEngineRpm, CS_IDLE_RPM - 150.0, CS_IDLE_RPM + 150.0, "rpm");
}

static void dt_starter_first_and_sixth(void) {
    float p[3];
    stalled_on_straight(1);
    for (int i = 0; i < 3; ++i) p[i] = csPos[i];
    int frames = 0;
    while (frames < 150 && !csC->firing) { e_frame(1); ++frames; }
    double first = csPos[2] - p[2];
    check("dt_starter_first_creeps: firing within 2.5 s", csC->firing, 1, 1, "");
    check("dt_starter_first_creeps: moved forward by then", first, 0.05, 20.0, "m");
    e_frames(2.0, 0);
    check("dt_starter_first_creeps: still firing 2 s after release", csC->firing, 1, 1, "");
    stalled_on_straight(6);
    for (int i = 0; i < 3; ++i) p[i] = csPos[i];
    double peak = 0.0, at = 0.0;
    int fired = 0;
    for (int f = 0; f < 180; ++f) {
        e_frame(1);
        if (csEngineRpm > peak) peak = csEngineRpm;
        if (csC->firing) fired = 1;
        if (f == frames - 1) at = csPos[2] - p[2];
    }
    check("dt_starter_sixth_fails: ever firing in 3 s of E", fired, 0, 0, "");
    check("dt_starter_sixth_fails: peak rpm", peak, 1.0, CS_FIRE_RPM - 1.0, "rpm");
    check("dt_starter_sixth_fails: moved forward in 3 s", csPos[2] - p[2], 0.01, 20.0, "m");
    check("dt_starter_sixth_fails: share of 1st's distance at the same time", at / first, 0.0, 0.999, "");
}

static void dt_starter_uphill_tall(void) {
    cs_car_reset(32.0f, 85.0f, 1.0f, 0.0f);
    stall_engine(csC);
    cs_select_gear(csC, 4);
    inputs(0, 0, 0, 0);
    eHeld = 0;
    int fired = 0;
    for (int f = 0; f < 300; ++f) { e_frame(1); if (csC->firing) fired = 1; }
    check("dt_starter_uphill_tall: ever firing in 5 s of E", fired, 0, 0, "");
}

static void dt_starter_held_after_catch(void) {
    stalled_on_straight(CS_GEAR_N);
    e_frames(3.0, 1);
    check("dt_starter_held_after_catch: firing with E still held", csC->firing, 1, 1, "");
    check("dt_starter_held_after_catch: rpm", csEngineRpm, CS_IDLE_RPM - 150.0, CS_IDLE_RPM + 150.0, "rpm");
    e_frames(1.0, 0);
    check("dt_starter_held_after_catch: firing after release", csC->firing, 1, 1, "");
}

// Taps and holds (CS_KEY_HOLD apart): the tap switches the ignition, the hold
// cranks, and only with the ignition already on.
static void key_setup(int ignition, int firing, int gear) {
    on_straight();
    csC->ignition = ignition;
    csC->firing = firing;
    csC->engineRpm = firing ? CS_IDLE_RPM : 0.0f;
    cs_select_gear(csC, gear);
    eHeld = 0;
    eStarter = 0;
}

static void key_state(const char *what, int ignition, int firing, int starter) {
    char text[80];
    snprintf(text, sizeof text, "%s: ignition", what); check(text, csC->ignition, ignition, ignition, "");
    snprintf(text, sizeof text, "%s: firing", what); check(text, csC->firing, firing, firing, "");
    snprintf(text, sizeof text, "%s: starter ever on", what); check(text, eStarter, starter, starter, "");
}

static void dt_key_tap_and_hold(void) {
    key_setup(0, 0, CS_GEAR_N);
    e_frames(0.1, 1); e_frames(0.2, 0);
    key_state("key_off_tap", 1, 0, 0);
    key_setup(0, 0, CS_GEAR_N);
    e_frames(2.0, 1);
    key_state("key_off_hold", 1, 0, 0);
    e_frames(0.2, 0);
    key_state("key_off_hold released", 1, 0, 0);
    key_setup(1, 0, CS_GEAR_N);
    e_frames(0.1, 1); e_frames(0.2, 0);
    key_state("key_on_tap", 0, 0, 0);
    // The whole start: tap, then hold until it fires; the rest does nothing.
    key_setup(0, 0, CS_GEAR_N);
    e_frames(0.1, 1); e_frames(0.1, 0);
    e_frames(0.25, 1);
    check("key_on_hold: starter at 0.25 s", csC->inStarter, 0, 0, "");
    e_frames(0.15, 1);
    check("key_on_hold: starter at 0.4 s", csC->inStarter, 1, 1, "");
    int frames = 0;
    while (frames < 60 && !csC->firing) { e_frame(1); ++frames; }
    check("key_on_hold: firing within 1 s", csC->firing, 1, 1, "");
    e_frame(1);
    check("key_on_hold: starter off once it fires", csC->inStarter, 0, 0, "");
    e_frames(1.0, 1); e_frames(0.5, 0);
    check("key_on_hold: ignition after the release", csC->ignition, 1, 1, "");
    check("key_on_hold: firing after the release", csC->firing, 1, 1, "");
    // Let go before it fires: the ignition stays on.
    key_setup(1, 0, 6);
    inputs(0, 1, 0, 0);
    e_frames(0.4, 1); e_frames(0.2, 0);
    key_state("key_release_early", 1, 0, 1);
    check("key_release_early: starter off", csC->inStarter, 0, 0, "");
    e_frames(0.5, 1);
    check("key_release_early: the next hold cranks again", csC->inStarter, 1, 1, "");
    // Running: off at once, and holding adds nothing.
    key_setup(1, 1, CS_GEAR_N);
    e_frames(0.1, 1);
    key_state("key_running_tap", 0, 0, 0);
    key_setup(1, 1, CS_GEAR_N);
    e_frames(2.0, 1);
    key_state("key_running_hold", 0, 0, 0);
    // The engine fires by itself (a push start) during a short press.
    key_setup(1, 0, CS_GEAR_N);
    e_frames(0.1, 1);
    csC->firing = 1; csC->engineRpm = CS_IDLE_RPM;
    e_frames(0.05, 1); e_frames(0.2, 0);
    key_state("key_push_start", 1, 1, 0);
    // A stall with E still held from the start: nothing until a new press.
    key_setup(1, 0, CS_GEAR_N);
    e_frames(1.5, 1);
    check("key_stall_while_held: it fired", csC->firing, 1, 1, "");
    stall_engine(csC);
    eStarter = 0;
    e_frames(1.0, 1);
    key_state("key_stall_while_held", 1, 0, 0);
    e_frames(0.1, 0); e_frames(0.5, 1);
    check("key_stall_while_held: a new hold cranks", csC->inStarter, 1, 1, "");
    // X while E is held: the car left stops cranking, the other ignores E.
    key_setup(1, 0, 6);
    inputs(0, 1, 0, 0);
    e_frames(0.4, 1);
    struct CsCar *left = csC;
    cs_park(left);
    csC = &csCars[1];
    cs_engine_off(csC);
    cs_engine_key_cancel(csC);
    eStarter = 0;
    e_frames(1.0, 1);
    check("key_switch_car: starter of the car left", left->inStarter, 0, 0, "");
    key_state("key_switch_car: other car", 0, 0, 0);
    csC = left;
    e_frames(1.0, 1);
    check("key_switch_car: back, E still held", csC->inStarter, 0, 0, "");
    // A reset ends the press too.
    key_setup(1, 0, CS_GEAR_N);
    e_frames(0.2, 1);
    cs_car_reset(0.0f, 0.0f, 0.0f, 1.0f);
    e_frames(0.5, 1); e_frames(0.2, 0);
    key_state("key_reset", 1, 1, 0);
}

static void dt_key_off_while_driving(void) {
    rolling(CS_GEAR_N, 60.0f);
    inputs(0, 0, 0, 0);
    run(2.0);
    double neutral = csSpeed;
    rolling(3, 60.0f);
    inputs(0, 0, 0, 0);
    eHeld = 0;
    run(0.5);
    e_frames(1.0, 1);                // E held on: it must not crank or restart
    check("dt_key_off_while_driving: ignition with E held on", csC->ignition, 0, 0, "");
    check("dt_key_off_while_driving: firing", csC->firing, 0, 0, "");
    check("dt_key_off_while_driving: starter", csC->inStarter, 0, 0, "");
    check("dt_key_off_while_driving: |rpm - gearbox rpm|", fabs(csEngineRpm - csC->gearboxRpm), 0.0, 5.0, "rpm");
    e_frames(0.5, 0);
    check("dt_key_off_while_driving: slower than in neutral after 2 s", (neutral - csSpeed) * 3.6, 0.5, 60.0, "km/h");
    // At rest in neutral E starts it again.
    inputs(0, 1, 0, 0);
    run(4.0);
    cs_select_gear(csC, CS_GEAR_N);
    e_frames(0.1, 1);
    e_frames(0.1, 0);
    e_frames(1.0, 1);
    e_frames(1.0, 0);
    check("dt_key_off_while_driving: restarts in neutral", csC->firing, 1, 1, "");
}

static void dt_push_start(void) {
    rolling(CS_GEAR_N, 15.0f);
    inputs(0, 0, 0, 0);
    run(1.0);
    double neutral = csSpeed;
    for (int on = 1; on >= 0; --on) {
        rolling(2, 15.0f);
        stall_engine(csC);
        csC->ignition = on;
        inputs(0, 0, 0, 0);
        int fired = 0;
        for (int i = 0; i < (int)(1.0 / csStep); ++i) { cs_car_step(csStep); if (csC->firing) fired = 1; }
        if (on) {
            check("dt_push_start: firing within 1 s", fired, 1, 1, "");
            run(2.0);
            check("dt_push_start: still firing 2 s later", csC->firing, 1, 1, "");
        } else {
            check("dt_push_no_ignition: ever firing", fired, 0, 0, "");
            check("dt_push_no_ignition: slower than in neutral after 1 s", (neutral - csSpeed) * 3.6, 0.5, 15.0, "km/h");
        }
    }
}

static void dt_push_by_other_car(void) {
    csC = &csCars[1];
    cs_car_reset(300.0f, -880.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    run(1.0);
    stall_engine(csC);
    cs_select_gear(csC, 2);
    csC = &csCars[0];
    csActive = 0;
    cs_car_reset(300.0f, -887.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    run(1.0);
    csVel[2] = 20.0f / 3.6f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
    int fired = 0;
    for (int i = 0; i < (int)(2.0 / csStep); ++i) { cs_world_step(csStep); if (csCars[1].firing) fired = 1; }
    check("dt_push_by_other_car: the pushed car fires", fired, 1, 1, "");
    csC = &csCars[1];
    cs_car_reset(0.0f, -600.0f, 0.0f, 1.0f);
    csC = &csCars[0];
}

// ---- Task 4: cars keep their state; sleeping ------------------------------------------

// Steps the world for at most `seconds`; returns when car 1 fell asleep (s),
// or -1.
static double world_until_asleep(double seconds) {
    for (int i = 0; i < (int)(seconds / csStep); ++i) {
        if (csCars[1].sleeping) return i * csStep;
        cs_world_step(csStep);
    }
    return csCars[1].sleeping ? seconds : -1.0;
}

// Car 1 at rest on the straight, not driven; car 0 is out of the way.
static void other_at_rest(void) {
    csC = &csCars[0];
    csActive = 0;
    cs_car_reset(500.0f, 500.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    csC = &csCars[1];
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 1);
    run(2.0);
    cs_park(&csCars[1]);
    csCars[1].restTime = 0.0f;
    csCars[1].sleeping = 0;
}

static void dt_sleep_only_steady(void) {
    other_at_rest();
    double t = world_until_asleep(3.0);
    check("dt_sleep_only_steady: idling in neutral, asleep after", t, 0.9, 1.3, "s");
    check("dt_sleep_only_steady: asleep idling, still firing", csCars[1].firing, 1, 1, "");
    // Still revving down to idle: awake until it is there.
    other_at_rest();
    csCars[1].engineRpm = 5000.0f;
    t = world_until_asleep(10.0);
    check("dt_sleep_only_steady: from 5,000 rpm firing, asleep after", t, 1.0, 9.0, "s");
    check("dt_sleep_only_steady: asleep at the idle speed", csCars[1].engineRpm, 840, 910, "rpm");
    other_at_rest();
    csCars[1].ignition = 0;
    csCars[1].engineRpm = 2000.0f;
    t = world_until_asleep(20.0);
    check("dt_sleep_only_steady: from 2,000 rpm ignition off, asleep after", t, 1.0, 19.0, "s");
    check("dt_sleep_only_steady: rpm when it fell asleep", csCars[1].engineRpm, 0, 0, "rpm");
    // Left stopped in gear: the dead engine holds it, and it sleeps.
    other_at_rest();
    stall_engine(&csCars[1]);
    cs_select_gear(&csCars[1], 1);
    csCars[1].inHandbrake = 0;
    t = world_until_asleep(5.0);
    check("dt_sleep_only_steady: stalled in 1st, asleep after", t, 0.9, 2.0, "s");
    // Left firing in gear, its clutch open: also steady.
    other_at_rest();
    cs_select_gear(&csCars[1], 3);
    t = world_until_asleep(5.0);
    check("dt_sleep_only_steady: idling in 3rd, asleep after", t, 0.9, 2.0, "s");
    csC = &csCars[0];
}

static void dt_park_keeps_state(void) {
    on_straight();
    stall_engine(csC);
    cs_select_gear(csC, 2);
    inputs(1, 1, 1, 0);
    csC->inStarter = 1;
    cs_park(csC);
    check("dt_park_keeps_state: gear", csC->gear, 2, 2, "");
    check("dt_park_keeps_state: ignition", csC->ignition, 1, 1, "");
    check("dt_park_keeps_state: handbrake stays off", csC->inHandbrake, 0, 0, "");
    check("dt_park_keeps_state: inputs and starter off", csInThrottle + csInBrake + csInSteer + csC->inStarter, 0, 0, "");
    csC->inHandbrake = 1;
    cs_park(csC);
    check("dt_park_keeps_state: handbrake stays on", csC->inHandbrake, 1, 1, "");
    cs_engine_off(csC);
    check("dt_engine_off: neutral, ignition off, not firing, 0 rpm",
          csC->gear == CS_GEAR_N && !csC->ignition && !csC->firing && csEngineRpm == 0.0f, 1, 1, "");
    inputs(0, 0, 0, 0);
}

static void dt_move_keeps_engine(void) {
    on_straight();
    csVel[2] = 25.0f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = 25.0f / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 3);
    inputs(0.5f, 0, 0, 0);
    run(1.0);
    float rpm = csEngineRpm;
    inputs(0, 0, 0, 0);
    cs_car_move(320.0f, -850.0f, 0.0f, 1.0f);
    check("dt_move_keeps_engine: at the new place", fabs(csPos[0] - 320.0) + fabs(csPos[2] + 850.0), 0, 0.01, "m");
    check("dt_move_keeps_engine: in 3rd", csGear, 3, 3, "");
    check("dt_move_keeps_engine: firing", csC->firing, 1, 1, "");
    check("dt_move_keeps_engine: rpm kept", csEngineRpm - rpm, 0, 0, "rpm");
    check("dt_move_keeps_engine: speed", csVel[0] * csVel[0] + csVel[2] * csVel[2], 0, 0, "");
    run(1.0);
    check("dt_move_keeps_engine: firing 1 s later", csC->firing, 1, 1, "");
    check("dt_move_keeps_engine: at rest 1 s later", fabs(csSpeed), 0, 0.05, "m/s");
    // A dead engine in gear stops with the car; it does not push it off.
    csC->ignition = 0; csC->firing = 0; csEngineRpm = 3000.0f;
    inputs(0, 0, 0, 1);
    cs_car_move(320.0f, -850.0f, 0.0f, 1.0f);
    check("dt_move_keeps_engine: ignition stays off", csC->ignition, 0, 0, "");
    check("dt_move_keeps_engine: handbrake kept", csC->inHandbrake, 1, 1, "");
    inputs(0, 0, 0, 0);
    run(1.0);
    check("dt_move_keeps_engine: dead in 3rd, rolled", fabs(csPos[2] + 850.0), 0, 0.05, "m");
}

// ---- Final review --------------------------------------------------------------------

// The usual stop in a manual car: into neutral while rolling, brake to a
// stop, pick a gear, drive off.
static void dt_neutral_stop_then_drive(void) {
    int gears[3] = { 1, 2, CS_GEAR_R }, stalls = 0;
    double slowest = 99.0;
    for (int k = 0; k < 3; ++k)
        for (int brakeHeld = 0; brakeHeld < 2; ++brakeHeld) {
            rolling(2, 30.0f);
            inputs(0, 0, 0, 0);
            run(0.5);
            cs_select_gear(csC, CS_GEAR_N);
            inputs(0, 1, 0, 0);
            run(4.0);
            inputs(0, (float)brakeHeld, 0, 0);
            cs_select_gear(csC, gears[k]);
            if (!keeps_firing(1.0)) { ++stalls; continue; }
            inputs(1, 0, 0, 0);
            if (!keeps_firing(3.0)) { ++stalls; continue; }
            if (fabs(csSpeed) < slowest) slowest = fabs(csSpeed);
        }
    check("dt_neutral_stop_then_drive: stalls (1st, 2nd, R)", stalls, 0, 0, "");
    check("dt_neutral_stop_then_drive: slowest after 3 s of W", slowest, 2.0, 40.0, "m/s");
}

// Down through the gears with S held to a stop.
static void dt_downshift_while_braking(void) {
    int stalls = 0, cases = 0;
    for (int abs = 0; abs < 2; ++abs)
        for (int from = 2; from <= 6; ++from)
            for (int step = 0; step < 6; ++step) {
                rolling(from, 25.0f * from);
                csAbs = abs;
                inputs(0, 0, 0, 0);
                run(0.5);
                inputs(0, 1, 0, 0);
                int fired = 1;
                for (int g = from - 1; g >= 1 && fired; --g) {
                    fired &= keeps_firing(0.05 + 0.1 * step);
                    cs_select_gear(csC, CS_GEAR_N);
                    fired &= keeps_firing(0.05);
                    cs_select_gear(csC, g);
                }
                fired &= keeps_firing(4.0);
                ++cases;
                if (!fired) ++stalls;
            }
    csAbs = 0;
    check("dt_downshift_while_braking: cases", cases, 60, 60, "");
    check("dt_downshift_while_braking: stalls", stalls, 0, 0, "");
}

// Over-revved on a closed throttle, the engine brakes as hard firing as off.
static void dt_overrev_brakes_hard(void) {
    double lost[2];
    for (int on = 0; on < 2; ++on) {
        rolling(1, 100.0f);
        inputs(0, 0, 0, 0);
        run(2.0);
        for (int w = 0; w < 4; ++w) csWheelSpin[w] = 100.0f / 3.6f / CS_WHEEL_RADIUS;
        csVel[2] = 100.0f / 3.6f; csVel[0] = 0.0f;
        csC->ignition = on;
        if (!on) csC->firing = 0;
        run(0.3);
        double before = csSpeed;
        run(1.0);
        lost[on] = before - csSpeed;
    }
    check("dt_overrev_brakes_hard: speed lost, firing / off", lost[1] / lost[0], 0.9, 1.1, "");
}

// The menu's weakest engines still drive off in 1st, 2nd and R.
static void dt_weak_engine_pulls_away(void) {
    int gears[3] = { 1, 2, CS_GEAR_R }, stalls = 0;
    for (int pct = 50; pct <= 100; pct += 5)
        for (int k = 0; k < 3; ++k) {
            on_straight();
            if (gears[k] == 2 && pct < 70) continue;     // too weak for 2nd
            csC->torqueScale = pct * 0.01f;
            cs_select_gear(csC, gears[k]);
            inputs(1, 0, 0, 0);
            if (!keeps_firing(3.0)) ++stalls;
        }
    csC->torqueScale = 1.0f;
    check("dt_weak_engine_pulls_away: stalls at 50-100% torque (2nd: 70-100%)", stalls, 0, 0, "");
}

// The engine speed has no jump when the clutch locks: no more than its own
// torque and the clutch's could change it in a step (about 0.15 of which is
// the margin), and the launch is the same car at any step rate.
static double launchSpeed[2];
static void dt_smooth_lock(void) {
    for (int gear = 1; gear <= 2; ++gear) {
        on_straight();
        cs_select_gear(csC, gear);
        inputs(1, 0, 0, 0);
        double worst = 0.0;
        for (int i = 0; i < (int)(3.0 / csStep); ++i) {
            double rpm = csEngineRpm;
            cs_car_step(csStep);
            if (fabs(csEngineRpm - rpm) > worst) worst = fabs(csEngineRpm - rpm);
        }
        check(gear == 1 ? "dt_smooth_lock: 1st, largest rpm change in a step" : "dt_smooth_lock: 2nd, largest rpm change in a step",
              worst, 0.0, 36000.0 * csStep, "rpm");
        if (gear == 1) launchSpeed[csStepHz == 240 ? 0 : 1] = csSpeed;
    }
    if (csStepHz == 120)
        check("dt_smooth_lock: speed after 3 s in 1st, 120 / 240 Hz", launchSpeed[1] / launchSpeed[0], 0.96, 1.04, "");
}

static void checks(void) {
    dt_neutral_no_drive();
    dt_reverse_with_w();
    dt_s_brakes_in_reverse();
    dt_s_never_selects_reverse();
    dt_gear_stays();
    dt_pull_away_1st_2nd();
    dt_pull_away_tall_stalls();
    dt_lug_6th_20_stalls();
    dt_6th_50_pulls();
    dt_brake_to_stop_in_3rd();
    dt_clutch_hysteresis();
    dt_handbrake_turn_w_held();
    dt_locked_wheels(0);
    dt_locked_wheels(1);
    dt_overrev_1st_at_100();
    dt_reverse_while_rolling_forward();
    dt_parked_in_gear();
    dt_tap_w_keeps_idling();
    dt_shift_storm();
    dt_starter_neutral();
    dt_starter_first_and_sixth();
    dt_starter_uphill_tall();
    dt_starter_held_after_catch();
    dt_key_tap_and_hold();
    dt_key_off_while_driving();
    dt_push_start();
    dt_push_by_other_car();
    dt_sleep_only_steady();
    dt_park_keeps_state();
    dt_move_keeps_engine();
    dt_neutral_stop_then_drive();
    dt_downshift_while_braking();
    dt_overrev_brakes_hard();
    dt_weak_engine_pulls_away();
    dt_smooth_lock();
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    const char *names[2] = { "240 ", "120 " };
    for (int k = 0; k < 2; ++k) {
        cs_set_step_rate(k == 0 ? 240 : 120);
        modeName = names[k];
        checks();
    }
    cs_set_step_rate(240);
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
