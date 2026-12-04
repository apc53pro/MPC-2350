// Host checks of DRIVE LAB's sound rules (cs_audio_rules.tch): bank parsing,
// rpm-point choice, crossfade power, position, Doppler, the engine voice
// slots, and the per-car sound state driven by the real physics.
//
//   gcc -O2 -std=c99 -I.. tests/audio_test.c -o audio_test -lm && ./audio_test
//
// (run from programs/car_sim). Prints one line per check; exits 1 on failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_audio_rules.tch"

static int failures;

static void check(const char *what, double value, double lo, double hi) {
    int ok = value >= lo && value <= hi;
    printf("%-58s %12.5f [%g .. %g] %s\n", what, value, lo, hi, ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

// ---- A synthetic bank -------------------------------------------------------------------

static unsigned bankWords[4096];
static unsigned char *bankBytes = (unsigned char *)bankWords;
static unsigned bankSize;
static const float bankRpm[8] = { 900.0f, 2000.0f, 3000.0f, 4000.0f, 5000.0f, 6000.0f, 7000.0f, 7500.0f };

static void put32(unsigned at, unsigned v) { memcpy(bankBytes + at, &v, 4); }
static void putf(unsigned at, float v) { memcpy(bankBytes + at, &v, 4); }

// Engine points on and off (8 each) and effects 1..9, 100 frames each.
static void build_bank(void) {
    memset(bankWords, 0, sizeof bankWords);
    unsigned count = 25, table = 32, pcm = table + 32 * count;
    memcpy(bankBytes, "CSND", 4);
    put32(4, 1); put32(8, 20000); put32(12, count); put32(16, table); put32(20, pcm);
    unsigned first = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned at = table + 32 * i, kind, id;
        float rpm = 0.0f;
        if (i < 16) { kind = i < 8 ? 0 : 1; id = 0x100 + i; rpm = bankRpm[i & 7]; }
        else { id = i - 15; kind = id <= 4 || id == 9 ? 2 : 3; }
        put32(at, id); put32(at + 4, kind); putf(at + 8, rpm);
        put32(at + 12, first); put32(at + 16, 100); put32(at + 20, 0);
        put32(at + 24, kind == 3 ? 0 : 100);
        first += 100;
    }
    bankSize = pcm + first * 2;
}

static int parse(void) {
    struct CsBank b;
    return cs_bank_parse(bankBytes, bankSize, &b);
}

static void bank_tests(void) {
    struct CsBank b;
    build_bank();
    check("bank_parse_good: accepted", cs_bank_parse(bankBytes, bankSize, &b), 1, 1);
    check("bank_parse_good: engine points", b.engine_points, 8, 8);
    check("bank_parse_good: effect 3 is entry 18", b.effect[3], 18, 18);
    unsigned first, frames, ls, le;
    cs_sound_entry(&b, b.effect[6], &first, &frames, &ls, &le);
    check("bank_parse_good: impact one-shot entry", first == 2100 && frames == 100 && le == 0, 1, 1);
    check("bank_parse_good: effect 9 (starter) is entry 24", b.effect[9], 24, 24);
    check("bank_parse_good: top rpm point", b.engine_rpm[7], 7500, 7500);

    // One change each.
    build_bank(); bankBytes[0] = 'X';
    check("bank_parse_bad: magic", parse(), 0, 0);
    build_bank(); put32(4, 2);
    check("bank_parse_bad: version", parse(), 0, 0);
    build_bank(); put32(8, 22050);
    check("bank_parse_bad: rate", parse(), 0, 0);
    build_bank(); put32(16, bankSize);
    check("bank_parse_bad: table outside the file", parse(), 0, 0);
    build_bank(); put32(20, bankSize - 10);
    check("bank_parse_bad: PCM outside the file", parse(), 0, 0);
    build_bank(); put32(12, 5000);
    check("bank_parse_bad: count beyond the file", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 3 + 16, 0);
    check("bank_parse_bad: zero frames", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 17 + 24, 101);
    check("bank_parse_bad: loop beyond the sound", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 24 + 12, 2500);
    check("bank_parse_bad: sound beyond the PCM", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 9 + 4, 2);
    check("bank_parse_bad: unequal on and off lists", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 18, 10);
    check("bank_parse_bad: missing effect id", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 24, 10);
    check("bank_parse_bad: missing id 9 (starter)", parse(), 0, 0);
    build_bank(); put32(32 + 32 * 24 + 24, 0);
    check("bank_parse_bad: starter is not a loop", parse(), 0, 0);
    build_bank(); putf(32 + 32 * 2 + 8, 950.0f);
    check("bank_parse_bad: rpm points out of order", parse(), 0, 0);
    build_bank(); putf(32 + 32 * 10 + 8, 3100.0f);
    check("bank_parse_bad: off rpm differs from on", parse(), 0, 0);
    build_bank();
    for (int i = 1; i < 8; ++i) { put32(32 + 32 * i + 4, 2); put32(32 + 32 * (8 + i) + 4, 2); }
    check("bank_parse_bad: fewer than 2 engine points", parse(), 0, 0);
    build_bank(); put32(20, 32 + 32 * 25 + 1);
    check("bank_parse_bad: odd PCM offset", parse(), 0, 0);
    build_bank();
    check("bank_parse_bad: truncated file", cs_bank_parse(bankBytes, 20, &b), 0, 0);
}

// ---- Pure rules -------------------------------------------------------------------------

static void pure_tests(void) {
    struct CsBank b;
    build_bank();
    cs_bank_parse(bankBytes, bankSize, &b);
    int lo, hi;
    float t;
    cs_engine_pick(&b, 3200.0f, &lo, &hi, &t);
    check("rules_pick: 3200 rpm low point", b.engine_rpm[lo], 3000, 3000);
    check("rules_pick: 3200 rpm high point", b.engine_rpm[hi], 4000, 4000);
    check("rules_pick: 3200 rpm t", t, 0.199, 0.201);
    cs_engine_pick(&b, 500.0f, &lo, &hi, &t);
    check("rules_pick: 500 rpm clamps to the bottom pair", lo == 0 && hi == 1 && t == 0.0f, 1, 1);
    cs_engine_pick(&b, 9000.0f, &lo, &hi, &t);
    check("rules_pick: 9000 rpm clamps to the top pair", lo == 6 && hi == 7 && t == 1.0f, 1, 1);
    cs_engine_pick(&b, 0.0f / 0.0f, &lo, &hi, &t);
    check("rules_pick: NaN rpm gives the bottom pair", lo == 0 && hi == 1 && t == 0.0f, 1, 1);

    float ts[4] = { 0.0f, 0.25f, 0.5f, 1.0f };
    for (int i = 0; i < 4; ++i) {
        float a, c;
        cs_equal_power(ts[i], &a, &c);
        char label[64];
        snprintf(label, sizeof label, "rules_equal_power: t %.2f, a^2 + b^2", ts[i]);
        check(label, a * a + c * c, 1.0 - 1e-5, 1.0 + 1e-5);
    }
    // The four engine voices of a slot pair at constant power.
    double sum = 0.0;
    for (int slot = 0; slot < 2; ++slot)
        for (int on = 0; on < 2; ++on) {
            float g = cs_engine_voice_gain(slot ? 0.3f : 0.7f, 0.6f, on);
            sum += g * g;
        }
    check("rules_equal_power: 4 engine voices, total power", sum, 1.0 - 1e-5, 1.0 + 1e-5);

    check("rules_extremes: rate of pitch 30", cs_voice_rate(30.0f), 8, 8);
    check("rules_extremes: rate of pitch -1", cs_voice_rate(-1.0f), 0, 0);
    check("rules_extremes: rate of pitch NaN", cs_voice_rate(0.0f / 0.0f), 0, 0);
    check("rules_extremes: rate of pitch 1", cs_voice_rate(1.0f), 20000.0 / 48000.0 - 1e-6, 20000.0 / 48000.0 + 1e-6);

    float cam[3] = { 0, 0, 0 }, right[3] = { 1, 0, 0 }, l, r, d;
    float pos[3] = { 0, 0, 20 }, vel[3] = { 0, 0, -200 };
    cs_spatial(cam, right, pos, vel, &l, &r, &d);
    check("rules_extremes: Doppler at 200 m/s towards", d, 1.3 - 1e-6, 1.3 + 1e-6);
    vel[2] = 200;
    cs_spatial(cam, right, pos, vel, &l, &r, &d);
    check("rules_extremes: Doppler at 200 m/s away", d, 0.7 - 1e-6, 0.7 + 1e-6);
    vel[2] = 0.0f / 0.0f;
    cs_spatial(cam, right, pos, vel, &l, &r, &d);
    check("rules_extremes: NaN velocity gives Doppler 1", d, 1, 1);

    float p8[3] = { 8, 0, 0 }, still[3] = { 0, 0, 0 };
    cs_spatial(cam, right, p8, still, &l, &r, &d);
    check("rules_spatial: 8 m right, left^2 + right^2", l * l + r * r, 0.25 - 1e-4, 0.25 + 1e-4);
    check("rules_spatial: 8 m right, right louder", r - l, 0.01, 1);
    float ahead[3] = { 0, 0, 5 };
    cs_spatial(cam, right, ahead, still, &l, &r, &d);
    check("rules_spatial: straight ahead, equal gains", fabs(l - r), 0, 1e-6);
    float approach[3] = { 0, 0, -20 };
    cs_spatial(cam, right, ahead, approach, &l, &r, &d);
    check("rules_spatial: approaching at 20 m/s, Doppler", d, 1.0615, 1.0625);
    float far[3] = { 0, 0, 5000 };
    cs_spatial(cam, right, far, still, &l, &r, &d);
    check("rules_spatial: 5 km away, gain floor 0 and finite", l >= 0.0f && r >= 0.0f && l < 0.001f, 1, 1);

    cs_spatial(cam, right, cam, approach, &l, &r, &d);
    check("rules_listener_inside: left gain", l, sqrt(0.5) - 1e-6, sqrt(0.5) + 1e-6);
    check("rules_listener_inside: right gain", r, sqrt(0.5) - 1e-6, sqrt(0.5) + 1e-6);
    check("rules_listener_inside: Doppler", d, 1, 1);
}

// ---- Engine voice slots ------------------------------------------------------------------

static void slot_tests(void) {
    struct CsBank b;
    build_bank();
    cs_bank_parse(bankBytes, bankSize, &b);
    struct CsEngineVoices v;
    cs_engine_voices_reset(&v);
    int lo, hi, starts[2], badSwaps = 0;
    float t, rpm = 3500.0f, dir = 10.0f, prev[2];
    int prevPoint[2];
    for (int sweep = 0; sweep < 20 * 100; ++sweep) {
        // Up and down across 4000 rpm (3500..4500), ten times each way.
        rpm += dir;
        if (rpm >= 4500.0f || rpm <= 3500.0f) dir = -dir;
        prev[0] = v.weight[0]; prev[1] = v.weight[1];
        prevPoint[0] = v.point[0]; prevPoint[1] = v.point[1];
        cs_engine_pick(&b, rpm, &lo, &hi, &t);
        cs_engine_assign(&v, lo, hi, t, 0.001f, starts);
        for (int k = 0; k < 2; ++k)
            if (v.point[k] != prevPoint[k] && prev[k] > 0.01f) ++badSwaps;

    }
    check("rules_pair_swap_silent: audible slot changed its point", badSwaps, 0, 0);

    // Steady 4500 rpm: the 4000 and 5000 points at 0.5 each.
    for (int i = 0; i < 100; ++i) {
        cs_engine_pick(&b, 4500.0f, &lo, &hi, &t);
        cs_engine_assign(&v, lo, hi, t, 0.001f, starts);
    }
    double w4000 = 0.0, w5000 = 0.0;
    for (int k = 0; k < 2; ++k) {
        if (v.point[k] >= 0 && b.engine_rpm[v.point[k]] == 4000.0f) w4000 = v.weight[k];
        if (v.point[k] >= 0 && b.engine_rpm[v.point[k]] == 5000.0f) w5000 = v.weight[k];
    }
    check("rules_pair_swap_silent: steady 4500, 4000 weight", w4000, 0.49, 0.51);
    check("rules_pair_swap_silent: steady 4500, 5000 weight", w5000, 0.49, 0.51);

    // A jump over two points (a shift at 30 FPS) recovers within 0.1 s, with
    // no audible swap on the way.
    badSwaps = 0;
    for (int i = 0; i < 20; ++i) {
        float r2 = i == 0 ? 6500.0f : 3200.0f;
        prev[0] = v.weight[0]; prev[1] = v.weight[1];
        prevPoint[0] = v.point[0]; prevPoint[1] = v.point[1];
        cs_engine_pick(&b, i < 1 ? r2 : 3200.0f, &lo, &hi, &t);
        cs_engine_assign(&v, lo, hi, t, 1.0f / 30.0f, starts);
        for (int k = 0; k < 2; ++k)
            if (v.point[k] != prevPoint[k] && prev[k] > 0.01f) ++badSwaps;
    }
    double w3000 = 0.0, w4 = 0.0;
    for (int k = 0; k < 2; ++k) {
        if (v.point[k] >= 0 && b.engine_rpm[v.point[k]] == 3000.0f) w3000 = v.weight[k];
        if (v.point[k] >= 0 && b.engine_rpm[v.point[k]] == 4000.0f) w4 = v.weight[k];
    }
    check("rules_rpm_jump_recovers: no audible swap", badSwaps, 0, 0);
    check("rules_rpm_jump_recovers: 3000 weight at 3200 rpm", w3000, 0.79, 0.81);
    check("rules_rpm_jump_recovers: 4000 weight at 3200 rpm", w4, 0.19, 0.21);
    check("rules_extremes: weights finite", isfinite(v.weight[0]) && isfinite(v.weight[1]), 1, 1);
    cs_engine_pick(&b, 0.0f / 0.0f, &lo, &hi, &t);
    cs_engine_assign(&v, lo, hi, t, 0.0f / 0.0f, starts);
    check("rules_extremes: NaN dt keeps weights finite", isfinite(v.weight[0]) && isfinite(v.weight[1]), 1, 1);
}

// ---- With the physics ---------------------------------------------------------------------

#define FRAME (1.0f / 30.0f)

// One 30 FPS frame of world physics, then the car's sound step.
static int frame(struct CsCarSound *s, float *now, int *variant, float *gain) {
    int steps = (int)(FRAME / csStep + 0.5f);
    for (int k = 0; k < steps; ++k) cs_world_step(csStep);
    *now += FRAME;
    cs_car_sound_step(s, &csCars[0], FRAME, *now, variant, gain);
    return 1;
}

static void park_far(int i) {
    csC = &csCars[i];
    cs_car_reset(500.0f + 50.0f * i, 500.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[csActive];
}

static void launch_car(int i, float x, float z, float dx, float dz, float v) {
    csC = &csCars[i];
    cs_car_reset(x, z, dx, dz);
    for (int k = 0; k < (int)(0.5f / csStep); ++k) cs_car_step(csStep);
    csVel[0] = dx * v; csVel[2] = dz * v;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = v / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 4);
    csInThrottle = 0.0f; csInBrake = 0.0f; csInSteer = 0.0f; csInHandbrake = 0;
    csC = &csCars[csActive];
}

static void physics_tests(void) {
    struct CsCarSound s;
    cs_engine_voices_reset(&s.engine);
    float now = 0.0f, gain;
    int variant;
    csActive = 0;
    park_far(1);

    // Shift events: full throttle in 1st, then 2nd selected (the manual box
    // has no shift time, so no dip): one shift event, the on-throttle share
    // stays up.
    csC = &csCars[0];
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    cs_select_gear(csC, 1);
    for (int k = 0; k < (int)(0.5f / csStep); ++k) cs_car_step(csStep);
    cs_car_sound_reset(&s, &csCars[0]);
    csInThrottle = 1.0f;
    double minAfter = 1.0;
    int shiftEvents = 0;
    for (int f = 0; f < 120; ++f) {
        if (f == 60) cs_select_gear(csC, 2);
        frame(&s, &now, &variant, &gain);
        if (s.shift) ++shiftEvents;
        if (f > 70 && s.throttle < minAfter) minAfter = s.throttle;
    }
    check("rules_shift_event: one shift event (1 -> 2)", shiftEvents, 1, 1);
    check("rules_shift_event: on-throttle share after the shift", minAfter, 0.9, 1.0);

    // Impacts: head-on into the wall (face z = 61.5) at 30 and 150 km/h.
    double speeds[2] = { 30.0, 150.0 };
    for (int k = 0; k < 2; ++k) {
        park_far(1);
        launch_car(0, -110.0f, 40.0f, 0.0f, 1.0f, (float)(speeds[k] / 3.6));
        csC = &csCars[0];
        cs_car_sound_reset(&s, &csCars[0]);
        int events = 0, firstVariant = -1, tooClose = 0;
        float last = -1.0f, firstGain = 0.0f;
        for (int f = 0; f < 90; ++f) {
            frame(&s, &now, &variant, &gain);
            if (variant < 0) continue;
            if (firstVariant < 0) { firstVariant = variant; firstGain = gain; }
            if (last >= 0.0f && now - last < 0.15f - 1e-4f) ++tooClose;
            last = now;
            ++events;
        }
        char label[80];
        snprintf(label, sizeof label, "rules_impact_events: %3.0f km/h, events", speeds[k]);
        check(label, events, 1, 6);
        snprintf(label, sizeof label, "rules_impact_events: %3.0f km/h, first variant", speeds[k]);
        if (k == 0) check(label, firstVariant, 6, 7);
        else check(label, firstVariant, 8, 8);
        snprintf(label, sizeof label, "rules_impact_events: %3.0f km/h, gain", speeds[k]);
        check(label, firstGain, k == 0 ? 0.2 : 0.9, k == 0 ? 0.8 : 1.0);
        snprintf(label, sizeof label, "rules_impact_events: %3.0f km/h, closer than 0.15 s", speeds[k]);
        check(label, tooClose, 0, 0);
    }

    // Scrape: along the long wall (face x = -100.5) at 60 km/h, angled 6 deg in.
    park_far(1);
    launch_car(0, -103.0f, -20.0f, 0.105f, 0.994f, 16.7f);
    cs_car_sound_reset(&s, &csCars[0]);
    double scrapeMax = 0.0;
    for (int f = 0; f < 45; ++f) {
        frame(&s, &now, &variant, &gain);
        if (s.scrape > scrapeMax) scrapeMax = s.scrape;
    }
    check("rules_scrape: sliding along a wall scrapes", scrapeMax, 0.3, 1.0);
    // Driving straight on open ground: no scrape, no squeal.
    park_far(1);
    launch_car(0, 300.0f, -900.0f, 0.0f, 1.0f, 20.0f);
    cs_car_sound_reset(&s, &csCars[0]);
    double quietScrape = 0.0, quietSqueal = 0.0;
    for (int f = 0; f < 30; ++f) {
        frame(&s, &now, &variant, &gain);
        if (s.scrape > quietScrape) quietScrape = s.scrape;
        if (s.squeal > quietSqueal) quietSqueal = s.squeal;
    }
    check("rules_scrape: cruising, no scrape", quietScrape, 0.0, 0.01);
    check("rules_squeal: cruising, no squeal", quietSqueal, 0.0, 0.05);
    check("rules_road: 72 km/h road level", s.road, 0.3, 1.0);
    check("rules_wind: 72 km/h wind below road", s.wind, 0.05, s.road);
    // Handbrake at speed: squeal.
    csC = &csCars[0];
    csInHandbrake = 1; csInSteer = 0.6f;
    double squealMax = 0.0;
    for (int f = 0; f < 30; ++f) {
        frame(&s, &now, &variant, &gain);
        if (s.squeal > squealMax) squealMax = s.squeal;
    }
    check("rules_squeal: handbrake turn at 72 km/h squeals", squealMax, 0.3, 1.0);

    // The engine below idle and dead.
    csC = &csCars[0];
    cs_car_reset(300.0f, -500.0f, 0.0f, 1.0f);
    check("rules_engine_level_stall: firing", cs_engine_level(csC), 1, 1);
    csC->firing = 0;
    csEngineRpm = 450.0f;
    check("rules_engine_level_stall: not firing at 450 rpm", cs_engine_level(csC), 0.29, 0.31);
    csEngineRpm = 3000.0f;
    check("rules_engine_level_stall: not firing at 3,000 rpm", cs_engine_level(csC), 0.599, 0.601);
    csEngineRpm = 0.0f;
    check("rules_engine_level_stall: not firing at 0 rpm", cs_engine_level(csC), 0, 0);
    cs_car_sound_reset(&s, csC);
    csC->inStarter = 1;
    for (int f = 0; f < 3; ++f) cs_car_sound_step(&s, csC, FRAME, now += FRAME, &variant, &gain);
    check("rules_starter_follows_key: cranking for 0.1 s", s.starter, 0.99, 1.0);
    csC->inStarter = 0;
    for (int f = 0; f < 3; ++f) cs_car_sound_step(&s, csC, FRAME, now += FRAME, &variant, &gain);
    check("rules_starter_follows_key: released for 0.1 s", s.starter, 0.0, 0.01);
    csThrottle = 1.0f;
    csC->firing = 1;
    cs_car_sound_reset(&s, csC);
    check("rules_no_onthrottle_when_dead: share while firing", s.throttle, 1, 1);
    csC->firing = 0;
    for (int f = 0; f < 9; ++f) cs_car_sound_step(&s, csC, FRAME, now += FRAME, &variant, &gain);
    check("rules_no_onthrottle_when_dead: share 0.3 s after it died", s.throttle, 0.0, 0.02);
    cs_car_sound_reset(&s, csC);
    check("rules_no_onthrottle_when_dead: share after a reset", s.throttle, 0, 0);
    csC->inStarter = 1;
    cs_car_sound_reset(&s, csC);
    check("rules_starter_follows_key: a reset takes the key's state", s.starter, 1, 1);
    csC->inStarter = 0;

    // Reset after a teleport: smoothing restarts from the car's state.
    csC = &csCars[0];
    cs_car_reset(300.0f, -500.0f, 0.0f, 1.0f);
    csVel[2] = 25.0f;
    csInThrottle = 1.0f; csInHandbrake = 0; csInSteer = 0.0f;
    csThrottle = 1.0f;
    s.throttle = 0.0f; s.road = 0.0f; s.wind = 0.0f; s.squeal = 0.9f; s.scrape = 0.9f;
    s.engine.point[0] = 3; s.engine.point[1] = 4; s.engine.weight[0] = 0.6f; s.engine.weight[1] = 0.4f;
    cs_car_sound_reset(&s, &csCars[0]);
    float rq, rs, rr, rw;
    cs_car_sound_targets(&csCars[0], &rq, &rs, &rr, &rw);
    check("rules_reset_after_teleport: throttle share = car throttle", s.throttle, 1.0, 1.0);
    check("rules_reset_after_teleport: road level at its target", s.road - rr, 0, 0);
    check("rules_reset_after_teleport: wind level at its target", s.wind - rw, 0, 0);
    check("rules_reset_after_teleport: squeal at its target", s.squeal - rq, 0, 0);
    check("rules_reset_after_teleport: no leftover scrape", s.scrape, 0, 0);
    // The engine slots carry on (restarting an audible voice would click);
    // the ramped weights follow the new rpm.
    check("rules_reset_after_teleport: engine slots kept",
          s.engine.point[0] == 3 && s.engine.point[1] == 4, 1, 1);
    check("rules_reset_after_teleport: no pending impact", csCars[0].soundImpact, 0, 0);
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    bank_tests();
    pure_tests();
    slot_tests();
    physics_tests();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
