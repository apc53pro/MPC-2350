// Host checks of the car_sim vehicle model: the same cs_terrain.tch and
// cs_physics.tch the NARM program uses, compiled with gcc.
//
//   gcc -O2 -std=c99 -I.. physics_test.c -o physics_test -lm && ./physics_test
//
// Each check drives a scripted manoeuvre and compares a measured quantity
// with the range a real ~1250 kg, 140 hp, 1.05 mu car would give. It fails
// on any non-finite state too. The whole set runs twice, once per wheel
// contact model (ray, then tyre shape); then come the tyre shape's own
// checks: its geometry queries against brute-force references, and the
// curb and wall behaviour it exists for, compared with the ray.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_detail.tch"
#include "../cs_audio_rules.tch"
#include "../cs_stick.tch"
#include "../cs_controls.tch"
#include "../cs_menu_rows.tch"

// Steps in sec seconds at the current step rate.
#define STEPS(sec) ((int)((sec) * csStepHz + 0.5))

static int failures;
static const char *modeName = "";

static void check(const char *what, double value, double lo, double hi, const char *unit) {
    int ok = value >= lo && value <= hi;
    printf("%s%-44s %10.3f %-6s [%g .. %g] %s\n", modeName, what, value, unit, lo, hi, ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

static int finite_state(void) {
    for (int i = 0; i < 3; ++i)
        if (!isfinite(csPos[i]) || !isfinite(csVel[i]) || !isfinite(csAng[i])) return 0;
    for (int i = 0; i < 9; ++i) if (!isfinite(csRot[i])) return 0;
    for (int w = 0; w < 4; ++w) if (!isfinite(csWheelSpin[w])) return 0;
    return 1;
}

static void inputs(float throttle, float brake, float steer, int handbrake) {
    csInThrottle = throttle; csInBrake = brake; csInSteer = steer; csInHandbrake = handbrake;
}

// The scripted test driver for the manual gearbox: with the throttle held it
// pulls away in 1st from neutral and shifts up at 6,700 rpm in 1..5 (once
// the clutch has engaged: a launch flare is not a shift point), lifting
// off for 0.22 s per shift as a driver does (the old automatic's shift time).
// The lift applies to the step only; the test's own input is kept.
static int driverLift[CS_CARS];

static void test_driver(void) {
    if (!(csInThrottle > 0.0f)) return;
    if (csGear == CS_GEAR_N) { cs_select_gear(csC, 1); return; }
    if (csGear >= 1 && csGear < 6 && csC->clutchLocked && csEngineRpm > 6700.0f) {
        cs_select_gear(csC, csGear + 1);
        driverLift[csC - csCars] = (int)(0.22f / csStep + 0.5f);
    }
}

// Applies the current car's shift lift for one step; returns the test's input.
static float driver_lift(void) {
    float held = csInThrottle;
    int *lift = &driverLift[csC - csCars];
    if (*lift > 0) { --*lift; csInThrottle = 0.0f; }
    return held;
}

// One physics step of the current car, driven by the test driver.
static void step(float dt) {
    test_driver();
    float held = driver_lift();
    cs_car_step(dt);
    csInThrottle = held;
}

// One world step, every car driven by the test driver.
static void world_step(float dt) {
    float held[CS_CARS];
    for (int i = 0; i < CS_CARS; ++i) { csC = &csCars[i]; test_driver(); held[i] = driver_lift(); }
    csC = &csCars[csActive];
    cs_world_step(dt);
    for (int i = 0; i < CS_CARS; ++i) csCars[i].inThrottle = held[i];
}

// Runs seconds of simulation; returns 0 if the state stopped being finite.
static int run(double seconds) {
    int steps = (int)(seconds / csStep + 0.5);
    for (int i = 0; i < steps; ++i) {
        step(csStep);
        if (!finite_state()) return 0;
    }
    return 1;
}

static double speed(void) { return sqrt(csVel[0] * csVel[0] + csVel[1] * csVel[1] + csVel[2] * csVel[2]); }

static void at_rest(void) {
    cs_car_reset(300.0f, -20.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    if (!run(4.0)) { check("rest: finite", 0, 1, 1, ""); return; }
    double load = csLoad[0] + csLoad[1] + csLoad[2] + csLoad[3];
    check("rest: total tyre load / weight", load / (CS_MASS * CS_G), 0.98, 1.02, "");
    check("rest: front axle share", (csLoad[0] + csLoad[1]) / load, 0.53, 0.57, "");
    check("rest: centre of mass height", csPos[1], 0.47, 0.53, "m");
    check("rest: residual speed", speed(), 0.0, 0.01, "m/s");
    // Ten more seconds: nothing creeps or drifts.
    double z0 = csPos[2];
    run(10.0);
    check("rest: creep over 10 s", fabs(csPos[2] - z0), 0.0, 0.02, "m");
}

static void launch(int drive, const char *name, double lo, double hi) {
    char label[64];
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    csDrive = drive;
    inputs(1, 0, 0, 0);
    double t = 0.0, t100 = -1.0;
    int steps = 0;
    while (t < 60.0) {
        step(csStep);
        t += csStep;
        if (++steps % csStepHz == 0 && !finite_state()) break;
        if (t100 < 0.0 && csSpeed >= 100.0 / 3.6) t100 = t;
    }
    snprintf(label, sizeof label, "%s: 0-100 km/h", name);
    check(label, t100, lo, hi, "s");
    if (drive == CS_DRIVE_RWD) {
        check("RWD: speed after 60 s full throttle", csSpeed * 3.6, 205.0, 250.0, "km/h");
        check("RWD: gear after 60 s", csGear, 6, 6, "");
    }
    csDrive = CS_DRIVE_RWD;
}

static void braking(void) {
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(1, 0, 0, 0);
    while (csSpeed < 100.0 / 3.6) step(csStep);
    double z0 = csPos[2];
    inputs(0, 1, 0, 0);
    int steps = 0;
    while (csSpeed > 0.05 && steps < STEPS(20)) { step(csStep); ++steps; }
    // A locking-capable car with mu 1.05 and no ABS: ~38-48 m.
    check("brake: 100-0 km/h distance", csPos[2] - z0, 34.0, 50.0, "m");
    check("brake: heading kept (|x| drift)", fabs(csPos[0] - 300.0), 0.0, 1.0, "m");
}

static void skidpad(void) {
    // Constant steer, throttle held to a target speed; measures the
    // steady lateral acceleration.
    double best = 0.0;
    for (int k = 0; k < 6; ++k) {
        double target = 10.0 + 4.0 * k;   // m/s
        // Rolling in 1st at 4 m/s: the turn's steady state depends on the
        // entry speed, so the launch must not set it.
        cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
        inputs(0, 0, 0.0f, 0);
        run(1.0);
        csVel[2] = 4.0f;
        for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
        cs_select_gear(csC, 1);
        double t = 0.0;
        while (t < 11.0) {
            float steer = t > 1.0 ? 1.0f : 0.0f;
            float th = csSpeed < target ? 0.6f : 0.0f;
            inputs(th, 0, steer, 0);
            step(csStep);
            t += csStep;
        }
        if (!finite_state()) { check("skidpad: finite", 0, 1, 1, ""); return; }
        double v2 = csVel[0] * csVel[0] + csVel[2] * csVel[2];
        double yaw = csAng[1];
        double lat = sqrt(v2) * fabs(yaw) / CS_G;    // a = v * yaw rate
        if (lat > best) best = lat;
    }
    check("skidpad: best steady lateral acceleration", best, 0.80, 1.05, "g");
}

static void handbrake_turn(void) {
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(1, 0, 0, 0);
    while (csSpeed < 14.0) step(csStep);
    inputs(0, 0, 1.0f, 1);
    run(1.2);
    double fwdx = csRot[2], fwdz = csRot[8];
    double heading = atan2(fwdx, fwdz) * 180.0 / 3.14159265;
    check("handbrake turn: heading change after 1.2 s", fabs(heading), 50.0, 200.0, "deg");
    check("handbrake turn: still upright (up.y)", csRot[4], 0.9, 1.0, "");
}

static void jump(void) {
    // Teleport-1-style approach to the kicker at 60 km/h.
    cs_car_reset(0.0f, 70.0f, 0.0f, 1.0f);
    double maxY = 0.0, maxPen = 0.0;
    int hits = 0, airborne = 0, ok = 1;
    for (int i = 0; i < STEPS(9); ++i) {
        float th = csSpeed < 60.0 / 3.6 && csPos[2] < 100.0f ? 1.0f : 0.0f;
        inputs(th, csPos[2] > 140.0f ? 1.0f : 0.0f, 0.0f, 0);
        step(csStep);
        if (!finite_state()) { ok = 0; break; }
        if (csPos[1] > maxY) maxY = csPos[1];
        if (csMaxPenetration > maxPen) maxPen = csMaxPenetration;
        hits += csBodyHits;
        if (!csContact[0] && !csContact[1] && !csContact[2] && !csContact[3]) ++airborne;
    }
    check("jump: finite", ok, 1, 1, "");
    check("jump: peak centre-of-mass height", maxY, 1.9, 4.0, "m");
    check("jump: time with all wheels in the air", airborne * csStep, 0.5, 1.6, "s");
    check("jump: deepest body penetration", maxPen, 0.0, 0.10, "m");
    check("jump: upright afterwards (up.y)", csRot[4], 0.95, 1.0, "");
    printf("    (body contact samples during the run: %d)\n", hits);
}

static void rollover(void) {
    // Upside down, dropped from 1 m: must settle on its roof, not sink or explode.
    cs_car_reset(300.0f, -200.0f, 0.0f, 1.0f);
    for (int i = 1; i < 9; i += 3) { csRot[i] = -csRot[i]; csRot[i - 1] = -csRot[i - 1]; }
    csPos[1] = 2.0f;
    inputs(0, 0, 0, 0);
    int ok = run(6.0);
    check("roof drop: finite", ok, 1, 1, "");
    check("roof drop: resting speed", speed(), 0.0, 0.05, "m/s");
    check("roof drop: centre height (roof contact)", csPos[1], 0.6, 1.0, "m");
    // Sideways launch into a roll.
    cs_car_reset(300.0f, -200.0f, 0.0f, 1.0f);
    csAng[2] = 9.0f;
    csVel[1] = 4.0f;
    ok = run(8.0);
    check("roll: finite", ok, 1, 1, "");
    check("roll: comes to rest", speed(), 0.0, 0.05, "m/s");
    check("roll: above ground", csPos[1], 0.3, 1.2, "m");
}

static void slope_hold(void) {
    // Parked across the side slope (x = 38, uphill to +x) with the handbrake:
    // no more than a slow creep.
    cs_car_reset(38.0f, 85.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 1);
    run(3.0);
    double x0 = csPos[0], z0 = csPos[2];
    run(10.0);
    double moved = sqrt((csPos[0] - x0) * (csPos[0] - x0) + (csPos[2] - z0) * (csPos[2] - z0));
    check("side slope (11 deg) creep over 10 s", moved, 0.0, 0.25, "m");
    check("side slope: roll angle (up.x)", fabs(csRot[1]), 0.15, 0.25, "");
}

static void bumps(void) {
    cs_car_reset(0.0f, 20.0f, 0.0f, 1.0f);
    double peak = 0.0;
    int ok = 1;
    for (int i = 0; i < STEPS(9); ++i) {
        inputs(csSpeed < 40.0 / 3.6 ? (csSpeed < 3.0f ? 1.0f : 0.7f) : 0.0f, 0, 0, 0);
        step(csStep);
        if (!finite_state()) { ok = 0; break; }
        for (int w = 0; w < 4; ++w) if (csLoad[w] > peak) peak = csLoad[w];
    }
    check("speed bumps at 40 km/h: finite", ok, 1, 1, "");
    check("speed bumps: peak wheel load / static", peak / (CS_MASS * CS_G * 0.275), 1.2, 4.0, "");
    check("speed bumps: past the last bump", csPos[2], 65.0, 200.0, "m");
}

static void moguls(void) {
    cs_car_reset(-60.0f, 5.0f, 0.0f, 1.0f);
    int ok = 1;
    for (int i = 0; i < STEPS(12); ++i) {
        inputs(csSpeed < 25.0 / 3.6 ? (csSpeed < 3.0f ? 1.0f : 0.6f) : 0.0f, 0, 0, 0);
        step(csStep);
        if (!finite_state()) { ok = 0; break; }
    }
    check("moguls at 25 km/h: finite", ok, 1, 1, "");
    check("moguls: crossed", csPos[2], 45.0, 200.0, "m");
    check("moguls: upright", csRot[4], 0.9, 1.0, "");
}

static void restore_defaults(void) { cs_car_defaults(csC); }

static double rest_height(void) {
    cs_car_reset(300.0f, -20.0f, 0.0f, 1.0f);
    inputs(0, 0, 0, 0);
    run(4.0);
    return csPos[1];
}

static double brake_distance(void) {
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(1, 0, 0, 0);
    while (csSpeed < 100.0 / 3.6) step(csStep);
    double z0 = csPos[2];
    inputs(0, 1, 0, 0);
    int steps = 0;
    while (csSpeed > 0.05 && steps < STEPS(20)) { step(csStep); ++steps; }
    return csPos[2] - z0;
}

static double launch_time(void) {
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(1, 0, 0, 0);
    double t = 0.0;
    while (t < 30.0 && csSpeed < 100.0 / 3.6) { step(csStep); t += csStep; }
    return t;
}

static void setup_parameters(void) {
    // Ride height follows the offset and is kept when springs or mass change.
    csRideOffset = 0.08f; cs_apply_params();
    check("setup: ride +8 cm, centre of mass height", rest_height(), 0.56, 0.60, "m");
    csRideOffset = -0.05f; cs_apply_params();
    check("setup: ride -5 cm, centre of mass height", rest_height(), 0.43, 0.47, "m");
    restore_defaults();
    csSpringF = 70000.0f; csSpringR = 60000.0f; csMass = 1800.0f; cs_apply_params();
    check("setup: stiff springs, 1800 kg, ride height", rest_height(), 0.47, 0.53, "m");
    double heavy = launch_time();
    restore_defaults();
    check("setup: 1800 kg 0-100 km/h (slower than 9.45 s)", heavy, 11.0, 18.0, "s");
    csTorqueScale = 2.0f;
    double strong = launch_time();
    check("setup: 200% torque 0-100 km/h", strong, 4.0, 8.5, "s");
    // Traction control keeps the strong car's driven wheels near the peak.
    csTc = 1;
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    inputs(1, 0, 0, 0);
    double worst = 0.0;
    for (int i = 0; i < STEPS(3); ++i) {
        step(csStep);
        if (i > 60) for (int w = 2; w < 4; ++w) if (csSlipRatio[w] > worst) worst = csSlipRatio[w];
    }
    check("setup: traction control, worst rear slip ratio", worst, 0.0, 0.25, "");
    double tc = launch_time();
    check("setup: 200% torque with TC, 0-100 km/h", tc, 4.0, 8.5, "s");
    restore_defaults();
    // ABS: shorter than the locked-wheel stop and straight.
    csAbs = 1;
    double abs = brake_distance();
    check("setup: ABS 100-0 km/h distance (locked: 45.8 m)", abs, 34.0, 44.0, "m");
    restore_defaults();
    csBrakeScale = 0.5f; cs_apply_params();
    check("setup: half brake force, 100-0 km/h", brake_distance(), 60.0, 120.0, "m");
    restore_defaults();
}

// ---- Crashes (cs_collide.tch) -------------------------------------------------------

// Places car i at (x, z) heading (dx, dz), rolling at speed v (m/s) in 4th.
static void launch_car(int i, float x, float z, float dx, float dz, float v) {
    csC = &csCars[i];
    cs_car_reset(x, z, dx, dz);
    run(0.5);                                  // settle on the springs
    csVel[0] = dx * v; csVel[2] = dz * v;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = v / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 4);
    inputs(0, 0, 0, 0);
    csC = &csCars[csActive];
}

static int world_run(double seconds, double *worst_front, double *peak_impact) {
    int steps = (int)(seconds / csStep + 0.5);
    for (int k = 0; k < steps; ++k) {
        world_step(csStep);
        for (int i = 0; i < CS_CARS; ++i) {
            struct CsCar *c = &csCars[i];
            for (int j = 0; j < 3; ++j)
                if (!isfinite(c->pos[j]) || !isfinite(c->vel[j]) || !isfinite(c->ang[j])) return 0;
            if (c->impact > *peak_impact) *peak_impact = c->impact;
        }
        if (worst_front) {
            // Front bumper z of car 0 (heading +z).
            float local[3] = { 0.0f, 0.0f, CS_BOX_HZ }, p[3];
            cs_car_point(&csCars[0], local, p);
            if (p[2] > *worst_front) *worst_front = p[2];
        }
    }
    return 1;
}

static void park_far(int i) {
    csC = &csCars[i];
    cs_car_reset(500.0f + 50.0f * i, 500.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[csActive];
}

static void crashes(void) {
    csActive = 0;
    char label[80];
    double speeds[3] = { 30.0, 60.0, 150.0 };
    for (int k = 0; k < 3; ++k) {
        // Head-on into the wall whose face is at z = 61.5.
        park_far(1);
        launch_car(0, -110.0f, 40.0f, 0.0f, 1.0f, (float)(speeds[k] / 3.6));
        double front = -1e9, peak = 0.0;
        int ok = world_run(3.0, &front, &peak);
        snprintf(label, sizeof label, "wall %3.0f km/h: finite", speeds[k]);
        check(label, ok, 1, 1, "");
        snprintf(label, sizeof label, "wall %3.0f km/h: deepest bumper past the face", speeds[k]);
        check(label, front - 61.5, -0.5, 0.35, "m");
        snprintf(label, sizeof label, "wall %3.0f km/h: impact (speed change)", speeds[k]);
        check(label, peak * 3.6, 0.0, speeds[k] * 1.3, "km/h");
        snprintf(label, sizeof label, "wall %3.0f km/h: rebound speed / impact speed", speeds[k]);
        check(label, -csCars[0].vel[2] / (speeds[k] / 3.6), -0.05, 0.3, "");
        // Did not pass the wall (face 61.5 m). How far it rolls back after the
        // rebound is up to the crash: at 240 Hz the 150 km/h car is thrown
        // into the air, at 120 Hz it stays down and coasts back further.
        check("  car still in front of the wall (centre z)", csCars[0].pos[2], 30.0, 60.0, "m");
    }
    // Rear-end: car 0 at 54 km/h into parked car 1.
    csC = &csCars[1];
    cs_car_reset(300.0f, -100.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    run(1.5);
    launch_car(0, 300.0f, -115.0f, 0.0f, 1.0f, 15.0f);
    double peak = 0.0;
    int ok = world_run(0.8, 0, &peak);
    check("rear-end 54 km/h: finite", ok, 1, 1, "");
    double gap = csCars[1].pos[2] - csCars[0].pos[2];
    check("rear-end: centre gap after the hit (no overlap)", gap, 4.0, 30.0, "m");
    check("rear-end: struck car pushed forward", csCars[1].vel[2], 3.0, 15.0, "m/s");
    double p0 = csCars[0].vel[2] + csCars[1].vel[2];
    check("rear-end: momentum kept 0.8 s later (of 15 m/s)", p0, 9.0, 15.5, "m/s");
    check("rear-end: both upright", csCars[0].rot[4] < csCars[1].rot[4] ? csCars[0].rot[4] : csCars[1].rot[4], 0.9, 1.0, "");
    // T-bone: car 1 parked across the path, car 0 at 40 km/h into its side.
    csC = &csCars[1];
    cs_car_reset(300.0f, -200.0f, 1.0f, 0.0f);
    cs_park(csC);
    csInHandbrake = 1;
    run(1.5);
    launch_car(0, 300.0f, -212.0f, 0.0f, 1.0f, 11.1f);
    peak = 0.0;
    ok = world_run(1.5, 0, &peak);
    check("T-bone 40 km/h: finite", ok, 1, 1, "");
    check("T-bone: struck car moved sideways (+z)", csCars[1].pos[2] - (-200.0), 0.5, 15.0, "m");
    {
        float c0[3], c1[3], n[3];
        cs_car_box(&csCars[0], c0);
        float local[3] = { 0.0f, 0.0f, CS_BOX_HZ }, p[3];
        cs_car_point(&csCars[0], local, p);
        cs_car_box(&csCars[1], c1);
        check("T-bone: bumper not inside the other car", cs_box_depth(p, c1, &csCars[1].rot[0], csBoxHalf, n), 0.0, 0.05, "m");
    }
    // Scrape: along the long wall (face at x = -100.5) at 60 km/h, angled 6 deg in.
    park_far(1);
    launch_car(0, -103.0f, -20.0f, 0.105f, 0.994f, 16.7f);
    peak = 0.0;
    ok = world_run(2.0, 0, &peak);
    check("scrape 60 km/h: finite", ok, 1, 1, "");
    check("scrape: stayed on its side of the wall (centre x)", csCars[0].pos[0], -104.5, -101.0, "m");
    check("scrape: still moving along the wall", csCars[0].vel[2], 5.0, 17.0, "m/s");
    // A parked car falls asleep and wakes when hit (checked above by the
    // rear-end push); here: asleep after resting.
    csC = &csCars[1];
    cs_car_reset(320.0f, -300.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[0];
    cs_car_reset(340.0f, -300.0f, 0.0f, 1.0f);
    peak = 0.0;
    world_run(3.0, 0, &peak);
    check("parked car asleep after 3 s", csCars[1].sleeping, 1, 1, "");
}

// ---- Tyre shape (WHEEL CONTACT = SHAPE, cs_tyre.tch) ------------------------------------

// ---- Separate setups per car ------------------------------------------------------

// Car 1's test setup: heavy, stiff and front-wheel drive.
static void heavy_setup(void) {
    csMass = 1800.0f; csSpringF = 70000.0f; csSpringR = 60000.0f; csDrive = CS_DRIVE_FWD;
    cs_apply_params();
}

// Both cars at full throttle in lanes 100 m apart, through the world step;
// writes each car's 0-100 km/h time.
static void race_pair(double *t0, double *t1) {
    for (int i = 0; i < CS_CARS; ++i) {
        csC = &csCars[i];
        cs_car_reset(300.0f + 100.0f * i, -900.0f, 0.0f, 1.0f);
        inputs(1, 0, 0, 0);
    }
    csActive = 0;
    csC = &csCars[0];
    double t = 0.0;
    *t0 = -1.0; *t1 = -1.0;
    while (t < 30.0 && (*t0 < 0.0 || *t1 < 0.0)) {
        world_step(csStep);
        t += csStep;
        if (*t0 < 0.0 && csCars[0].speed >= 100.0 / 3.6) *t0 = t;
        if (*t1 < 0.0 && csCars[1].speed >= 100.0 / 3.6) *t1 = t;
    }
}

// A tyre's pose for collisions comes from its own car's setup, whichever car
// is current (the collision pass runs with csC on the last car stepped).
static void tyre_pose_own_car(void) {
    csC = &csCars[1];
    csRideOffset = 0.10f; csSpringF = 15000.0f; csMass = 2200.0f;
    cs_apply_params();
    csC = &csCars[0];
    restore_defaults();
    cs_car_reset(300.0f, -400.0f, 0.0f, 1.0f);
    float a[6], b[6];
    csC = &csCars[0];
    cs_tyre_pose(&csCars[0], 0, a);
    csC = &csCars[1];
    cs_tyre_pose(&csCars[0], 0, b);
    check("tyre pose: car 0's tyre height with csC on car 1 minus on car 0", fabs(b[1] - a[1]), 0.0, 1e-6, "m");
    restore_defaults();
    csC = &csCars[0];
}

static void two_setups(void) {
    csActive = 0;
    csC = &csCars[0];
    restore_defaults();
    double solo0 = launch_time();
    heavy_setup();
    double solo1 = launch_time();
    restore_defaults();
    csC = &csCars[1];
    heavy_setup();
    csC = &csCars[0];
    double t0, t1;
    race_pair(&t0, &t1);
    check("two setups: car 0 0-100 minus its solo time", fabs(t0 - solo0), 0.0, 0.001, "s");
    check("two setups: car 1 0-100 minus its solo time", fabs(t1 - solo1), 0.0, 0.001, "s");
    csC = &csCars[1];
    restore_defaults();
    csC = &csCars[0];
    restore_defaults();
    park_far(0);
    park_far(1);
}

// Horizontal momentum of both cars, with the masses the test gave them.
static double momentum_z(const double *mass) {
    return mass[0] * csCars[0].vel[2] + mass[1] * csCars[1].vel[2];
}

static void unequal_mass_momentum(void) {
    double mass[2] = { 1250.0, 2500.0 };
    csActive = 0;
    for (int i = 0; i < 2; ++i) {
        csC = &csCars[i];
        csMass = (float)mass[i];
        cs_apply_params();
    }
    launch_car(0, 300.0f, -600.0f, 0.0f, 1.0f, 10.0f);
    launch_car(1, 300.0f, -588.0f, 0.0f, -1.0f, 10.0f);
    double p0 = mass[0] * 10.0;
    double before = momentum_z(mass), after = before;
    int touching = 0, done = 0;
    for (int k = 0; k < STEPS(2) && !done; ++k) {
        double p = momentum_z(mass);
        world_step(csStep);
        int hit = csCars[0].impact > 0.0f || csCars[1].impact > 0.0f;
        if (hit && !touching) { before = p; touching = 1; }
        if (touching) {
            if (hit) after = momentum_z(mass);
            else done = 1;
        }
    }
    check("unequal masses: contact happened", touching, 1, 1, "");
    check("unequal masses: momentum change / |p0|", fabs(after - before) / p0, 0.0, 0.02, "");
    for (int i = 0; i < 2; ++i) { csC = &csCars[i]; restore_defaults(); }
    csC = &csCars[0];
    park_far(0);
    park_far(1);
}

// ---- Step rate (STEP RATE on the PHYSICS tab) ------------------------------------------

// Head-on into the wall and two cars closing fast: at 120 Hz a car moves
// twice as far per step, so nothing may pass through.
static void tunnelling(void) {
    csActive = 0;
    park_far(1);
    launch_car(0, -110.0f, 40.0f, 0.0f, 1.0f, (float)(200.0 / 3.6));
    double front = -1e9, peak = 0.0;
    int ok = world_run(3.0, &front, &peak);
    check("200 km/h into the wall: finite", ok, 1, 1, "");
    check("200 km/h into the wall: deepest bumper past the face", front - 61.5, -1.0, 0.15, "m");
    // Over 2 m of starting distance: where in a step they meet varies.
    int crossed = 0, stuck = 0;
    ok = 1;
    for (int j = 0; j < 40; ++j) {
        launch_car(0, 300.0f, -650.0f - 0.05f * j, 0.0f, 1.0f, (float)(150.0 / 3.6));
        launch_car(1, 300.0f, -610.0f, 0.0f, -1.0f, (float)(150.0 / 3.6));
        peak = 0.0;
        ok &= world_run(1.5, 0, &peak);
        if (csCars[0].pos[2] > csCars[1].pos[2]) ++crossed;
        double d = 0.0;
        for (int k = 0; k < 3; ++k) d += (csCars[0].pos[k] - csCars[1].pos[k]) * (csCars[0].pos[k] - csCars[1].pos[k]);
        if (sqrt(d) < 1.0) ++stuck;
    }
    check("cars closing at 300 km/h: finite", ok, 1, 1, "");
    check("cars closing at 300 km/h: passed through, of 40", crossed, 0, 0, "");
    check("cars closing at 300 km/h: stuck in each other, of 40", stuck, 0, 0, "");
    // Faster than the default car's top speed (more torque, a longer final
    // drive): head-on at 250 and 300 km/h from 20 start positions spread over
    // more than one step's travel, so some steps land a point past the wall's
    // mid-plane.
    int through = 0, finite = 1;
    for (int k = 0; k < 40; ++k) {
        double kmh = k < 20 ? 250.0 : 300.0;
        launch_car(0, -110.0f, 52.0f - 0.035f * (float)(k % 20), 0.0f, 1.0f, (float)(kmh / 3.6));
        front = -1e9; peak = 0.0;
        if (!world_run(1.0, &front, &peak)) finite = 0;
        if (csCars[0].pos[2] > 61.5f) ++through;
    }
    check("250/300 km/h into the wall, 40 starts: finite", finite, 1, 1, "");
    check("250/300 km/h into the wall, 40 starts: went through", through, 0, 0, "");
    park_far(0);
    park_far(1);
    csC = &csCars[0];
}

// The kicker jump at 60 km/h; with sw, the rate drops to 120 Hz at the top
// of the arc and returns to 240 Hz one second later. Returns the airtime.
static double jump_airtime(int sw, int *ok) {
    cs_set_step_rate(240);
    cs_car_reset(0.0f, 70.0f, 0.0f, 1.0f);
    double t = 0.0, air = 0.0, switchedAt = -1.0;
    *ok = 1;
    while (t < 9.0) {
        float th = csSpeed < 60.0 / 3.6 && csPos[2] < 100.0f ? 1.0f : 0.0f;
        inputs(th, csPos[2] > 140.0f ? 1.0f : 0.0f, 0.0f, 0);
        int airborne = !csContact[0] && !csContact[1] && !csContact[2] && !csContact[3];
        if (sw && switchedAt < 0.0 && airborne && csPos[2] > 80.0f && csVel[1] < 0.0f) {
            cs_set_step_rate(120);
            switchedAt = t;
        }
        if (sw && switchedAt >= 0.0 && csStepHz == 120 && t - switchedAt >= 1.0) cs_set_step_rate(240);
        float dt = csStep;
        step(dt);
        t += dt;
        if (!finite_state()) { *ok = 0; break; }
        if (!csContact[0] && !csContact[1] && !csContact[2] && !csContact[3]) air += dt;
    }
    if (sw && switchedAt < 0.0) *ok = 0;    // never switched: the test is broken
    if (csRot[4] < 0.95f) *ok = 0;
    cs_set_step_rate(240);
    return air;
}

static void step_rate_switch_midair(void) {
    int ok0, ok1;
    double air0 = jump_airtime(0, &ok0);
    double air1 = jump_airtime(1, &ok1);
    check("rate switch: finite, switched and upright", ok0 && ok1, 1, 1, "");
    check("rate switch: airtime minus the unswitched one", fabs(air1 - air0), 0.0, 0.03, "s");
}

// ---- Car detail level (GRAPHICS tab, cs_detail.tch) -------------------------------------

static void level_checks(void) {
    check("level: cap HIGH, 200 px of 160", cs_car_level(2, -1, 200.0f, 160.0f), 2, 2, "");
    check("level: cap HIGH, 100 px of 160", cs_car_level(2, -1, 100.0f, 160.0f), 1, 1, "");
    check("level: cap HIGH, 50 px of 160", cs_car_level(2, -1, 50.0f, 160.0f), 0, 0, "");
    check("level: cap MEDIUM, 500 px", cs_car_level(1, -1, 500.0f, 160.0f), 1, 1, "");
    check("level: cap LOW, 500 px", cs_car_level(0, -1, 500.0f, 160.0f), 0, 0, "");
    check("level: HIGH stays at 150 px (drops below 144)", cs_car_level(2, 2, 150.0f, 160.0f), 2, 2, "");
    check("level: HIGH drops at 140 px", cs_car_level(2, 2, 140.0f, 160.0f), 1, 1, "");
    check("level: MEDIUM stays at 170 px (rises at 176)", cs_car_level(2, 1, 170.0f, 160.0f), 1, 1, "");
    check("level: MEDIUM rises at 180 px", cs_car_level(2, 1, 180.0f, 160.0f), 2, 2, "");
    check("level: HIGH falls straight to LOW at 40 px", cs_car_level(2, 2, 40.0f, 160.0f), 0, 0, "");
    check("level: previous above a lowered cap is clamped", cs_car_level(1, 2, 500.0f, 160.0f), 1, 1, "");
    // A car at or behind the camera plane: no division by zero, full detail.
    check("level: pixels at distance 0 (>= 1e8)", cs_car_pixels(0.0f) >= 1e8f, 1, 1, "");
    check("level: pixels behind the camera (>= 1e8)", cs_car_pixels(-3.0f) >= 1e8f, 1, 1, "");
    check("level: car behind the camera gets its cap", cs_car_level(2, -1, cs_car_pixels(-3.0f), 160.0f), 2, 2, "");
    check("level: pixels at 20 m", cs_car_pixels(20.0f), 94.0, 96.0, "px");
}

// ---- Esc menu rows (cs_menu_rows.tch) --------------------------------------------------

static int find_row(int tab, const char *label) {
    for (int r = 0; r < cs_tab_rows(tab); ++r)
        if (strcmp(cs_row_label(tab, r), label) == 0) return r;
    printf("no row %s on tab %d\n", label, tab);
    ++failures;
    return 0;
}

static void menu_checks(void) {
    cs_menu_defaults_all();
    int v = CS_TAB_VEHICLES;
    // A value set for car 1 lands on car 1 only.
    int massRow = find_row(v, "MASS KG");
    cs_row_set(v, massRow, 1, 0, 2000.0f);
    check("menu: car 1 mass set", csCars[1].mass, 2000.0, 2000.0, "kg");
    check("menu: car 0 mass unchanged", csCars[0].mass, 1250.0, 1250.0, "kg");
    check("menu: car 1 mass reads back", cs_row_get(v, massRow, 1, 0), 2000.0, 2000.0, "kg");
    // DEFAULTS on VEHICLES resets the selected car only, paint included.
    int springRow = find_row(v, "SPRING FRONT KN/M");
    int rgbRow = find_row(v, "PAINT RGB");
    cs_row_set(v, springRow, 0, 0, 50.0f);
    cs_row_set(v, springRow, 1, 0, 60.0f);
    cs_row_set(v, rgbRow, 1, 1, 255.0f);
    cs_tab_defaults(v, 1);
    check("menu: defaults reset car 1's spring", csCars[1].springF, CS_SPRING_F, CS_SPRING_F, "N/m");
    check("menu: defaults reset car 1's mass", csCars[1].mass, 1250.0, 1250.0, "kg");
    check("menu: defaults reset car 1's paint", csCars[1].paint == 0xc05a1eu, 1, 1, "");
    check("menu: car 0 keeps its spring", csCars[0].springF, 50000.0, 50000.0, "N/m");
    // Paint channels: clamped to 0-255, stored as 0xBBGGRR.
    cs_row_set(v, rgbRow, 0, 0, 300.0f);
    check("menu: red 300 clamps to 255", (double)(csCars[0].paint & 255u), 255.0, 255.0, "");
    cs_row_set(v, rgbRow, 0, 0, -5.0f);
    check("menu: red -5 clamps to 0", (double)(csCars[0].paint & 255u), 0.0, 0.0, "");
    cs_row_set(v, rgbRow, 0, 2, 18.0f);
    check("menu: blue lands in bits 16-23", (double)((csCars[0].paint >> 16) & 255u), 18.0, 18.0, "");
    check("menu: blue reads back", cs_row_get(v, rgbRow, 0, 2), 18.0, 18.0, "");
    int swatchRow = find_row(v, "PAINT");
    cs_row_set(v, swatchRow, 0, 3, 1.0f);
    check("menu: swatch 3 paints car 0", csCars[0].paint == cs_swatch(3), 1, 1, "");
    check("menu: swatch row reads the swatch", cs_row_get(v, swatchRow, 0, 0), 3.0, 3.0, "");
    // Drivetrain and switches are per car.
    int driveRow = find_row(v, "DRIVETRAIN");
    cs_row_set(v, driveRow, 1, 0, 2.0f);
    check("menu: car 1 AWD", csCars[1].drive, CS_DRIVE_AWD, CS_DRIVE_AWD, "");
    check("menu: car 0 still RWD", csCars[0].drive, CS_DRIVE_RWD, CS_DRIVE_RWD, "");
    // PHYSICS: the step rate and the wheel contact.
    int p = CS_TAB_PHYSICS;
    cs_row_set(p, find_row(p, "STEP RATE"), 0, 0, 1.0f);
    check("menu: step rate 120 Hz", csStepHz, 120, 120, "Hz");
    cs_row_set(p, find_row(p, "WHEEL CONTACT"), 0, 0, 0.0f);
    check("menu: wheel contact RAY", csWheelShape, 0, 0, "");
    // GRAPHICS: values snap to their steps.
    int g = CS_TAB_GRAPHICS;
    cs_row_set(g, find_row(g, "MAP DETAIL PX"), 0, 0, 50.0f);
    check("menu: map detail 50 snaps to 48", csGfxMapPixels, 48.0, 48.0, "px");
    cs_row_set(g, find_row(g, "YOUR CAR"), 0, 0, 2.0f);
    check("menu: your car HIGH", csGfxCapPlayer, CS_LEVEL_HIGH, CS_LEVEL_HIGH, "");
    cs_row_set(g, find_row(g, "SHADOWS"), 0, 0, 0.0f);
    check("menu: shadows off", csGfxShadows, 0, 0, "");
    // Each tab's DEFAULTS restores the defaults of that tab.
    cs_tab_defaults(p, 0);
    check("menu: physics defaults 240 Hz", csStepHz, 240, 240, "Hz");
    check("menu: physics defaults SHAPE", csWheelShape, 1, 1, "");
    cs_tab_defaults(g, 0);
    check("menu: graphics defaults map 48", csGfxMapPixels, 48.0, 48.0, "px");
    check("menu: graphics defaults your car MEDIUM", csGfxCapPlayer, CS_LEVEL_MEDIUM, CS_LEVEL_MEDIUM, "");
    check("menu: graphics defaults shadows on", csGfxShadows, 1, 1, "");
    check("menu: car 1 still AWD after other tabs' defaults", csCars[1].drive, CS_DRIVE_AWD, CS_DRIVE_AWD, "");
    cs_menu_defaults_all();
    check("menu: all defaults: car 1 RWD", csCars[1].drive, CS_DRIVE_RWD, CS_DRIVE_RWD, "");
    check("menu: all defaults: car 0 red", csCars[0].paint == 0x121accu, 1, 1, "");
    // AUDIO: three volumes in percent, steps of 5.
    int a = CS_TAB_AUDIO;
    check("menu: audio rows", cs_tab_rows(a), 3, 3, "");
    check("menu: five settings tabs", CS_TABS, 5, 5, "");
    check("menu: maps have no settings rows", cs_tab_rows(CS_TAB_MAPS), 0, 0, "");
    int master = find_row(a, "MASTER %");
    cs_row_set(a, master, 0, 0, 57.0f);
    check("menu: master 57 snaps to 55", csVolMaster, 0.55 - 1e-6, 0.55 + 1e-6, "");
    check("menu: master reads back 55", cs_row_get(a, master, 0, 0), 55.0, 55.0, "%");
    cs_row_set(a, find_row(a, "ENGINE %"), 0, 0, 140.0f);
    check("menu: engine 140 clamps to 100", csVolEngine, 1.0, 1.0, "");
    cs_row_set(a, find_row(a, "EFFECTS %"), 0, 0, -10.0f);
    check("menu: effects -10 clamps to 0", csVolEffects, 0.0, 0.0, "");
    cs_tab_defaults(a, 0);
    check("menu: audio defaults master 80", csVolMaster, 0.8 - 1e-6, 0.8 + 1e-6, "");
    check("menu: audio defaults engine 100", csVolEngine, 1.0, 1.0, "");
    check("menu: audio defaults effects 100", csVolEffects, 1.0, 1.0, "");
    // CONTROLS: bindings and the stick's sensitivity.
    int c = CS_TAB_CONTROLS;
    int sens = find_row(c, "STICK SENSITIVITY %");
    check("menu: controls rows", cs_tab_rows(c), CS_ACTIONS+1, CS_ACTIONS+1, "");
    check("menu: controls' last row ends above the buttons", cs_row_y(c, sens) + CS_ROW_H - 1, 0, 441, "px");
    check("menu: vehicles' last row too", cs_row_y(v, cs_tab_rows(v) - 1) + CS_ROW_H - 1, 0, 441, "px");
    check("menu: row 0 is a binding", cs_row_kind(c, 0), CS_ROW_BIND, CS_ROW_BIND, "");
    check("menu: row 17 too", cs_row_kind(c, 17), CS_ROW_BIND, CS_ROW_BIND, "");
    check("menu: the sensitivity is a number", cs_row_kind(c, sens), CS_ROW_NUMBER, CS_ROW_NUMBER, "");
    check("menu: controls start at the defaults", csBind[CS_ACT_THROTTLE], 0x1a, 0x1a, "");
    check("menu: sensitivity starts at 100", csStickSens, 100, 100, "%");
    cs_row_set(c, sens, 0, 0, 10.0f);
    check("menu: sensitivity 10 clamps to 25", csStickSens, 25, 25, "%");
    cs_row_set(c, sens, 0, 0, 999.0f);
    check("menu: sensitivity 999 clamps to 400", csStickSens, 400, 400, "%");
    cs_row_set(c, sens, 0, 0, 63.0f);
    check("menu: sensitivity 63 snaps to 65", csStickSens, 65, 65, "%");
    check("menu: sensitivity reads back", cs_row_get(c, sens, 0, 0), 65, 65, "%");
    cs_row_set(c, CS_ACT_THROTTLE, 0, 0, 9.0f);
    check("menu: throttle row binds F", csBind[CS_ACT_THROTTLE], 9, 9, "");
    check("menu: throttle row reads back", cs_row_get(c, CS_ACT_THROTTLE, 0, 0), 9, 9, "");
    csGfxShadows = 0; csVolEngine = 0.5f; csCars[1].drive = CS_DRIVE_AWD;
    cs_tab_defaults(c, 0);
    check("menu: controls defaults throttle W", csBind[CS_ACT_THROTTLE], 0x1a, 0x1a, "");
    check("menu: controls defaults sensitivity 100", csStickSens, 100, 100, "%");
    check("menu: controls defaults leave the other tabs", csGfxShadows == 0 && csVolEngine == 0.5f && csCars[1].drive == CS_DRIVE_AWD, 1, 1, "");
    csBind[CS_ACT_THROTTLE] = 9;
    cs_tab_defaults(CS_TAB_GRAPHICS, 0);
    check("menu: graphics defaults leave the bindings", csBind[CS_ACT_THROTTLE], 9, 9, "");
    cs_menu_defaults_all();
    check("menu: all defaults: throttle W", csBind[CS_ACT_THROTTLE], 0x1a, 0x1a, "");
}

static unsigned int rng = 12345u;


static double rnd(double a, double b) {
    rng = rng * 1664525u + 1013904223u;
    return a + (b - a) * ((rng >> 8) / 16777216.0);
}

// Exact signed distance from point q to the tyre (negative inside).
static double tyre_point_gap(const float *tyre, const double *q) {
    const float *a = &tyre[3];
    double rel[3] = { q[0] - tyre[0], q[1] - tyre[1], q[2] - tyre[2] };
    double y = rel[0] * a[0] + rel[1] * a[1] + rel[2] * a[2];
    double rx = rel[0] - y * a[0], ry = rel[1] - y * a[1], rz = rel[2] - y * a[2];
    double dr = sqrt(rx * rx + ry * ry + rz * rz) - CS_TYRE_CORE_R, dy = fabs(y) - CS_TYRE_CORE_HW, dist;
    if (dr <= 0 && dy <= 0) dist = dr > dy ? dr : dy;
    else dist = sqrt((dr > 0 ? dr * dr : 0) + (dy > 0 ? dy * dy : 0));
    return dist - CS_TYRE_SHOULDER;
}

// Gap between the tyre moved by lam along d and the polygon in poly (a fan
// of triangles), sampled at N steps per triangle side.
static double poly_gap(const float *tyre, const float *d, double lam, const float *poly, int count, int N) {
    float moved[6] = { tyre[0] + (float)lam * d[0], tyre[1] + (float)lam * d[1], tyre[2] + (float)lam * d[2],
                       tyre[3], tyre[4], tyre[5] };
    double best = 1e30;
    for (int f = 1; f + 1 < count; ++f) {
        const float *t0 = poly, *t1 = &poly[f * 3], *t2 = &poly[f * 3 + 3];
        for (int i = 0; i <= N; ++i)
            for (int j = 0; j <= N - i; ++j) {
                double u = (double)i / N, v = (double)j / N, w = 1.0 - u - v, q[3];
                for (int k = 0; k < 3; ++k) q[k] = w * t0[k] + u * t1[k] + v * t2[k];
                double g = tyre_point_gap(moved, q);
                if (g < best) best = g;
            }
    }
    return best;
}

// The GJK cast of a tyre against terrain-like triangles, against the
// sampled exact distance: where it reports contact the tyre must touch (no
// gap, at most a hair of overlap) and must not have touched 4 mm earlier;
// where it reports none, nothing along the path may overlap. A third of the
// triangles are 60:1 slivers like the speed bumps' cells, clipped to the
// tyre's neighbourhood first exactly as cs_tyre_terrain does.
static void gjk_cast_checks(void) {
    int hits = 0, misses = 0, overlapping = 0, late = 0, early = 0, wrongMiss = 0;
    double worstOverlap = 0.0, worstGap = 0.0;
    float d[3] = { 0.0f, -1.0f, 0.0f };
    for (int it = 0; it < 240; ++it) {
        float tyre[6], tri[9], clipA[24], poly[24];
        double yaw = rnd(-0.6, 0.6), roll = rnd(-0.15, 0.15);
        tyre[0] = 0.0f; tyre[1] = 0.6f; tyre[2] = 0.0f;
        tyre[3] = (float)(cos(yaw) * cos(roll)); tyre[4] = (float)sin(roll); tyre[5] = (float)(-sin(yaw) * cos(roll));
        double cx = rnd(-0.4, 0.4), cz = rnd(-0.4, 0.4);
        if (it % 3 == 0) {
            // Sliver: 12 m by 0.2 m, at a random heading.
            double h = rnd(0.0, 6.2832), ux = cos(h), uz = sin(h), len = 6.0, wid = 0.2;
            double c0 = rnd(-0.1, 0.1);
            tri[0] = (float)(cx - ux * len); tri[2] = (float)(cz - uz * len);
            tri[3] = (float)(cx + ux * len); tri[5] = (float)(cz + uz * len);
            tri[6] = (float)(cx + ux * len * c0 - uz * wid); tri[8] = (float)(cz + uz * len * c0 + ux * wid);
        } else {
            double size = rnd(0.1, 1.5);
            for (int v = 0; v < 3; ++v) { tri[v * 3] = (float)(cx + rnd(-size, size)); tri[v * 3 + 2] = (float)(cz + rnd(-size, size)); }
        }
        for (int v = 0; v < 3; ++v) tri[v * 3 + 1] = (float)rnd(0.0, 0.25);
        // Clip to the swept tyre's box, as cs_tyre_terrain does.
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k) {
            float e[3] = { 0, 0, 0 };
            e[k] = 1.0f;
            float ext = cs_tyre_extent(&tyre[3], e);
            lo[k] = cs_minf(tyre[k], tyre[k] + d[k] * 1.0f) - ext;
            hi[k] = cs_maxf(tyre[k], tyre[k] + d[k] * 1.0f) + ext;
        }
        int count = cs_clip(tri, 3, clipA, 0, lo[0], 1.0f);
        count = cs_clip(clipA, count, poly, 0, hi[0], -1.0f);
        count = cs_clip(poly, count, clipA, 2, lo[2], 1.0f);
        count = cs_clip(clipA, count, poly, 2, hi[2], -1.0f);
        if (count < 3) continue;
        csShapeKind = CS_SHAPE_POLY;
        csShapeCount = count;
        for (int k = 0; k < count * 3; ++k) csShape[k] = poly[k];
        float lam = cs_gjk_cast(tyre, d, 1.0f);
        if (lam >= 0.0f) {
            ++hits;
            double g = poly_gap(tyre, d, lam, poly, count, 160);
            if (-g > worstOverlap) worstOverlap = -g;
            if (g > worstGap) worstGap = g;
            if (g < -0.0015) ++overlapping;
            if (g > 0.0015) ++early;
            if (lam > 0.004f && poly_gap(tyre, d, lam - 0.004, poly, count, 160) <= 0.0) ++late;
        } else {
            ++misses;
            for (double l = 0.0; l <= 1.0; l += 0.004)
                if (poly_gap(tyre, d, l, poly, count, 40) < -0.002) { ++wrongMiss; break; }
        }
    }
    printf("    (GJK cast: %d contacts, %d no contact; worst overlap %.5f m, worst gap %.5f m)\n",
           hits, misses, worstOverlap, worstGap);
    check("tyre cast: contacts with the tyre overlapping > 1.5 mm", overlapping, 0, 0, "");
    check("tyre cast: contacts reported > 1.5 mm early", early, 0, 0, "");
    check("tyre cast: contacts already touching 4 mm earlier", late, 0, 0, "");
    check("tyre cast: missed contacts", wrongMiss, 0, 0, "");
}

// The tyre-box overlap test (walls, car bodies) against sampling: clear
// overlaps must be found, clear separations must not.
static void tyre_box_checks(void) {
    int wrong = 0, tested = 0;
    for (int it = 0; it < 300; ++it) {
        float tyre[6], centre[3], rot[9], half[3], n[3], p[3];
        double yaw = rnd(-3.2, 3.2), roll = rnd(-0.3, 0.3);
        tyre[0] = 0.0f; tyre[1] = 0.31f; tyre[2] = 0.0f;
        tyre[3] = (float)(cos(yaw) * cos(roll)); tyre[4] = (float)sin(roll); tyre[5] = (float)(-sin(yaw) * cos(roll));
        double by = rnd(-3.2, 3.2), c = cos(by), s = sin(by);
        rot[0] = (float)c; rot[1] = 0; rot[2] = (float)s; rot[3] = 0; rot[4] = 1; rot[5] = 0;
        rot[6] = (float)-s; rot[7] = 0; rot[8] = (float)c;
        half[0] = (float)rnd(0.1, 1.5); half[1] = (float)rnd(0.2, 0.7); half[2] = (float)rnd(0.1, 3.0);
        double dist = rnd(0.0, 1.0 + half[0] + half[2]), dir = rnd(0, 6.2832);
        centre[0] = (float)(cos(dir) * dist); centre[1] = half[1] + (float)rnd(-0.3, 0.3); centre[2] = (float)(sin(dir) * dist);
        float depth = cs_tyre_box(tyre, centre, rot, half, n, p);
        // Reference: the box's surface sampled against the exact tyre distance,
        // plus the tyre's centre inside the box.
        double best = 1e30;
        for (int f = 0; f < 6; ++f) {
            int ax = f >> 1;
            double sgn = (f & 1) ? 1.0 : -1.0;
            for (int i = 0; i <= 50; ++i)
                for (int j = 0; j <= 50; ++j) {
                    double l[3];
                    int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
                    l[ax] = sgn * half[ax];
                    l[a1] = half[a1] * (2.0 * i / 50 - 1.0);
                    l[a2] = half[a2] * (2.0 * j / 50 - 1.0);
                    double q[3];
                    for (int k = 0; k < 3; ++k) q[k] = centre[k] + rot[k * 3] * l[0] + rot[k * 3 + 1] * l[1] + rot[k * 3 + 2] * l[2];
                    double g = tyre_point_gap(tyre, q);
                    if (g < best) best = g;
                }
        }
        double rel[3] = { tyre[0] - centre[0], tyre[1] - centre[1], tyre[2] - centre[2] };
        int centreInside = 1;
        for (int k = 0; k < 3; ++k)
            if (fabs(rot[k] * rel[0] + rot[3 + k] * rel[1] + rot[6 + k] * rel[2]) > half[k]) centreInside = 0;
        int overlap = centreInside || best < -0.003, apart = !centreInside && best > 0.003;
        if (!overlap && !apart) continue;
        ++tested;
        if ((overlap && depth <= 0.0f) || (apart && depth > 0.0f)) ++wrong;
        if (depth > 0.0f && fabs(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] - 1.0) > 1e-4) ++wrong;
    }
    printf("    (tyre-box overlap: %d clear cases)\n", tested);
    check("tyre-box: wrong overlap answers", wrong, 0, 0, "");
}

// Front wheel over the curb platform's 0.15 m edge (z = 52) at kmh, held
// at speed until just before it. Returns the peak front compression rate;
// writes the peak deceleration and the centre height on the platform.
static double curb_run(double kmh, double *decel, double *height, int *finite) {
    cs_car_reset(-25.0f, 30.0f, 0.0f, 1.0f);
    double peakRate = 0, prev = -1, prevSpeed = -1;
    *decel = 0;
    *finite = 1;
    for (int i = 0; i < STEPS(12) && csPos[2] < 60.0f; ++i) {
        float zf = csPos[2] + CS_CG_FRONT;
        inputs(zf < 50.0f ? (csSpeed < kmh / 3.6 ? 1.0f : 0.0f) : 0.0f, 0, 0, 0);
        step(csStep);
        if (!finite_state()) { *finite = 0; break; }
        if (zf > 50.5f && zf < 53.5f) {
            if (prev >= 0) { double r = (csComp[0] - prev) / csStep; if (r > peakRate) peakRate = r; }
            if (prevSpeed >= 0) { double dec = (prevSpeed - csSpeed) / csStep; if (dec > *decel) *decel = dec; }
        }
        prev = csComp[0];
        prevSpeed = csSpeed;
    }
    *height = csPos[1];
    return peakRate;
}

static double median5(double *v) {
    for (int i = 1; i < 5; ++i)
        for (int j = i; j > 0 && v[j] < v[j - 1]; --j) { double t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
    return v[2];
}

// curb_run's median over five speeds around kmh: at some single speeds the
// ray's body box clips the curb's edge, which is another event.
static double curb_runs(double kmh, double *decel, double *height, int *finite) {
    double r[5], d[5], h[5];
    *finite = 1;
    for (int i = 0; i < 5; ++i) {
        int ok;
        r[i] = curb_run(kmh + (i - 2) * 1.5, &d[i], &h[i], &ok);
        *finite &= ok;
    }
    *decel = median5(d);
    *height = median5(h);
    return median5(r);
}

// The front-right wheel steered into the long wall (face x = -100.5) while
// creeping along it: the deepest tyre point past the face.
static double wall_run(void) {
    csActive = 0;
    csC = &csCars[1];
    cs_car_reset(500.0f, 500.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[0];
    cs_car_reset(-100.5f - 0.97f, -20.0f, 0.0f, 1.0f);
    double worst = -1.0;
    for (int i = 0; i < STEPS(4); ++i) {
        inputs(csSpeed < 2.0f ? 1.0f : 0.0f, 0, i > 120 ? 1.0f : 0.0f, 0);
        world_step(csStep);
        csC = &csCars[0];
        for (int w = 0; w < 4; ++w) {
            float tyre[6], dir[3] = { 1.0f, 0.0f, 0.0f }, q[3];
            cs_tyre_pose(csC, w, tyre);
            cs_tyre_support(tyre, dir, q);
            if (q[0] + 100.5f > worst) worst = q[0] + 100.5f;
        }
    }
    return worst;
}

static void tyre_shape_behaviour(void) {
    double rate[2][2], decel[2][2], height[2][2], wall[2];
    int finite[2][2];
    double speeds[2] = { 20.0, 40.0 };
    for (int mode = 0; mode < 2; ++mode) {
        csWheelShape = mode;
        for (int k = 0; k < 2; ++k) rate[mode][k] = curb_runs(speeds[k], &decel[mode][k], &height[mode][k], &finite[mode][k]);
        wall[mode] = wall_run();
    }
    csWheelShape = 1;
    char label[80];
    for (int k = 0; k < 2; ++k) {
        printf("    (curb %2.0f km/h, ray: compression rate %.2f m/s, deceleration %.1f m/s2)\n",
               speeds[k], rate[0][k], decel[0][k]);
        snprintf(label, sizeof label, "curb %2.0f km/h: finite", speeds[k]);
        check(label, finite[1][k], 1, 1, "");
        // A round tyre meets the edge on its curve and climbs it: the wheel
        // rises at about v tan(contact angle), not in one step.
        snprintf(label, sizeof label, "curb %2.0f km/h: compression rate / ray's", speeds[k]);
        check(label, rate[1][k] / rate[0][k], 0.0, 0.6, "");
        snprintf(label, sizeof label, "curb %2.0f km/h: peak deceleration", speeds[k]);
        check(label, decel[1][k] / CS_G, 0.5, 8.0, "g");
        snprintf(label, sizeof label, "curb %2.0f km/h: centre height on the platform", speeds[k]);
        check(label, height[1][k], 0.60, 0.70, "m");
    }
    // The scenario does push a wheel into the wall (the ray lets it in).
    check("steered wheel into a wall: ray, tyre past the face", wall[0], 0.05, 1.0, "m");
    check("steered wheel into a wall: shape, tyre past the face", wall[1], -1.0, 0.02, "m");
}

static void vehicle_checks(void) {
    at_rest();
    launch(CS_DRIVE_RWD, "RWD", 7.0, 10.5);
    launch(CS_DRIVE_FWD, "FWD", 7.0, 11.5);
    launch(CS_DRIVE_AWD, "AWD", 6.5, 10.0);
    braking();
    skidpad();
    handbrake_turn();
    jump();
    rollover();
    slope_hold();
    bumps();
    moguls();
    setup_parameters();
    crashes();
    tunnelling();
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    printf("terrain: %d patches, %d vertices, %d drawable triangles, top %.2f m\n",
           csPatchCount, csTVUsed, csTTUsed, csTerrainTop);
    check("terrain: features or triangles dropped", csTerrainDropped, 0, 0, "");
    // The vehicle suite at both step rates, with both wheel contact models.
    const char *names[4] = { "ray 240   ", "shape 240 ", "ray 120   ", "shape 120 " };
    for (int k = 0; k < 4; ++k) {
        cs_set_step_rate(k < 2 ? 240 : 120);
        csWheelShape = k & 1;
        modeName = names[k];
        vehicle_checks();
    }
    cs_set_step_rate(240);
    modeName = "";
    step_rate_switch_midair();
    level_checks();
    menu_checks();
    tyre_pose_own_car();
    two_setups();
    unequal_mass_momentum();
    gjk_cast_checks();
    tyre_box_checks();
    tyre_shape_behaviour();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
