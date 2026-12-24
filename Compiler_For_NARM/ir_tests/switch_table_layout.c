/* Regression: jump-table layout with stale label positions (2026-12-01).
 *
 * irAssemble() sized each TBB/TBH item, including a 4-byte B.W stub per
 * target placed before the table, from the previous layout round's label
 * positions. When branches ahead of the table grew in that round, the table
 * moved past the old position of the case block right after it; that block
 * counted as a backward target in the last round, the layout reserved a stub
 * that the encoder (with final positions) never emitted, and every label
 * after the table resolved 4 bytes late: case 0 of the GRAPHICS switch in
 * cs_row_set below skipped its address setup, and its "break" branched into
 * the middle of the epilogue's VPOP. Reduced from DRIVE LAB's Esc menu
 * (programs/car_sim/cs_menu_rows.tch); the padding puts the globals at the
 * large offsets that made the code before the table long enough.
 */

typedef unsigned int uint;
#define CS_CARS 2
#define CS_DRIVE_RWD 0
#define CS_LEVEL_MEDIUM 1
#define CS_GFX_MAP_PIXELS 48.0f
#define CS_GFX_DRAW_DISTANCE 190.0f
#define CS_GFX_CAR_SIZE 150.0f
struct CsCar {
    float pos[3];          // centre of mass, world
    float vel[3];
    float rot[9];          // rotation, row-major: columns are the car's right, up, forward
    float ang[3];          // angular velocity, world
    float wheelSpin[4];    // rad/s
    float wheelAngle[4];   // rad, for drawing
    float comp[4];         // spring compression (m); <= 0 means no ground contact
    float compPrev[4];
    float load[4];         // tyre load (N)
    float slipRatio[4];
    float slipTan[4];
    float steerTan[4];     // tan of each wheel's steering angle
    int contact[4];
    // Static friction: below CS_ANCHOR_SPEED a tyre sticks to the point where
    // it stopped (sideways always, lengthwise when braked) through a stiff
    // spring, until the force needs more than the grip allows. Without it,
    // slip-based forces (zero at zero slip) let a parked car creep downhill.
    float anchor[12];
    int anchored[4];
    float steer;           // smoothed steering, -1..1 (right positive)
    float throttle;
    float brake;
    int gear;
    float shiftTimer;
    float engineRpm;
    float engineTorque;
    float speed;           // forward speed, m/s (signed)
    int bodyHits;          // hull contacts in the last step
    float maxPenetration;
    float tcCut;           // traction control torque factor
    // Driver input, set by the game loop before each step.
    float inThrottle;
    float inBrake;
    float inSteer;
    int inHandbrake;
    int inReverseHold;     // steps the driver held brake at standstill
    // Collisions and sleeping (cs_collide.tch).
    float impact;          // largest speed change from a hit in the last step (m/s)
    int sleeping;          // at rest and not driven: not stepped until disturbed
    float restTime;
    uint paint;            // body colour 0xBBGGRR
    float prevPos[3];      // pose before this step's motion (wall entry side)
    float prevRot[9];
    // Setup (the Esc menu's VEHICLES tab); cs_apply_params() derives the
    // inertias, spring free lengths and per-wheel brake torques.
    float mass;
    float ixx;
    float iyy;
    float izz;
    float springF;
    float springR;
    float damp;            // damper scale (bump and rebound)
    float arbF;
    float arbR;
    float rideOffset;      // ride height change (m)
    float torqueScale;
    float redline;
    float finalDrive;
    float brakeScale;
    float brakeBias;       // front share of brake torque
    float brakeF;          // per wheel, from scale and bias
    float brakeR;
    float mu;
    float steerMax;        // tan of the low-speed lock
    int abs;
    int tc;
    int lsd;
    int drive;
    float rest[4];         // spring free length (m), from the static load
    float staticComp[4];   // static spring compression (m)
};
struct CsCar csCars[CS_CARS];
struct CsCar *csC;
#define csPos (&csC->pos[0])
#define csVel (&csC->vel[0])
#define csRot (&csC->rot[0])
#define csAng (&csC->ang[0])
#define csWheelSpin (&csC->wheelSpin[0])
#define csWheelAngle (&csC->wheelAngle[0])
#define csComp (&csC->comp[0])
#define csCompPrev (&csC->compPrev[0])
#define csLoad (&csC->load[0])
#define csSlipRatio (&csC->slipRatio[0])
#define csSlipTan (&csC->slipTan[0])
#define csSteerTan (&csC->steerTan[0])
#define csContact (&csC->contact[0])
#define csAnchor (&csC->anchor[0])
#define csAnchored (&csC->anchored[0])
#define csSteer (csC->steer)
#define csThrottle (csC->throttle)
#define csBrake (csC->brake)
#define csGear (csC->gear)
#define csShiftTimer (csC->shiftTimer)
#define csEngineRpm (csC->engineRpm)
#define csEngineTorque (csC->engineTorque)
#define csSpeed (csC->speed)
#define csBodyHits (csC->bodyHits)
#define csMaxPenetration (csC->maxPenetration)
#define csTcCut (csC->tcCut)
#define csInThrottle (csC->inThrottle)
#define csInBrake (csC->inBrake)
#define csInSteer (csC->inSteer)
#define csInHandbrake (csC->inHandbrake)
#define csInReverseHold (csC->inReverseHold)
#define csMass (csC->mass)
#define csIxx (csC->ixx)
#define csIyy (csC->iyy)
#define csIzz (csC->izz)
#define csSpringF (csC->springF)
#define csSpringR (csC->springR)
#define csDamp (csC->damp)
#define csArbF (csC->arbF)
#define csArbR (csC->arbR)
#define csRideOffset (csC->rideOffset)
#define csTorqueScale (csC->torqueScale)
#define csRedline (csC->redline)
#define csFinal (csC->finalDrive)
#define csBrakeScale (csC->brakeScale)
#define csBrakeBias (csC->brakeBias)
#define csBrakeF (csC->brakeF)
#define csBrakeR (csC->brakeR)
#define csMu (csC->mu)
#define csSteerMax (csC->steerMax)
#define csAbs (csC->abs)
#define csTc (csC->tc)
#define csLsd (csC->lsd)
#define csDrive (csC->drive)
#define csRest (&csC->rest[0])
#define csStaticComp (&csC->staticComp[0])
int csPad[1200];
int csWheelShape = 1;
int csStepHz = 240;
float csGfxMapPixels = 48.0f;
float csGfxDrawDistance = 190.0f;
int csGfxCapPlayer = 1;
int csGfxCapOther = 1;
float csGfxCarSize = 150.0f;
int csGfxShadows = 1;
int csGfxChecker = 1;
int wakes;
float cs_sin_slow(float x) { return x; }
float cs_clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
void cs_apply_params() { }
void cs_wake_all() { for (int i = 0; i < CS_CARS; ++i) { csCars[i].sleeping = 0; csCars[i].restTime = 0.0f; } ++wakes; }
float csStep; int csStepReset;
void cs_set_step_rate(int hz) { if (hz != 120) hz = 240; csStepHz = hz; csStep = 1.0f / (float)hz; csStepReset = 1; cs_wake_all(); }

// The Esc menu's three tabs as rows of controls, and what each row reads
// and writes. cs_menu.tch draws and drives them; this file has no GPU calls,
// so tests/physics_test.c includes it.
//
//   VEHICLES  the setup of one car (csMenuCar): 14 numbers, ABS, traction
//             control, limited-slip differential, drivetrain, paint swatches
//             and paint red/green/blue.
//   PHYSICS   WHEEL CONTACT (ray or tyre shape) and STEP RATE (240/120 Hz).
//   GRAPHICS  map detail, draw distance, the detail cap of your car and of
//             the other cars, the car detail switch size, shadows, checker.
//
// Every row is addressed as (tab, row); a value is read and written with
// cs_row_get/cs_row_set for a car (VEHICLES rows) and a part (the colour
// channel of PAINT RGB, the swatch of PAINT; otherwise 0). Setting clamps
// to the row's range, snaps to its step and applies the value at once.

#define CS_TAB_VEHICLES 0
#define CS_TAB_PHYSICS 1
#define CS_TAB_GRAPHICS 2
#define CS_TABS 3

#define CS_ROW_NUMBER 0
#define CS_ROW_SWITCH 1
#define CS_ROW_CHOICE 2
#define CS_ROW_SWATCH 3
#define CS_ROW_RGB 4

int csMenuTab;      // the tab shown
int csMenuCar;      // the car shown on VEHICLES

// ---- VEHICLES: each car's setup, in menu units --------------------------------------

#define CS_PARAMS 14
#define CS_VROW_ABS 14
#define CS_VROW_TC 15
#define CS_VROW_LSD 16
#define CS_VROW_DRIVE 17
#define CS_VROW_PAINT 18
#define CS_VROW_RGB 19
#define CS_VEHICLE_ROWS 20

float csCarParam[CS_CARS * CS_PARAMS];
float csParamDefault[CS_PARAMS] = {
    0.0f, 35.0f, 30.0f, 100.0f, 14.0f, 7.0f, 100.0f, 7000.0f, 3.90f, 100.0f, 65.0f, 1.05f, 1250.0f, 32.0f
};
float csParamMin[CS_PARAMS] = {
    -6.0f, 15.0f, 15.0f, 40.0f, 0.0f, 0.0f, 50.0f, 5000.0f, 2.50f, 40.0f, 40.0f, 0.50f, 800.0f, 15.0f
};
float csParamMax[CS_PARAMS] = {
    10.0f, 80.0f, 80.0f, 200.0f, 40.0f, 40.0f, 250.0f, 8000.0f, 5.50f, 150.0f, 80.0f, 1.60f, 2200.0f, 45.0f
};
float csParamStep[CS_PARAMS] = {
    1.0f, 1.0f, 1.0f, 5.0f, 1.0f, 1.0f, 5.0f, 250.0f, 0.05f, 5.0f, 1.0f, 0.05f, 25.0f, 1.0f
};
int csParamDecimals[CS_PARAMS] = { 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 2, 0, 0 };

#define CS_SWATCHES 10

// Paint presets, 0xBBGGRR: the two cars' own red and blue first.
uint cs_swatch(int k) {
    switch (k) {
    case 0: return 0x121accu;   // red
    case 1: return 0xc05a1eu;   // blue
    case 2: return 0xe6e6e6u;   // white
    case 3: return 0x262626u;   // black
    case 4: return 0xa8a8a8u;   // silver
    case 5: return 0x1ec8f0u;   // yellow
    case 6: return 0x1a74f0u;   // orange
    case 7: return 0x34a034u;   // green
    case 8: return 0x7a2e78u;   // purple
    }
    return 0x2a5c18u;            // racing green
}

// A car's own paint: red for the first, blue for the second, then the rest.
uint cs_default_paint(int car) { return cs_swatch(car % CS_SWATCHES); }

// Car car's menu values -> its physics parameters.
void cs_vehicle_apply(int car) {
    struct CsCar *keep = csC;
    csC = &csCars[car];
    float *v = &csCarParam[car * CS_PARAMS];
    csRideOffset = v[0] * 0.01f;
    csSpringF = v[1] * 1000.0f;
    csSpringR = v[2] * 1000.0f;
    csDamp = v[3] * 0.01f;
    csArbF = v[4] * 1000.0f;
    csArbR = v[5] * 1000.0f;
    csTorqueScale = v[6] * 0.01f;
    csRedline = v[7];
    csFinal = v[8];
    csBrakeScale = v[9] * 0.01f;
    csBrakeBias = v[10] * 0.01f;
    csMu = v[11];
    csMass = v[12];
    float a = v[13] * (3.1415927f / 180.0f);
    csSteerMax = cs_sin_slow(a) / cs_sin_slow(a + 1.5707963f);
    cs_apply_params();
    csC = keep;
    cs_wake_all();      // parked cars settle to the new setup
}

// ---- Rows ---------------------------------------------------------------------------------

int cs_tab_rows(int tab) {
    if (tab == CS_TAB_VEHICLES) return CS_VEHICLE_ROWS;
    if (tab == CS_TAB_PHYSICS) return 2;
    return 7;
}

int cs_row_kind(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) {
        if (row < CS_PARAMS) return CS_ROW_NUMBER;
        if (row <= CS_VROW_LSD) return CS_ROW_SWITCH;
        if (row == CS_VROW_DRIVE) return CS_ROW_CHOICE;
        if (row == CS_VROW_PAINT) return CS_ROW_SWATCH;
        return CS_ROW_RGB;
    }
    if (tab == CS_TAB_PHYSICS) return CS_ROW_CHOICE;
    if (row == 0 || row == 1 || row == 4) return CS_ROW_NUMBER;
    if (row == 2 || row == 3) return CS_ROW_CHOICE;
    return CS_ROW_SWITCH;
}

const char *cs_row_label(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) {
        switch (row) {
        case 0: return "RIDE HEIGHT CM";
        case 1: return "SPRING FRONT KN/M";
        case 2: return "SPRING REAR KN/M";
        case 3: return "DAMPING %";
        case 4: return "ANTI-ROLL FRONT KN/M";
        case 5: return "ANTI-ROLL REAR KN/M";
        case 6: return "ENGINE TORQUE %";
        case 7: return "REDLINE RPM";
        case 8: return "FINAL DRIVE RATIO";
        case 9: return "BRAKE FORCE %";
        case 10: return "BRAKE BIAS FRONT %";
        case 11: return "TYRE GRIP MU";
        case 12: return "MASS KG";
        case 13: return "STEERING LOCK DEG";
        case 14: return "ABS";
        case 15: return "TRACTION CONTROL";
        case 16: return "LIMITED SLIP DIFF";
        case 17: return "DRIVETRAIN";
        case 18: return "PAINT";
        }
        return "PAINT RGB";
    }
    if (tab == CS_TAB_PHYSICS) return row == 0 ? "WHEEL CONTACT" : "STEP RATE";
    switch (row) {
    case 0: return "MAP DETAIL PX";
    case 1: return "DRAW DISTANCE M";
    case 2: return "YOUR CAR";
    case 3: return "OTHER CARS";
    case 4: return "CAR DETAIL PX";
    case 5: return "SHADOWS";
    }
    return "GROUND CHECKER";
}

// Number rows' range, step and decimals (RGB channels: 0-255 by 1).
float cs_row_min(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) return row < CS_PARAMS ? csParamMin[row] : 0.0f;
    return row == 0 ? 16.0f : row == 1 ? 60.0f : 40.0f;
}

float cs_row_max(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) return row < CS_PARAMS ? csParamMax[row] : 255.0f;
    return row == 0 ? 128.0f : row == 1 ? 300.0f : 400.0f;
}

float cs_row_step(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) return row < CS_PARAMS ? csParamStep[row] : 1.0f;
    return row == 0 ? 8.0f : 10.0f;
}

int cs_row_decimals(int tab, int row) {
    if (tab == CS_TAB_VEHICLES && row < CS_PARAMS) return csParamDecimals[row];
    return 0;
}

int cs_row_choices(int tab, int row) {
    if (tab == CS_TAB_VEHICLES) return 3;          // drivetrain
    if (tab == CS_TAB_PHYSICS) return 2;
    return 3;                                      // detail caps
}

const char *cs_row_choice(int tab, int row, int k) {
    if (tab == CS_TAB_VEHICLES) return k == 0 ? "RWD" : k == 1 ? "FWD" : "AWD";
    if (tab == CS_TAB_PHYSICS) {
        if (row == 0) return k == 0 ? "RAY" : "SHAPE";
        return k == 0 ? "240 HZ" : "120 HZ";
    }
    return k == 0 ? "LOW" : k == 1 ? "MEDIUM" : "HIGH";
}

float cs_row_get(int tab, int row, int car, int part) {
    if (tab == CS_TAB_VEHICLES) {
        struct CsCar *c = &csCars[car];
        if (row < CS_PARAMS) return csCarParam[car * CS_PARAMS + row];
        if (row == CS_VROW_ABS) return (float)c->abs;
        if (row == CS_VROW_TC) return (float)c->tc;
        if (row == CS_VROW_LSD) return (float)c->lsd;
        if (row == CS_VROW_DRIVE) return (float)c->drive;
        if (row == CS_VROW_PAINT) {
            for (int k = 0; k < CS_SWATCHES; ++k) if (cs_swatch(k) == c->paint) return (float)k;
            return -1.0f;
        }
        return (float)((c->paint >> (part * 8)) & 255u);
    }
    if (tab == CS_TAB_PHYSICS) return row == 0 ? (float)csWheelShape : (csStepHz == 120 ? 1.0f : 0.0f);
    switch (row) {
    case 0: return csGfxMapPixels;
    case 1: return csGfxDrawDistance;
    case 2: return (float)csGfxCapPlayer;
    case 3: return (float)csGfxCapOther;
    case 4: return csGfxCarSize;
    case 5: return (float)csGfxShadows;
    }
    return (float)csGfxChecker;
}

int cs_round(float v) { return (int)(v < 0.0f ? v - 0.5f : v + 0.5f); }

// v clamped to the number row's range and snapped to its step.
float cs_row_snap(int tab, int row, float v) {
    float lo = cs_row_min(tab, row), hi = cs_row_max(tab, row), step = cs_row_step(tab, row);
    v = cs_clampf(v, lo, hi);
    v = (float)cs_round(v / step) * step;
    return cs_clampf(v, lo, hi);
}

void cs_row_set(int tab, int row, int car, int part, float v) {
    int kind = cs_row_kind(tab, row);
    if (kind == CS_ROW_NUMBER || kind == CS_ROW_RGB) v = cs_row_snap(tab, row, v);
    int on = v != 0.0f;
    int pick = cs_round(v);
    if (kind == CS_ROW_CHOICE) {
        if (pick < 0) pick = 0;
        if (pick >= cs_row_choices(tab, row)) pick = cs_row_choices(tab, row) - 1;
    }
    if (tab == CS_TAB_VEHICLES) {
        struct CsCar *c = &csCars[car];
        if (row < CS_PARAMS) {
            csCarParam[car * CS_PARAMS + row] = v;
            cs_vehicle_apply(car);
            return;
        }
        if (row == CS_VROW_ABS) c->abs = on;
        else if (row == CS_VROW_TC) c->tc = on;
        else if (row == CS_VROW_LSD) c->lsd = on;
        else if (row == CS_VROW_DRIVE) c->drive = pick;
        else if (row == CS_VROW_PAINT) {
            if (part >= 0 && part < CS_SWATCHES) c->paint = cs_swatch(part);
        } else if (part >= 0 && part < 3) {
            uint shift = (uint)(part * 8);
            c->paint = (c->paint & ~(255u << shift)) | ((uint)cs_round(v) << shift);
        }
        return;
    }
    if (tab == CS_TAB_PHYSICS) {
        if (row == 0) { csWheelShape = pick; cs_wake_all(); }   // parked cars settle on the new contact
        else cs_set_step_rate(pick == 1 ? 120 : 240);
        return;
    }
    switch (row) {
    case 0: csGfxMapPixels = v; break;
    case 1: csGfxDrawDistance = v; break;
    case 2: csGfxCapPlayer = pick; break;
    case 3: csGfxCapOther = pick; break;
    case 4: csGfxCarSize = v; break;
    case 5: csGfxShadows = on; break;
    default: csGfxChecker = on; break;
    }
}

// DEFAULTS on a tab: VEHICLES resets car car only (setup and paint).
void cs_tab_defaults(int tab, int car) {
    if (tab == CS_TAB_VEHICLES) {
        for (int i = 0; i < CS_PARAMS; ++i) csCarParam[car * CS_PARAMS + i] = csParamDefault[i];
        struct CsCar *c = &csCars[car];
        c->abs = 0; c->tc = 0; c->lsd = 1;
        c->drive = CS_DRIVE_RWD;
        c->paint = cs_default_paint(car);
        cs_vehicle_apply(car);
    } else if (tab == CS_TAB_PHYSICS) {
        csWheelShape = 1;
        cs_set_step_rate(240);
    } else {
        csGfxMapPixels = CS_GFX_MAP_PIXELS;
        csGfxDrawDistance = CS_GFX_DRAW_DISTANCE;
        csGfxCapPlayer = CS_LEVEL_MEDIUM;
        csGfxCapOther = CS_LEVEL_MEDIUM;
        csGfxCarSize = CS_GFX_CAR_SIZE;
        csGfxShadows = 1;
        csGfxChecker = 1;
    }
}

// Everything to its defaults: every car, physics and graphics.
void cs_menu_defaults_all() {
    for (int i = 0; i < CS_CARS; ++i) cs_tab_defaults(CS_TAB_VEHICLES, i);
    cs_tab_defaults(CS_TAB_PHYSICS, 0);
    cs_tab_defaults(CS_TAB_GRAPHICS, 0);
}


int main(void) {
    csC = &csCars[0];
    cs_menu_defaults_all();
    cs_row_set(2, 0, 0, 0, 56.0f);  if (csGfxMapPixels != 56.0f) return 10;
    cs_row_set(2, 1, 0, 0, 200.0f); if (csGfxDrawDistance != 200.0f) return 11;
    cs_row_set(2, 2, 0, 0, 2.0f);   if (csGfxCapPlayer != 2) return 12;
    cs_row_set(2, 3, 0, 0, 0.0f);   if (csGfxCapOther != 0) return 13;
    cs_row_set(2, 4, 0, 0, 200.0f); if (csGfxCarSize != 200.0f) return 14;
    cs_row_set(2, 5, 0, 0, 0.0f);   if (csGfxShadows != 0) return 15;
    cs_row_set(2, 6, 0, 0, 0.0f);   if (csGfxChecker != 0) return 16;
    cs_row_set(1, 1, 0, 0, 1.0f);   if (csStepHz != 120) return 17;
    cs_row_set(0, 12, 1, 0, 2000.0f); if (csCars[1].mass != 2000.0f || csCars[0].mass != 1250.0f) return 18;
    cs_row_set(0, 19, 1, 2, 18.0f); if (((csCars[1].paint >> 16) & 255u) != 18u) return 19;
    return 0;
}
