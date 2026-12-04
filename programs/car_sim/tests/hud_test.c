// Host checks of DRIVE LAB's HUD numbers (cs_hud.tch).
//
//   gcc -O2 -std=c99 -I. tests/hud_test.c -o hud_test -lm && ./hud_test
//
// (from programs/car_sim).
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;
#define CS_HOT
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_hud_art.tch"
#include "../cs_hud.tch"

static int failures;
static void check(const char *what, double value, double lo, double hi) {
    int ok = value >= lo && value <= hi;
    if (!ok) ++failures;
    printf("%-58s %10.3f [%g .. %g] %s\n", what, value, lo, hi, ok ? "ok" : "FAIL");
}

static void hud_key(void) {
    struct CsCar c;
    memset(&c, 0, sizeof c);
    check("hud_key: off", cs_hud_key(&c), 0, 0);
    c.ignition = 1;
    check("hud_key: on", cs_hud_key(&c), 1, 1);
    c.inStarter = 1;
    check("hud_key: start", cs_hud_key(&c), 2, 2);
}

static void hud_numbers(void) {
    check("hud_rpm: 5234", cs_hud_rpm(5234.0f), 5230, 5230);
    check("hud_rpm: 5235", cs_hud_rpm(5235.0f), 5240, 5240);
    check("hud_rpm: 0", cs_hud_rpm(0.0f), 0, 0);
    check("hud_rpm: 12004", cs_hud_rpm(12004.0f), 12000, 12000);
    check("hud_rpm: at most five digits", cs_hud_rpm(1e9f), 99990, 99990);
    check("hud_kmh: 96.4 km/h", cs_hud_kmh(96.4f / 3.6f), 96, 96);
    check("hud_kmh: backwards", cs_hud_kmh(-10.0f / 3.6f), 10, 10);
    check("hud_kmh: at most three digits", cs_hud_kmh(1e9f), 999, 999);
    check("hud_gear: N", cs_hud_gear(CS_GEAR_N), 0, 0);
    check("hud_gear: R", cs_hud_gear(CS_GEAR_R), 1, 1);
    check("hud_gear: 1st", cs_hud_gear(1), 2, 2);
    check("hud_gear: 6th", cs_hud_gear(6), 7, 7);
}

static void hud_bar(void) {
    static const int redlines[3] = { 5000, 7000, 8000 };
    int n = CS_LAY_SEGMENTS;
    for (int i = 0; i < 3; ++i) {
        float red = (float)redlines[i];
        check("hud_bar: full scale is 1000 above the redline", cs_hud_rpm_full(red), red + 1000, red + 1000);
        check("hud_bar: stopped", cs_hud_segments(0.0f, red), 0, 0);
        check("hud_bar: full", cs_hud_segments(red + 1000.0f, red), n, n);
        check("hud_bar: above full", cs_hud_segments(red + 9000.0f, red), n, n);
        check("hud_bar: below 0", cs_hud_segments(-50.0f, red), 0, 0);
        int first = n, yellow = n, order = 0;
        for (int s = n - 1; s >= 0; --s) {
            if (cs_hud_zone(s, red) == 2) first = s;
            if (cs_hud_zone(s, red) >= 1) yellow = s;
            if (s && cs_hud_zone(s, red) < cs_hud_zone(s - 1, red)) ++order;
        }
        double segment = (red + 1000.0) / n;
        check("hud_bar: red starts at the redline", first * segment, red - segment, red + segment);
        check("hud_bar: yellow starts 1200 below", yellow * segment, red - 1200 - segment, red - 1200 + segment);
        check("hud_bar: blue, yellow, red in that order", order, 0, 0);
        check("hud_bar: at the redline the red is still unlit", cs_hud_segments(red, red), first, first);
        int down = 0;
        for (int r = 0; r < 12000; r += 10) if (cs_hud_segments((float)r + 10.0f, red) < cs_hud_segments((float)r, red)) ++down;
        check("hud_bar: never goes down as the rpm rise", down, 0, 0);
    }
}

static void hud_tyres(void) {
    check("hud_tyres: no load", cs_hud_tyre_fill(0.0f), 0, 0);
    check("hud_tyres: 4000 N is half", cs_hud_tyre_fill(4000.0f), 9, 9);
    check("hud_tyres: 8000 N is full", cs_hud_tyre_fill(8000.0f), 18, 18);
    check("hud_tyres: more is full", cs_hud_tyre_fill(30000.0f), 18, 18);
    check("hud_tyres: negative load", cs_hud_tyre_fill(-100.0f), 0, 0);
    uint grey = cs_hud_tyre_colour(0, 0.1f), green = cs_hud_tyre_colour(1, 0.1f);
    uint yellow = cs_hud_tyre_colour(1, 0.9f), red = cs_hud_tyre_colour(1, 1.5f);
    check("hud_tyres: four colours", grey != green && green != yellow && yellow != red && red != grey, 1, 1);
    check("hud_tyres: 0.79 green", cs_hud_tyre_colour(1, 0.79f) == green, 1, 1);
    check("hud_tyres: 0.80 yellow", cs_hud_tyre_colour(1, 0.80f) == yellow, 1, 1);
    check("hud_tyres: 1.24 yellow", cs_hud_tyre_colour(1, 1.24f) == yellow, 1, 1);
    check("hud_tyres: 1.25 red", cs_hud_tyre_colour(1, 1.25f) == red, 1, 1);
    check("hud_tyres: in the air grey, whatever slip", cs_hud_tyre_colour(0, 9.0f) == grey, 1, 1);
}

static void hud_line(void) {
    cs_hud_begin();
    cs_hud_add("IMPACT ");
    cs_hud_add_number(123);
    cs_hud_add(" KM/H");
    check("hud_line: text", strcmp(csHudLine, "IMPACT 123 KM/H"), 0, 0);
    check("hud_line: width grows with the text", cs_hud_width("WW") - cs_hud_width("W"), 8, 12);
    check("hud_line: a space has a width", cs_hud_width("A A") - 2 * cs_hud_width("A"), 3, 5);
    cs_hud_begin();
    for (int i = 0; i < 100; ++i) cs_hud_add("0123456789");
    check("hud_line: never longer than its buffer", strlen(csHudLine), sizeof csHudLine - 1, sizeof csHudLine - 1);
    cs_hud_begin();
    cs_hud_add_number(0);
    check("hud_line: 0", strcmp(csHudLine, "0"), 0, 0);
}

int main(void) {
    hud_key();
    hud_numbers();
    hud_bar();
    hud_tyres();
    hud_line();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
