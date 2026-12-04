// Hard crashes, heard at MASTER 100%: DRIVE LAB's own physics and sound code
// drive the firmware's own mixer (host_mix.cpp) with the real bank
// (programs/car_sim.snd). Each scenario must:
//   - never reach full scale in any mixer block (no clipping), and peak at
//     most 29,000 of 32,767;
//   - start at most one impact voice per frame (a car-to-car hit is one
//     sound, not one per car);
//   - never restart a voice that is audible (applied gain above 0.05).
//
//   g++ -O2 tests/host_mix.cpp -x c tests/audio_crash_test.c -o audio_crash_test -lm && ./audio_crash_test
//
// (run from programs/car_sim).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;

#define AUDIO_HOST_OWN_FILES
#define CRASH_BANK "../car_sim.snd"
static FILE *crash_open(const char *path) {
    return strcmp(path, "/car_sim.snd") == 0 ? fopen(CRASH_BANK, "rb") : NULL;
}
static int narm_file_size(const char *path, unsigned storage, unsigned *size_out) {
    (void)storage;
    FILE *f = crash_open(path);
    if (!f) return -2;
    fseek(f, 0, SEEK_END);
    *size_out = (unsigned)ftell(f);
    fclose(f);
    return 0;
}
static int narm_file_read(const char *path, void *buffer, unsigned offset, unsigned length, unsigned storage) {
    (void)storage;
    FILE *f = crash_open(path);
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

float csCamPos[3], csCamRight[3];
int csCamera;
#include "../cs_audio.tch"

#define FPS 30

static double clockS;
static unsigned long long framesOut;
static unsigned peak;
static int clipBlocks, audibleRestarts, multiImpactFrames, impactStarts;

static void chase(int i) {
    struct CsCar *c = &csCars[i];
    float fx = c->rot[2], fz = c->rot[8], l = sqrtf(fx * fx + fz * fz);
    if (l < 0.01f) { fx = 0.0f; fz = 1.0f; l = 1.0f; }
    fx /= l; fz /= l;
    csCamPos[0] = c->pos[0] - fx * 6.0f; csCamPos[1] = c->pos[1] + 2.0f; csCamPos[2] = c->pos[2] - fz * 6.0f;
    csCamRight[0] = fz; csCamRight[1] = 0.0f; csCamRight[2] = -fx;
}

static void frame(void) {
    float dt = 1.0f / FPS;
    int steps = (int)(dt / csStep + 0.5f);
    for (int k = 0; k < steps; ++k) cs_world_step(csStep);
    chase(0);
    unsigned started[CS_VOICES];
    float applied[CS_VOICES];
    unsigned state[CS_VOICES];
    for (int i = 0; i < CS_VOICES; ++i) {
        started[i] = csVoices[i].start;
        applied[i] = fmaxf(csVoices[i].applied_left, csVoices[i].applied_right);
        state[i] = csVoices[i].state;
    }
    cs_audio_frame(dt);
    int impacts = 0;
    for (int i = 0; i < CS_VOICES; ++i) {
        if (csVoices[i].start == started[i]) continue;
        if (i >= CS_V_IMPACT) { ++impacts; ++impactStarts; }
        if (state[i] == NARM_AUDIO_VOICE_PLAYING && applied[i] > 0.05f) {
            ++audibleRestarts;
            if (getenv("CRASH_VERBOSE"))
                printf("  %.2f s: voice %d restarted at applied gain %.2f\n", clockS, i, applied[i]);
        }
    }
    if (impacts > 1) ++multiImpactFrames;
    clockS += dt;
    unsigned long long want = (unsigned long long)(clockS * 48000.0);
    unsigned blocks = (unsigned)((want - framesOut) / HOST_MIX_BLOCK_FRAMES);
    for (unsigned b = 0; b < blocks; ++b) {
        host_mix_run(&csVoices[0], CS_VOICES, 1);
        if (host_mix_peak() > peak) peak = host_mix_peak();
        if (host_mix_peak() >= 32767u) ++clipBlocks;
    }
    framesOut += (unsigned long long)blocks * HOST_MIX_BLOCK_FRAMES;
}

// Car 1 at `kmh` into a wall (wall != 0) or into car 2 parked across its path.
static int scenario(const char *name, float kmh, int camera, int wall) {
    clockS = 0.0; framesOut = 0; peak = 0;
    clipBlocks = audibleRestarts = multiImpactFrames = impactStarts = 0;
    // The game initialises sound once, on a fresh voice table: start each
    // scenario the same way.
    memset(csVoices, 0, sizeof csVoices);
    memset(csCarSounds, 0, sizeof csCarSounds);
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    csActive = 0;
    csCamera = camera;
    if (wall) {
        csC = &csCars[1]; cs_car_reset(500.0f, 500.0f, 1.0f, 0.0f); cs_park(csC); csInHandbrake = 1;
        csC = &csCars[0]; cs_car_reset(-110.0f, 30.0f, 0.0f, 1.0f);
    } else {
        csC = &csCars[1]; cs_car_reset(300.0f, -860.0f, 1.0f, 0.0f); cs_park(csC); csInHandbrake = 1;
        csC = &csCars[0]; cs_car_reset(300.0f, -900.0f, 0.0f, 1.0f);
    }
    for (int k = 0; k < (int)(0.5f / csStep); ++k) cs_world_step(csStep);
    csC = &csCars[0];
    csVel[2] = kmh / 3.6f;
    for (int w = 0; w < 4; ++w) csWheelSpin[w] = csVel[2] / CS_WHEEL_RADIUS;
    cs_select_gear(csC, 3);
    csInThrottle = 0.3f; csInBrake = 0.0f; csInSteer = 0.0f; csInHandbrake = 0;
    chase(0);
    csVolMaster = 1.0f; csVolEngine = 1.0f; csVolEffects = 1.0f;
    if (!cs_audio_init()) {
        printf("FAIL %s: sound off: %s (%s)\n", name, cs_audio_off_reason(), CRASH_BANK);
        return 0;
    }
    cs_audio_reset();
    host_mix_begin(NULL);
    for (int f = 0; f < 4 * FPS; ++f) frame();
    host_mix_end();
    // About 1 dB of headroom: these scenarios are not every pile-up.
    int ok = clipBlocks == 0 && peak <= 29000u && multiImpactFrames == 0 && audibleRestarts == 0 && impactStarts > 0 &&
             host_mix_rejections() == 0;
    printf("%-44s peak %5u  clipped blocks %3d  impacts %d  frames with >1 impact %d  audible restarts %d  %s\n",
           name, peak, clipBlocks, impactStarts, multiImpactFrames, audibleRestarts, ok ? "ok" : "FAIL");
    return ok;
}

int main(void) {
    int ok = 1;
    ok &= scenario("bonnet camera, wall at 150 km/h", 150.0f, 2, 1);
    ok &= scenario("bonnet camera, wall at 60 km/h", 60.0f, 2, 1);
    ok &= scenario("wheel camera, wall at 150 km/h", 150.0f, 3, 1);
    ok &= scenario("bonnet camera, car-to-car at 150 km/h", 150.0f, 2, 0);
    ok &= scenario("chase camera, car-to-car at 150 km/h", 150.0f, 0, 0);
    ok &= scenario("chase camera, car-to-car at 50 km/h", 50.0f, 0, 0);
    printf("%s\n", ok ? "PASS: all checks" : "FAIL");
    return ok ? 0 : 1;
}
