// Host checks of DRIVE LAB's gear stick (cs_stick.tch): the gate, the gears
// and the mouse routing.
//
//   gcc -O2 -std=c99 -I.. tests/stick_test.c -o stick_test -lm && ./stick_test
//
// (from programs/car_sim). Mouse counts: dx right, dy down (away from the
// player is negative).
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;
#define CS_HOT
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_stick.tch"

static int failures;
static void check(const char *what, double value, double lo, double hi) {
    int ok = value >= lo && value <= hi;
    if (!ok) ++failures;
    printf("%-58s %10.3f [%g .. %g] %s\n", what, value, lo, hi, ok ? "ok" : "FAIL");
}

static struct CsStick s;
// The stick at (x, y), as it would have got there.
static void at(float x, float y) {
    s.x = x;
    s.y = y;
    s.column = fabsf(y) > CS_STICK_PLAY_Y ? (int)(x + 0.5f) : -1;
}
static int gear(void) { return cs_stick_gear(&s); }
#define T ((float)CS_STICK_COUNTS)

static void stick_gate_path(void) {
    at(1, 0);
    check("stick_gate_path: start is neutral", gear(), CS_GEAR_N, CS_GEAR_N);
    cs_stick_move(&s, 0, -T);
    check("stick_gate_path: up one travel is 1st", gear(), 1, 1);
    cs_stick_move(&s, 0, 2 * T);
    check("stick_gate_path: down two is 2nd", gear(), 2, 2);
    cs_stick_move(&s, 0, -T);
    check("stick_gate_path: up to the rail is neutral", gear(), CS_GEAR_N, CS_GEAR_N);
    cs_stick_move(&s, T, 0);
    cs_stick_move(&s, 0, -T);
    check("stick_gate_path: right one column and up is 3rd", gear(), 3, 3);
    cs_stick_move(&s, 0, 2 * T);
    check("stick_gate_path: down is 4th", gear(), 4, 4);
    cs_stick_move(&s, 0, -T);
    cs_stick_move(&s, T, 0);
    cs_stick_move(&s, 0, -T);
    check("stick_gate_path: 5th", gear(), 5, 5);
    cs_stick_move(&s, 0, 2 * T);
    check("stick_gate_path: 6th", gear(), 6, 6);
    // The same motion in many small pieces ends in the same place.
    at(1, 0);
    for (int i = 0; i < CS_STICK_COUNTS; ++i) cs_stick_move(&s, 0, -1);
    check("stick_gate_path: up in single counts is 1st", gear(), 1, 1);
    check("stick_gate_path: y after them", s.y, 0.99, 1.0);
    check("stick_gate_path: the baseline is 50 counts", CS_STICK_COUNTS, 50, 50);
}

static void stick_blocked(void) {
    at(0, 0);
    cs_stick_move(&s, 0, 300);
    check("stick_blocked: down in column 0 stays N", gear(), CS_GEAR_N, CS_GEAR_N);
    check("stick_blocked: y is the rail's play", s.y, -CS_STICK_PLAY_Y, -CS_STICK_PLAY_Y);
    check("stick_blocked: still on the rail", s.column, -1, -1);
    at(1, 0);
    cs_stick_move(&s, -900, 0);
    check("stick_blocked: the rail ends at column 0", s.x, -CS_STICK_PLAY_X, -CS_STICK_PLAY_X);
    cs_stick_move(&s, 9000, 0);
    check("stick_blocked: the rail ends at column 3", s.x, 3 + CS_STICK_PLAY_X, 3 + CS_STICK_PLAY_X);
    cs_stick_move(&s, 0, -9000);
    check("stick_blocked: the column ends at 1", s.y, 1, 1);
    check("stick_blocked: 5th", gear(), 5, 5);
}

static void stick_threshold(void) {
    at(2, 0.69f);
    check("stick_threshold: y = 0.69 is N", gear(), CS_GEAR_N, CS_GEAR_N);
    at(2, 0.70f);
    check("stick_threshold: y = 0.70 is 3rd", gear(), 3, 3);
    at(2, -0.69f);
    check("stick_threshold: y = -0.69 is N", gear(), CS_GEAR_N, CS_GEAR_N);
    at(2, -0.70f);
    check("stick_threshold: y = -0.70 is 4th", gear(), 4, 4);
}

static void stick_r(void) {
    at(1, 0);
    cs_stick_move(&s, -T, 0);
    cs_stick_move(&s, 0, -T);
    check("stick_r: left then up is R", gear(), CS_GEAR_R, CS_GEAR_R);
}

static void stick_sloppy_hand(void) {
    // Never sideways with a gear still in, whatever one frame's motion is.
    at(1, 1);
    cs_stick_move(&s, 300, 300);
    check("stick_sloppy_hand: one big diagonal ends in column 1 or on the rail", s.column == 1 || s.column == -1, 1, 1);
    // A straight pull with a little sideways wobble is 1st to 2nd.
    at(1, 1);
    for (int i = 0; i < 30; ++i) cs_stick_move(&s, i & 1 ? 3 : -3, 4);
    check("stick_sloppy_hand: wobbly pull from 1st is 2nd", gear(), 2, 2);
    // A hand rarely pulls straight: 1st to 2nd with a constant drift.
    at(1, 1);
    for (int i = 0; i < 30; ++i) cs_stick_move(&s, 1, 4);
    check("stick_sloppy_hand: drifting pull from 1st is 2nd", gear(), 2, 2);
    // 2nd to 3rd: up to the rail, right, up.
    at(1, -1);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 0, -4);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 4, -1);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 0, -4);
    check("stick_sloppy_hand: 2nd, across, up is 3rd", gear(), 3, 3);
    // 2nd to 3rd in one diagonal: it crosses at the rail.
    at(1, -1);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 2, -4);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 4, -2);
    for (int i = 0; i < 13; ++i) cs_stick_move(&s, 0, -4);
    check("stick_sloppy_hand: 2nd to 3rd diagonally", gear(), 3, 3);
}

static void stick_play_x(void) {
    at(2, 1);
    cs_stick_move(&s, 1000, 0);
    check("stick_play_x: 3rd pushed right", s.x, 2.14, 2.1501);
    check("stick_play_x: still 3rd", gear(), 3, 3);
    cs_stick_move(&s, -2000, 0);
    check("stick_play_x: 3rd pushed left", s.x, 1.8499, 1.86);
    check("stick_play_x: still 3rd", gear(), 3, 3);
    // Entering from within the play does not centre it.
    at(2.1f, 0);
    cs_stick_move(&s, 0, -T);
    check("stick_play_x: 3rd from x = 2.1", gear(), 3, 3);
    check("stick_play_x: and x stays there", s.x, 2.099, 2.101);
    // Half way up a column it has the same play.
    at(2, 0.4f);
    cs_stick_move(&s, 1000, 0);
    check("stick_play_x: the same at y = 0.4", s.x, 2.14, 2.1501);
}

static void stick_play_y(void) {
    at(1.5f, 0);
    cs_stick_move(&s, 0, -20);
    check("stick_play_y: pushed up between columns", s.y, 0, 0.1001);
    at(1.5f, 0);
    cs_stick_move(&s, 0, 20);
    check("stick_play_y: pulled down between columns", s.y, -0.1001, 0);
    float before = s.x;
    cs_stick_move(&s, -10, 0);
    check("stick_play_y: x still moves", before - s.x, 0.19, 0.21);
    check("stick_play_y: |y| within the play", fabs(s.y), 0, 0.1001);
    at(1, 0);
    cs_stick_move(&s, 0, -4);
    check("stick_play_y: 4 counts on the rail move y", s.y, 0.079, 0.081);
    check("stick_play_y: which is still the rail", cs_stick_state(&s), CS_STICK_NEUTRAL, CS_STICK_NEUTRAL);
}

static void stick_no_cross(void) {
    at(1, 1);
    for (int i = 0; i < 1000; ++i) cs_stick_move(&s, 40, -3);
    check("stick_no_cross: pushed right in 1st stays 1st", gear(), 1, 1);
    at(1, 0.15f);
    for (int i = 0; i < 1000; ++i) cs_stick_move(&s, 40, -3);
    check("stick_no_cross: just off the rail too", s.column, 1, 1);
}

static void stick_funnel(void) {
    at(1.4f, 0);
    cs_stick_move(&s, 0, -60);
    check("stick_funnel: up from x = 1.4 is column 1", s.column, 1, 1);
    at(1.3f, 0);
    for (int i = 0; i < 60; ++i) {
        cs_stick_move(&s, 0, -1);
        if (s.column == 2) break;
    }
    check("stick_funnel: up from x = 1.3 is column 1", s.column, 1, 1);
    check("stick_funnel: and 1st", gear(), 1, 1);
    at(1.7f, 0);
    cs_stick_move(&s, 0, -100);
    check("stick_funnel: up from x = 1.7 is 3rd", gear(), 3, 3);
}

// Single counts up from the rail until a gear is in.
static int counts_to_gear(float percent) {
    int n = 0;
    csStickSens = percent;
    at(1, 0);
    while (gear() == CS_GEAR_N && n < 10000) { cs_stick_move(&s, 0, -1); ++n; }
    csStickSens = 100.0f;
    return n;
}

static void stick_sensitivity(void) {
    int full = counts_to_gear(100);
    check("stick_sensitivity: 100 % needs 35 counts", full, 35, 36);
    check("stick_sensitivity: 25 % needs 4 times them", counts_to_gear(25), 4 * full - 4, 4 * full + 1);
    check("stick_sensitivity: 400 % a quarter", counts_to_gear(400), full / 4, full / 4 + 1);
    static const int percents[3] = { 25, 100, 400 };
    for (int p = 0; p < 3; ++p) {
        float t = T * 100.0f / (float)percents[p];
        int reached = 0;
        csStickSens = (float)percents[p];
        for (int column = 0; column < 4; ++column) {
            for (int up = 0; up < 2; ++up) {
                at(1, 0);
                cs_stick_move(&s, (float)(column - 1) * t, 0);
                cs_stick_move(&s, 0, up ? -t : t);
                int want = column == 0 ? (up ? CS_GEAR_R : CS_GEAR_N) : column * 2 - up;
                if (gear() == want) ++reached;
            }
        }
        csStickSens = 100.0f;
        check("stick_sensitivity: every gear is reachable", reached, 8, 8);
    }
}

// Whether the stick is inside the gate.
static int inside(void) {
    if (s.column < 0) return fabsf(s.y) <= CS_STICK_PLAY_Y + 1e-4f && s.x >= -CS_STICK_PLAY_X - 1e-4f && s.x <= 3 + CS_STICK_PLAY_X + 1e-4f;
    return fabsf(s.x - (float)s.column) <= CS_STICK_PLAY_X + 1e-4f && s.y <= 1 && s.y >= (s.column ? -1 : -CS_STICK_PLAY_Y);
}

static void stick_no_wall_jump(void) {
    csStickSens = 400;
    at(0, 1);
    cs_stick_move(&s, 9000, -9000);
    check("stick_no_wall_jump: out of R only through the rail", s.column, 0, 0);
    at(0, 1);
    cs_stick_move(&s, 9000, 100);
    check("stick_no_wall_jump: a flat motion in R stays in column 0", s.column == 0 || s.column == -1, 1, 1);
    // A random walk never leaves the gate, nor changes column off the rail.
    unsigned seed = 1;
    int outside = 0, jumped = 0;
    for (int i = 0; i < 100000; ++i) {
        seed = seed * 1103515245u + 12345u;
        int before = s.column;
        float y = s.y;
        cs_stick_move(&s, (float)((int)(seed >> 16 & 63) - 32) * 0.05f, (float)((int)(seed >> 24 & 63) - 32) * 0.05f);
        if (!inside()) ++outside;
        if (before >= 0 && s.column >= 0 && before != s.column && fabsf(y) > 0.3f) ++jumped;
    }
    csStickSens = 100;
    check("stick_no_wall_jump: never outside the gate", outside, 0, 0);
    check("stick_no_wall_jump: never across a wall", jumped, 0, 0);
}

static void stick_state(void) {
    at(2, 0);
    check("stick_state: the rail is neutral", cs_stick_state(&s), CS_STICK_NEUTRAL, CS_STICK_NEUTRAL);
    at(2, 0.4f);
    check("stick_state: y = 0.4 is loose", cs_stick_state(&s), CS_STICK_LOOSE, CS_STICK_LOOSE);
    at(2, 0.8f);
    check("stick_state: y = 0.8 is engaged", cs_stick_state(&s), CS_STICK_ENGAGED, CS_STICK_ENGAGED);
    int wrong = 0;
    for (int c = 0; c < 4; ++c)
        for (int i = c ? -100 : -10; i <= 100; ++i) {
            at((float)c, (float)i * 0.01f);
            if ((cs_stick_state(&s) == CS_STICK_ENGAGED) != (gear() != CS_GEAR_N)) ++wrong;
        }
    check("stick_state: engaged exactly when a gear is in", wrong, 0, 0);
}

static void stick_release_on_menu(void) {
    float cx = -1, cy = -1;
    at(1, 1);
    cs_stick_input(&s, 0, 50, 60, &cx, &cy);
    check("stick_release_on_menu: released, the camera gets dx", cx, 50, 50);
    check("stick_release_on_menu: and dy", cy, 60, 60);
    check("stick_release_on_menu: stick unchanged", s.x == 1 && s.y == 1, 1, 1);
    check("stick_release_on_menu: gear unchanged", gear(), 1, 1);
    cs_stick_input(&s, 1, 0, 2 * T, &cx, &cy);
    check("stick_release_on_menu: held, the camera gets nothing", cx == 0 && cy == 0, 1, 1);
    check("stick_release_on_menu: held, the stick moved to 2nd", gear(), 2, 2);
}

static void stick_stays(void) {
    float cx, cy;
    at(1, 0);
    cs_stick_input(&s, 1, 0, -T, &cx, &cy);
    for (int i = 0; i < 100; ++i) cs_stick_input(&s, 0, 0, 0, &cx, &cy);
    check("stick_stays: still 1st after release", gear(), 1, 1);
    // Half way along a column it stays there too (no spring).
    at(1, 0.4f);
    for (int i = 0; i < 100; ++i) cs_stick_input(&s, 1, 0, 0, &cx, &cy);
    check("stick_stays: y = 0.4 stays", s.y, 0.4f, 0.4f);
}

static void stick_reset(void) {
    for (int i = 0; i < CS_CARS; ++i) { csSticks[i].x = 3; csSticks[i].y = 1; csSticks[i].column = 3; }
    cs_stick_neutral(&csSticks[0]);
    check("stick_reset: neutral is x = 1, y = 0", csSticks[0].x == 1 && csSticks[0].y == 0 && csSticks[0].column == -1, 1, 1);
    check("stick_reset: the other car's stick stays", cs_stick_gear(&csSticks[1]), 5, 5);
}

int main(void) {
    stick_gate_path();
    stick_blocked();
    stick_threshold();
    stick_r();
    stick_sloppy_hand();
    stick_play_x();
    stick_play_y();
    stick_no_cross();
    stick_funnel();
    stick_sensitivity();
    stick_no_wall_jump();
    stick_state();
    stick_release_on_menu();
    stick_stays();
    stick_reset();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
