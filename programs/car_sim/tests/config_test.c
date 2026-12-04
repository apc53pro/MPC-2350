// Host checks of DRIVE LAB's saved settings as text (cs_config.tch).
//
//   gcc -O2 -std=c99 -I. tests/config_test.c -o config_test -lm && ./config_test
//
// (from programs/car_sim).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int uint;
#define CS_HOT
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_detail.tch"
#include "../cs_audio_rules.tch"
#include "../cs_stick.tch"
#include "../cs_controls.tch"
#include "../cs_menu_rows.tch"
int csLock30;
#include "../cs_config.tch"

static int failures;
static void check(const char *what, double value, double lo, double hi) {
    int ok = value >= lo && value <= hi;
    if (!ok) ++failures;
    printf("%-62s %10.3f [%g .. %g] %s\n", what, value, lo, hi, ok ? "ok" : "FAIL");
}

static void defaults(void) {
    cs_menu_defaults_all();
    csLock30 = 0;
}

static void read(const char *text) { cs_config_read(text, (int)strlen(text)); }

static int distinct(void) {
    for (int a = 0; a < CS_ACTIONS; ++a)
        for (int b = a + 1; b < CS_ACTIONS; ++b) if (csBind[a] == csBind[b]) return 0;
    return 1;
}

static char first[CS_CONFIG_CAP], second[CS_CONFIG_CAP];

// Every setting away from its default.
static void change_everything(void) {
    for (int car = 0; car < CS_CARS; ++car) {
        for (int r = 0; r < CS_PARAMS; ++r) {
            float v = r & 1 ? cs_row_min(0, r) : cs_row_max(0, r);
            cs_row_set(CS_TAB_VEHICLES, r, car, 0, v - (float)(car * (r & 1 ? -2 : 2)) * cs_row_step(0, r));
        }
        cs_row_set(CS_TAB_VEHICLES, CS_VROW_ABS, car, 0, 1);
        cs_row_set(CS_TAB_VEHICLES, CS_VROW_TC, car, 0, 1);
        cs_row_set(CS_TAB_VEHICLES, CS_VROW_LSD, car, 0, 0);
        cs_row_set(CS_TAB_VEHICLES, CS_VROW_DRIVE, car, 0, (float)(1 + car));
        csCars[car].paint = 0x0a1b2cu + (uint)car;
    }
    for (int tab = CS_TAB_PHYSICS; tab < CS_TABS; ++tab)
        for (int r = 0; r < cs_tab_rows(tab); ++r) {
            int kind = cs_row_kind(tab, r);
            float v = cs_row_get(tab, r, 0, 0);
            if (kind == CS_ROW_NUMBER) cs_row_set(tab, r, 0, 0, v - cs_row_step(tab, r));
            else if (kind == CS_ROW_SWITCH) cs_row_set(tab, r, 0, 0, v != 0.0f ? 0.0f : 1.0f);
            else if (kind == CS_ROW_CHOICE) cs_row_set(tab, r, 0, 0, v != 0.0f ? 0.0f : 1.0f);
        }
    // Every binding moved to the next action, and one to a free key.
    int last = csBind[CS_ACTIONS - 1];
    for (int a = CS_ACTIONS - 1; a > 0; --a) csBind[a] = csBind[a - 1];
    csBind[0] = last;
    cs_bind_set(CS_ACT_PLACE, CS_BIND_MOUSE | 16);
    csLock30 = 1;
}

static void config_round_trip(void) {
    defaults();
    int n0 = cs_config_write(first);
    change_everything();
    int n = cs_config_write(first);
    check("config_round_trip: differs from the defaults", n != n0, 0, 1);
    defaults();
    check("config_round_trip: defaults give another text", cs_config_write(second) == n && memcmp(first, second, (size_t)n) == 0, 0, 0);
    cs_config_read(first, n);
    int m = cs_config_write(second);
    check("config_round_trip: the same length again", m, n, n);
    check("config_round_trip: the same text again", memcmp(first, second, (size_t)n), 0, 0);
    check("config_round_trip: the paint came back", csCars[1].paint == 0x0a1b2du, 1, 1);
    check("config_round_trip: the lock came back", csLock30, 1, 1);
    check("config_round_trip: and a mouse binding", csBind[CS_ACT_PLACE], 0x110, 0x110);
    check("config_round_trip: physics follows car 2's mass", csCars[1].mass, csCarParam[CS_PARAMS + 12], csCarParam[CS_PARAMS + 12]);
    // Each line is a setting that a test above changed.
    int same = 0, lines = 0;
    defaults();
    int d = cs_config_write(second);
    second[d] = 0;
    for (char *l = strtok(second, "\n"); l; l = strtok(0, "\n")) {
        if (l[0] == '#') continue;
        ++lines;
        first[n] = 0;
        char want[80];
        sprintf(want, "\n%s\n", l);
        if (strstr(first, want)) { ++same; printf("  not changed: %s\n", l); }
    }
    check("config_round_trip: lines", lines, 70, 70);
    check("config_round_trip: every line was changed", same, 0, 0);
}

static void config_damaged(void) {
    defaults();
    read("car1.mass=1500\r\n\r\nnonsense\nphysics.unknown=3\ncar1.abs\n=7\ncar2.mass=heavy\ncar2.redline=\n"
         "car9.mass=900\ncar1.paint=12345\ncar2.paint=xyzxyz\n# car1.grip=1.5\naudio.engine=--5\naudio.effects=1.2.3\n"
         "graphics.shadows=99999999999999999999\n   \n  car1.torque = 150 \ncar1.redline=8000");
    check("config_damaged: CRLF line applies", csCars[0].mass, 1500, 1500);
    check("config_damaged: a line with spaces applies", csCarParam[6], 150, 150);
    check("config_damaged: the last line without an end applies", csCarParam[7], 8000, 8000);
    check("config_damaged: letters leave the mass", csCars[1].mass, 1250, 1250);
    check("config_damaged: nothing after = leaves the redline", csCarParam[CS_PARAMS + 7], 7000, 7000);
    check("config_damaged: a comment is not a setting", csCarParam[11], 1.05 - 1e-5, 1.05 + 1e-5);
    check("config_damaged: short paint ignored", csCars[0].paint == cs_default_paint(0), 1, 1);
    check("config_damaged: letters as paint ignored", csCars[1].paint == cs_default_paint(1), 1, 1);
    check("config_damaged: -- is not a number", csVolEngine, 1, 1);
    check("config_damaged: two points are not a number", csVolEffects, 1, 1);
    check("config_damaged: a number too long is ignored", csGfxShadows, 1, 1);
    // Cut anywhere: what came before the cut applies.
    const char *text = "car1.mass=1500\ncar2.mass=1600\ncontrols.throttle=9\ndrive.lock30=1\n";
    int bad = 0;
    for (int n = 0; n <= (int)strlen(text); ++n) {
        char *copy = malloc((size_t)n + 1);     // exactly n bytes: reading past them shows up under a checker
        memcpy(copy, text, (size_t)n);
        defaults();
        cs_config_read(copy, n);
        if (n >= 15 && csCars[0].mass != 1500.0f) ++bad;
        if (n >= 30 && csCars[1].mass != 1600.0f) ++bad;
        if (!distinct()) ++bad;
        free(copy);
    }
    check("config_damaged: cut at every byte", bad, 0, 0);
    // Noise: no crash, nothing changes.
    static char noise[4096];
    memset(noise, 0xff, sizeof noise);
    defaults();
    cs_config_write(first);
    cs_config_read(noise, sizeof noise);
    memset(noise, 0, sizeof noise);
    cs_config_read(noise, sizeof noise);
    memset(noise, '=', sizeof noise);
    cs_config_read(noise, sizeof noise);
    memset(noise, 'c', sizeof noise);
    cs_config_read(noise, sizeof noise);
    int n = cs_config_write(second);
    check("config_damaged: noise changes nothing", memcmp(first, second, (size_t)n), 0, 0);
    srand(1);
    int wrong = 0;
    for (int k = 0; k < 300; ++k) {     // a good file with 40 bytes damaged
        defaults();
        int len = cs_config_write(first);
        for (int i = 0; i < 40; ++i) first[rand() % len] = (char)rand();
        cs_config_read(first, len);
        if (!distinct()) ++wrong;
        for (int r = 0; r < CS_PARAMS; ++r)
            if (!(csCarParam[r] >= csParamMin[r] && csCarParam[r] <= csParamMax[r])) ++wrong;
        if (!(csStickSens >= 25 && csStickSens <= 400)) ++wrong;
    }
    check("config_damaged: damaged files stay in range", wrong, 0, 0);
}

static void config_range(void) {
    defaults();
    read("car1.mass=99999\ncar2.mass=1\ncar1.drive=9\ncar2.drive=-4\ncontrols.sensitivity=7\ncontrols.throttle=41\ncontrols.brake=257\nphysics.step=5\n");
    check("config_range: 99999 kg is 2200", csCars[0].mass, 2200, 2200);
    check("config_range: 1 kg is 800", csCars[1].mass, 800, 800);
    check("config_range: drive 9 is the last choice", csCars[0].drive, 2, 2);
    check("config_range: drive -4 is the first", csCars[1].drive, 0, 0);
    check("config_range: sensitivity 7 is 25", csStickSens, 25, 25);
    check("config_range: Esc is not bound", csBind[CS_ACT_THROTTLE], 0x1a, 0x1a);
    check("config_range: the left button is not bound", csBind[CS_ACT_BRAKE], 0x16, 0x16);
    check("config_range: step 5 is the last choice, 120 Hz", csStepHz, 120, 120);
}

static void config_duplicate_binding(void) {
    defaults();
    read("controls.throttle=9\ncontrols.brake=9\ncontrols.left=26\n");
    check("config_duplicate_binding: all 18 distinct", distinct(), 1, 1);
    check("config_duplicate_binding: the later line wins", csBind[CS_ACT_BRAKE], 9, 9);
    defaults();
    read("controls.throttle=22\n");     // the brake's key, and no brake line
    check("config_duplicate_binding: distinct with one line", distinct(), 1, 1);
}

static void config_size(void) {
    defaults();
    for (int car = 0; car < CS_CARS; ++car)
        for (int r = 0; r < CS_PARAMS; ++r) cs_row_set(CS_TAB_VEHICLES, r, car, 0, cs_row_max(0, r));
    int n = cs_config_write(first);
    check("config_size: fits with room to spare", n, 1000, CS_CONFIG_CAP / 2);
    int odd = 0;
    for (int i = 0; i < n; ++i) if (first[i] != '\n' && (first[i] < 32 || first[i] > 126)) ++odd;
    check("config_size: plain text", odd, 0, 0);
    check("config_size: ends with a line end", first[n - 1], '\n', '\n');
    printf("%.*s", n, first);
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    config_round_trip();
    config_damaged();
    config_range();
    config_duplicate_binding();
    config_size();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
