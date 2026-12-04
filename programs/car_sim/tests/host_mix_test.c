// Host check of the preview mixer (host_mix.h): voices set with the SDK's
// helpers play through the firmware's own audio_mix_table().
//
//   g++ -O2 tests/host_mix.cpp -x c tests/host_mix_test.c -o host_mix_test -lm
//
// (run from programs/car_sim). Prints PASS or FAIL per check; exits 1 on failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_mix.h"

static int failures;

static void check(const char *what, int ok, double value) {
    printf("%s %-52s %g\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++failures;
}

#define SINE_FRAMES 4800
static short sine[SINE_FRAMES];

int main(void) {
    struct NarmAudioVoice voices[2];
    memset(voices, 0, sizeof voices);
    for (int i = 0; i < SINE_FRAMES; ++i)
        sine[i] = (short)lrint(10000.0 * sin(2.0 * 3.14159265358979 * 1000.0 * i / 48000.0));

    host_mix_begin(NULL);
    narm_audio_voices(&voices[0], 2);

    // A 1 kHz sine at rate 1.0 (48 kHz source), gain 1, looping.
    aud_loop(&voices[0], &sine[0], SINE_FRAMES, 1, 48000.0f, 1.0f, 1.0f);
    host_mix_run(&voices[0], 2, 100);
    double peak = host_mix_peak();
    check("sine peak within 1% of its amplitude", fabs(peak - 10000.0) <= 100.0, peak);

    // A looping voice keeps playing past its length (100 blocks = 12800 frames > 4800).
    check("looping voice still playing past its length", voices[0].state == NARM_AUDIO_VOICE_PLAYING,
          voices[0].state);

    // Stopping: one block fades out, then silence.
    aud_stop(&voices[0]);
    host_mix_run(&voices[0], 2, 1);
    host_mix_run(&voices[0], 2, 10);
    peak = host_mix_peak();
    check("silent after the fade-out block", peak == 0.0, peak);
    check("stopped voice idle", voices[0].state == NARM_AUDIO_VOICE_IDLE, voices[0].state);

    // A one-shot shorter than a run ends and goes quiet.
    aud_play(&voices[1], &sine[0], 480, 1, 48000.0f, 1.0f, 1.0f);
    host_mix_run(&voices[0], 2, 10);
    check("one-shot ended", voices[1].state == NARM_AUDIO_VOICE_ENDED, voices[1].state);
    host_mix_run(&voices[0], 2, 4);
    check("silent after the one-shot", host_mix_peak() == 0.0, host_mix_peak());

    // Pan: a right-only gain leaves the left channel silent.
    aud_loop(&voices[0], &sine[0], SINE_FRAMES, 1, 48000.0f, 0.0f, 0.5f);
    host_mix_run(&voices[0], 2, 20);
    check("right-only gain: left peak 0", host_mix_peak_left() == 0.0, host_mix_peak_left());
    check("right-only gain: right peak about 5000", fabs(host_mix_peak() - 5000.0) <= 60.0, host_mix_peak());

    host_mix_end();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
