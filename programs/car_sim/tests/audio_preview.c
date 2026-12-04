// A scripted drive, heard: DRIVE LAB's own physics (cs_physics.tch,
// cs_collide.tch), sound rules (cs_audio_rules.tch) and per-frame sound code
// (cs_audio.tch, unchanged) drive the voice table at 60 FPS, and the
// firmware's own mixer (audio_mixer.h, through host_mix.cpp) renders it to
// build/car_sim/drive_preview.wav, 48 kHz stereo. The bank is the real
// programs/car_sim.snd. Listen to it before uploading.
//
//   g++ -O2 tests/host_mix.cpp -x c tests/audio_preview.c -o audio_preview -lm && ./audio_preview
//
// (run from programs/car_sim). The script: idle 2 s; full throttle to
// 100 km/h through the gears; lift off 2 s; a handbrake slide; a 60 km/h
// wall hit; the other car passing at 80 km/h, 5 m to the side, heard from
// behind the parked driven car. It prints the rpm, gear, throttle share and
// engine slots at each event, the output peak and the voices the mixer
// rejected (must be 0).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;

// The bank file for cs_audio.tch's loader: /car_sim.snd is ../car_sim.snd.
#define AUDIO_HOST_OWN_FILES
#define PREVIEW_BANK "../car_sim.snd"
static FILE *preview_open(const char *path) {
    return strcmp(path, "/car_sim.snd") == 0 ? fopen(PREVIEW_BANK, "rb") : NULL;
}
static int narm_file_size(const char *path, unsigned storage, unsigned *size_out) {
    (void)storage;
    FILE *f = preview_open(path);
    if (!f) return -2;
    fseek(f, 0, SEEK_END);
    *size_out = (unsigned)ftell(f);
    fclose(f);
    return 0;
}
static int narm_file_read(const char *path, void *buffer, unsigned offset, unsigned length, unsigned storage) {
    (void)storage;
    FILE *f = preview_open(path);
    if (!f) return -2;
    fseek(f, (long)offset, SEEK_SET);
    int got = (int)fread(buffer, 1, length, f);
    fclose(f);
    return got;
}
static int narm_get_program_path(char *out, unsigned capacity, unsigned *storage) {
    const char *p = "/car_sim.narm";
    if (capacity <= strlen(p)) return -1;
    strcpy(out, p);
    *storage = 1;
    return (int)strlen(p);
}

#include "host_mix.h"
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_audio_rules.tch"

// What cs_audio.tch reads from the renderer and the game: a chase camera.
float csCamPos[3], csCamRight[3];
int csCamera;
#include "../cs_audio.tch"

#define FPS 60
static double clockS;
static unsigned long long framesOut;   // 48 kHz frames rendered
static unsigned peak;

// The camera 6 m behind and 2 m above car `i`, looking along its heading.
static void chase(int i) {
    struct CsCar *c = &csCars[i];
    float fx = c->rot[2], fz = c->rot[8], l = sqrtf(fx * fx + fz * fz);
    if (l < 0.01f) { fx = 0.0f; fz = 1.0f; l = 1.0f; }
    fx /= l; fz /= l;
    csCamPos[0] = c->pos[0] - fx * 6.0f; csCamPos[1] = c->pos[1] + 2.0f; csCamPos[2] = c->pos[2] - fz * 6.0f;
    csCamRight[0] = fz; csCamRight[1] = 0.0f; csCamRight[2] = -fx;
}

static int cameraCar;

// One 60 FPS frame: physics, camera, sound, then the mixer's blocks for it.
static void frame(void) {
    float dt = 1.0f / FPS;
    int steps = (int)(dt / csStep + 0.5f);
    for (int k = 0; k < steps; ++k) cs_world_step(csStep);
    chase(cameraCar);
    cs_audio_frame(dt);
    clockS += dt;
    unsigned long long want = (unsigned long long)(clockS * 48000.0);
    unsigned blocks = (unsigned)((want - framesOut) / HOST_MIX_BLOCK_FRAMES);
    host_mix_run(&csVoices[0], CS_VOICES, blocks);
    framesOut += (unsigned long long)blocks * HOST_MIX_BLOCK_FRAMES;
    if (host_mix_peak() > peak) peak = host_mix_peak();
}

static void report(const char *event, int i) {
    struct CsCar *c = &csCars[i];
    struct CsCarSound *s = &csCarSounds[i];
    double kmh = sqrt(c->vel[0] * c->vel[0] + c->vel[1] * c->vel[1] + c->vel[2] * c->vel[2]) * 3.6;
    printf("%6.2f s  %-26s car %d  %5.0f km/h  rpm %5.0f  gear %d  on-throttle %.2f  slots",
           clockS, event, i + 1, kmh, c->engineRpm, c->gear, s->throttle);
    for (int k = 0; k < 2; ++k) {
        int p = s->engine.point[k];
        printf("  [%4.0f rpm %.2f]", p >= 0 ? csBank.engine_rpm[p] : 0.0f, s->engine.weight[k]);
    }
    printf("  squeal %.2f scrape %.2f\n", s->squeal, s->scrape);
}

static void inputs(float throttle, float brake, float steer, int handbrake) {
    csInThrottle = throttle; csInBrake = brake; csInSteer = steer; csInHandbrake = handbrake;
}

static void run_seconds(double seconds) {
    int n = (int)(seconds * FPS + 0.5);
    for (int f = 0; f < n; ++f) frame();
}

static void park_far(int i) {
    csC = &csCars[i];
    cs_car_reset(500.0f + 50.0f * i, 500.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[csActive];
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    csActive = 0;
    park_far(1);
    csC = &csCars[0];
    cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    cs_engine_off(csC);
    chase(0);
    if (!cs_audio_init()) {
        printf("FAIL: sound off: %s (%s)\n", cs_audio_off_reason(), PREVIEW_BANK);
        return 1;
    }
    host_mix_begin("../../build/car_sim/drive_preview.wav");

    // Cold start: E held until the engine fires.
    inputs(0, 0, 0, 0);
    csC->inHandbrake = 1;
    report("engine off", 0);
    run_seconds(0.5);
    report("crank", 0);
    cs_engine_key(&csCars[0], 1, 1, 1.0f / (float)FPS);      // a tap: ignition on
    cs_engine_key(&csCars[0], 0, 0, 1.0f / (float)FPS);
    for (int f = 0; f < 3 * FPS && !csCars[0].firing; ++f) {
        cs_engine_key(&csCars[0], 1, f == 0, 1.0f / (float)FPS);
        frame();
    }
    cs_engine_key(&csCars[0], 0, 0, 1.0f / (float)FPS);
    if (!csCars[0].firing) { printf("FAIL: the engine did not start\n"); return 1; }
    report("fires", 0);
    run_seconds(1.5);
    // 4th from rest: too tall, it stalls.
    inputs(1, 0, 0, 0);
    cs_select_gear(csC, 4);
    report("4th from rest", 0);
    for (int f = 0; f < 5 * FPS && csCars[0].firing; ++f) frame();
    if (csCars[0].firing) { printf("FAIL: 4th from rest did not stall\n"); return 1; }
    report("stall", 0);
    inputs(0, 1, 0, 0);
    run_seconds(2.0);
    // Start again in neutral.
    cs_select_gear(csC, CS_GEAR_N);
    for (int f = 0; f < 3 * FPS && !csCars[0].firing; ++f) {
        cs_engine_key(&csCars[0], 1, f == 0, 1.0f / (float)FPS);
        frame();
    }
    cs_engine_key(&csCars[0], 0, 0, 1.0f / (float)FPS);
    if (!csCars[0].firing) { printf("FAIL: the engine did not start again\n"); return 1; }
    report("fires again", 0);

    // Idle.
    inputs(0, 0, 0, 0);
    report("idle", 0);
    run_seconds(2.0);
    // Full throttle to 100 km/h.
    inputs(1, 0, 0, 0);
    report("full throttle", 0);
    // The manual box: pull away in 1st, shift up at 6,700 rpm, lifting 0.2 s.
    cs_select_gear(csC, 1);
    int gear = csGear, lift = 0;
    while (csSpeed < 100.0f / 3.6f && clockS < 40.0) {
        if (csGear < 6 && csC->clutchLocked && csEngineRpm > 6700.0f) {
            cs_select_gear(csC, csGear + 1);
            lift = FPS / 5;
        }
        inputs(lift > 0 ? 0.0f : 1.0f, 0, 0, 0);
        if (lift > 0) --lift;
        frame();
        if (csGear != gear) { report("shift", 0); gear = csGear; }
    }
    report("100 km/h, lift off", 0);
    inputs(0, 0, 0, 0);
    run_seconds(2.0);
    report("handbrake slide", 0);
    inputs(0, 0, 0.6f, 1);
    run_seconds(0.4);
    report("  sliding", 0);
    run_seconds(1.6);
    inputs(0, 0, 0, 0);
    report("slide over", 0);
    run_seconds(1.0);

    // 60 km/h into the wall whose face is at z = 61.5.
    csC = &csCars[0];
    cs_car_reset(-110.0f, 30.0f, 0.0f, 1.0f);
    for (int k = 0; k < (int)(0.5f / csStep); ++k) cs_car_step(csStep);
    csVel[2] = 60.0f / 3.6f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 3);
    cs_audio_reset();
    inputs(0.4f, 0, 0, 0);
    report("teleport: 60 km/h at a wall", 0);
    double hitAt = -1.0;
    for (int f = 0; f < 3 * FPS; ++f) {
        frame();
        if (hitAt < 0.0 && csCars[0].vel[2] < 10.0f) { hitAt = clockS; report("  wall hit", 0); inputs(0, 1, 0, 0); }
    }

    // The other car passes at 80 km/h, 5 m to the side, heard from behind the
    // driven car parked on the straight.
    csC = &csCars[0];
    cs_car_reset(300.0f, -500.0f, 0.0f, 1.0f);
    cs_park(csC);
    csInHandbrake = 1;
    csC = &csCars[1];
    cs_car_reset(305.0f, -570.0f, 0.0f, 1.0f);
    for (int k = 0; k < (int)(0.5f / csStep); ++k) cs_car_step(csStep);
    csVel[2] = 80.0f / 3.6f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 4);
    csInThrottle = 0.35f; csInBrake = 0.0f; csInSteer = 0.0f; csInHandbrake = 0;
    csC = &csCars[0];
    cs_audio_reset();
    report("other car approaching", 1);
    for (int f = 0; f < 6 * FPS; ++f) {
        frame();
        if (f % FPS == 0) report("  other car", 1);
    }

    host_mix_end();
    printf("peak %u of 32767, voices rejected by the mixer %u, %.1f s rendered\n",
           peak, host_mix_rejections(), (double)framesOut / 48000.0);
    int ok = peak < 32767u && host_mix_rejections() == 0;
    printf("%s: build/car_sim/drive_preview.wav\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
