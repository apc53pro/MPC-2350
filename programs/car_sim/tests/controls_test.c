// Host checks of DRIVE LAB's key bindings (cs_controls.tch).
//
//   gcc -O2 -std=c99 -I. tests/controls_test.c -o controls_test -lm && ./controls_test
//
// (from programs/car_sim).
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;
#include "../cs_controls.tch"

static int failures;
static void check(const char *what, double value, double lo, double hi) {
    int ok = value >= lo && value <= hi;
    if (!ok) ++failures;
    printf("%-58s %10.3f [%g .. %g] %s\n", what, value, lo, hi, ok ? "ok" : "FAIL");
}

static int distinct(void) {
    for (int a = 0; a < CS_ACTIONS; ++a)
        for (int b = a + 1; b < CS_ACTIONS; ++b) if (csBind[a] == csBind[b]) return 0;
    return 1;
}

static void controls_defaults(void) {
    cs_bind_defaults();
    int refused = 0;
    for (int a = 0; a < CS_ACTIONS; ++a) if (!cs_bind_allowed(csBind[a])) ++refused;
    check("controls_defaults: 25 actions", CS_ACTIONS, 25, 25);
    check("controls_defaults: Q for items", csBind[CS_ACT_ITEM], 0x14, 0x14);
    check("controls_defaults: all different", distinct(), 1, 1);
    check("controls_defaults: all allowed", refused, 0, 0);
    check("controls_defaults: throttle is W", csBind[CS_ACT_THROTTLE], 0x1a, 0x1a);
    check("controls_defaults: brake is S", csBind[CS_ACT_BRAKE], 0x16, 0x16);
    check("controls_defaults: ignition is E", csBind[CS_ACT_IGNITION], 0x08, 0x08);
    check("controls_defaults: stick is the right button", csBind[CS_ACT_STICK], 0x102, 0x102);
    check("controls_defaults: lock is L", csBind[CS_ACT_LOCK30], 0x0f, 0x0f);
    check("controls_defaults: enter/exit is F", csBind[CS_ACT_USE], 9, 9);
    check("controls_defaults: run is left Shift", csBind[CS_ACT_RUN], 0xe1, 0xe1);
    check("controls_defaults: crouch is left Ctrl", csBind[CS_ACT_CROUCH], 0xe0, 0xe0);
    check("controls_defaults: ragdoll is G", csBind[CS_ACT_RAGDOLL], 10, 10);
}

static void controls_names(void) {
    int unnamed = 0, longName = 0, odd = 0, same = 0;
    char names[300][16];
    int count = 0;
    for (int code = 0; code < 0x200; ++code) {
        if (!cs_bind_allowed(code)) continue;
        const char *n = cs_bind_name(code);
        if (!n[0]) ++unnamed;
        if (strlen(n) > 9) { ++longName; printf("  long: %s\n", n); }
        for (int i = 0; n[i]; ++i) if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-.:%+ ", n[i])) ++odd;
        for (int k = 0; k < count; ++k) if (strcmp(names[k], n) == 0) { ++same; printf("  twice: %s\n", n); }
        strcpy(names[count++], n);
    }
    check("controls_names: keys that can be bound", count, 90, 200);
    check("controls_names: without a name", unnamed, 0, 0);
    check("controls_names: longer than 9", longName, 0, 0);
    check("controls_names: not drawable", odd, 0, 0);
    check("controls_names: the same name twice", same, 0, 0);
    check("controls_names: W", strcmp(cs_bind_name(0x1a), "W"), 0, 0);
    check("controls_names: 0", strcmp(cs_bind_name(0x27), "0"), 0, 0);
    check("controls_names: F12", strcmp(cs_bind_name(0x45), "F12"), 0, 0);
    check("controls_names: the right button", strcmp(cs_bind_name(0x102), "R MOUSE"), 0, 0);
    int bad = 0;
    for (int a = 0; a < CS_ACTIONS; ++a) {
        if (strlen(cs_act_label(a)) < 4 || strlen(cs_act_label(a)) > 25 || !cs_act_key(a)[0]) ++bad;
        for (int b = a + 1; b < CS_ACTIONS; ++b) if (strcmp(cs_act_key(a), cs_act_key(b)) == 0) ++bad;
    }
    check("controls_names: actions with bad names", bad, 0, 0);
}

static void controls_refused(void) {
    static const int codes[] = { 0x29, 0x3a, 0x3c, 0x1e, 0x22, 0x26, 0xe2, 0xe6, 0xe3, 0xe7, 0x101, 0, 1, 3, -1, 0xff, 0x100, 0x103, 0x120, 0x40000 };
    int allowed = 0, changed = 0;
    cs_bind_defaults();
    for (int i = 0; i < (int)(sizeof codes / sizeof codes[0]); ++i) {
        if (cs_bind_allowed(codes[i])) { ++allowed; printf("  allowed: %x\n", codes[i]); }
        if (cs_bind_set(CS_ACT_THROTTLE, codes[i]) || csBind[CS_ACT_THROTTLE] != 0x1a) ++changed;
    }
    check("controls_refused: none allowed", allowed, 0, 0);
    check("controls_refused: none changes the binding", changed, 0, 0);
    check("controls_refused: the middle button is allowed", cs_bind_allowed(0x104), 1, 1);
    check("controls_refused: an action that does not exist", cs_bind_set(CS_ACTIONS, 0x09), 0, 0);
}

static void controls_set(void) {
    cs_bind_defaults();
    check("controls_set: throttle to S", cs_bind_set(CS_ACT_THROTTLE, 0x16), 1, 1);
    check("controls_set: throttle is S", csBind[CS_ACT_THROTTLE], 0x16, 0x16);
    check("controls_set: brake got W", csBind[CS_ACT_BRAKE], 0x1a, 0x1a);
    check("controls_set: to a free key", cs_bind_set(CS_ACT_RESET, 0x2a), 1, 1);
    check("controls_set: reset is Backspace", csBind[CS_ACT_RESET], 0x2a, 0x2a);
    check("controls_set: to its own key", cs_bind_set(CS_ACT_RESET, 0x2a), 1, 1);
    check("controls_set: still Backspace", csBind[CS_ACT_RESET], 0x2a, 0x2a);
    check("controls_set: all different", distinct(), 1, 1);
    // A state bitmap of held mouse buttons and one held key.
    csBindButtons = 4;
    cs_bind_set(CS_ACT_THROTTLE, 0x104);
    check("controls_set: a held mouse button counts as down", cs_bind_button_down(csBind[CS_ACT_THROTTLE]), 1, 1);
    csBindButtons = 2;
    check("controls_set: another button does not", cs_bind_button_down(csBind[CS_ACT_THROTTLE]), 0, 0);
}

int main(void) {
    controls_defaults();
    controls_names();
    controls_refused();
    controls_set();
    printf(failures ? "FAIL: %d checks\n" : "PASS: all checks\n", failures);
    return failures ? 1 : 0;
}
