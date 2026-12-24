// gcc -O2 -std=c99 tests/human_test.c -o human_test -lm
#include <assert.h>
#include <math.h>
#include <stdio.h>
typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_human.tch"

static void advance(float seconds) {
    int steps = (int)roundf(seconds*csStepHz);
    for (int s = 0; s < steps; ++s) {
        cs_world_step(csStep);
        cs_human_step(csStep);
        for (int i = 0; i < CS_JOINTS; ++i)
            for (int d = 0; d < 3; ++d)
                assert(isfinite(csBody[i].p[d]) && isfinite(csBody[i].v[d]));
    }
}

static void check_skeleton(void) {
    for (int i = 0; i < CS_BONES; ++i) {
        const float *a = csBody[csEnds[i*2]].p, *b = csBody[csEnds[i*2+1]].p;
        float dx = a[0]-b[0], dy = a[1]-b[1], dz = a[2]-b[2];
        assert(fabsf(sqrtf(dx*dx + dy*dy + dz*dz) - csLengths[i]) < 0.015f);
    }
    for (int i = 0; i < CS_JOINTS; ++i) {
        float n[3];
        struct CsJoint *j = &csBody[i];
        assert(j->p[1] >= cs_ground(j->p[0], j->p[2], n) + j->radius - 0.001f);
    }
}

static void park_cars(void) {
    csActive = 0;
    csC = &csCars[1];
    cs_car_reset(-110,20,1,0);
    cs_engine_off(csC);
    csInHandbrake = 1;
    csC = &csCars[0];
    cs_car_reset(0,0,0,1);
    csInHandbrake = 1;
    cs_park(csC);
}

static void motion(void) {
    const float *hip = csBody[CS_PELVIS].p, *head = csBody[CS_HEAD].p;
    cs_human_spawn(10,0,0,1);
    advance(3);
    check_skeleton();
    assert(csGrounded && !csLimp && fabsf(hip[0]-10) < 0.02f && fabsf(hip[2]) < 0.02f);
    assert(head[1] > 1.65f && head[1] < 1.75f);
    assert(csCars[0].sleeping && csCars[1].sleeping);
    cs_human_move(1,1,0);
    advance(2);
    float dx = hip[0]-10, dz = hip[2];
    assert(dx > 3.3f && dz > 3.3f && hypotf(dx,dz) < 5.35f);
    assert(fabsf(csBody[CS_FOOT].p[2]-csBody[CS_FOOT+1].p[2]) > 0.08f);
    cs_human_move(1,0,1);
    advance(2);
    assert(hip[2]-dz > 9.8f);
    cs_human_move(0,0,0);
    advance(1);
    csJump = 1;
    advance(0.4f);
    assert(!csGrounded && hip[1] > 1.75f && hip[1] < 2.0f);
    csJump = 1;  // no double jump
    advance(0.95f);
    assert(csGrounded && fabsf(hip[1]-0.94f) < 0.01f);
    csDuck = 1;
    advance(1);
    assert(head[1] < 1.4f && csBody[CS_KNEE].p[2] > hip[2]+0.25f);
    check_skeleton();
    csDuck = 0;
    advance(1);
    assert(csGrounded && head[1] > 1.65f);
    cs_human_spawn(-25,49,0,1);
    cs_human_move(1,0,0);
    advance(3);
    assert(hip[2] > 55 && hip[1] > 1.0f);
    check_skeleton();
    cs_human_spawn(60,5,0,1);
    cs_human_move(1,0,1);
    advance(5);
    assert(hip[1] > 5.6f && !csLimp);
    advance(5);
    assert(hip[1] < 1.0f && csGrounded);
}

static void contacts(void) {
    const float *hip = csBody[CS_PELVIS].p, *head = csBody[CS_HEAD].p;
    // Walking into the wall is recoverable. At a sprint the feet stop
    // before the body does, and the player falls without pressing G.
    cs_human_spawn(-110,58,0,1);
    cs_human_move(1,0,0);
    advance(3);
    assert(!csLimp && hip[2] > 61.2f && hip[2] < 61.5f);
    cs_human_spawn(-110,58,0,1);
    cs_human_move(1,0,1);
    advance(3);
    assert(csLimp && hip[2] < 61.5f && hip[1] < 0.75f);
    cs_human_spawn(0,-5,0,1);
    cs_human_move(1,0,1);
    advance(2);
    assert(hip[2] < csPos[2]-CS_BOX_HZ && hip[2] > -2.5f);
    cs_human_spawn(-1.42f,0,1,0);
    csHumanPitch = 0.55f;  // reach below the rounded roof edge
    csHandsUp = 1;
    advance(0.25f);
    for (int i = CS_HAND; i < CS_JOINTS; ++i) {
        assert(csBody[i].p[0] > -1.1f);
        assert(csBody[i].p[0] <= csPos[0]-CS_BOX_HX-0.07f);
    }
    // Fall beside the driver's side and get up without catching a knee.
    cs_human_spawn(-3.05f,-2.8f,0.78f,0.62578f);
    cs_human_move(1,0,0);
    advance(0.65f);
    cs_human_move(0,0,0);
    cs_human_drop();
    advance(2.45f);
    assert(hip[1] < 0.35f && head[1] < 0.5f && cs_human_car() == -1);
    check_skeleton();
    cs_human_rise();
    advance(1.6f);
    assert(csGrounded && cs_human_car() == 0 && fabsf(hip[1]-0.94f) < 0.02f);
    check_skeleton();
    // Hard landing and a car strike both turn off the motors.
    cs_human_spawn(8,0,0,1);
    for (int i = 0; i < CS_JOINTS; ++i) csBody[i].p[1] += 4.0f;
    advance(1);
    assert(csLimp);
    advance(2);
    assert(csLimp && head[1] < 0.5f);
    cs_human_spawn(0,5,0,-1);
    cs_car_reset(0,0,0,1);
    csInHandbrake = 0;
    csVel[2] = 15;
    advance(0.30f);
    assert(csLimp && hip[2] > 6.0f && csVel[2] < 14.6f);
    advance(2);
}

static void balance(void) {
    for (int hard = 0; hard <= 1; ++hard) {
        cs_human_spawn(10,0,0,1);
        advance(0.3f);
        // Same horizontal blow applied to the upper body at two speeds.
        for (int i = CS_CHEST; i < CS_JOINTS; ++i)
            if (i <= CS_HEAD || i >= CS_SHOULDER) csBody[i].v[2] += hard ? 6.0f : 3.0f;
        float peak = 0.0f;
        for (int i = 0; i < csStepHz/2; ++i) {
            advance(csStep);
            peak = fmaxf(peak,csStumble);
        }
        advance(1.2f);
        if (hard) assert(csLimp && csBody[CS_PELVIS].p[1] < 0.35f);
        else assert(peak > 0.2f && !csLimp && csGrounded && csStumble < 0.01f);
    }
}

static void vehicles(void) {
    park_cars();
    cs_human_spawn(-3.05f,-2.8f,0.78f,0.62578f);
    assert(cs_human_car() == 0);
    cs_human_spawn(-108,22,0,-1);
    assert(cs_human_car() == 1);
    csCars[1].vel[0] = 4;
    assert(cs_human_car() == -1);
    cs_human_spawn(10,0,0,1);
    assert(cs_human_car() == -1);
    csOnFoot = 0;
    csVel[0] = 3;
    assert(!cs_human_exit() && !csOnFoot);
    csVel[0] = 0;
    // Left exit is blocked by the long wall. Try the other side.
    cs_car_reset(-98.4f,0,0,1);
    csInThrottle = 1;
    assert(cs_human_exit() && csOnFoot && csBody[CS_PELVIS].p[0] > csPos[0]);
    assert(csInThrottle == 0 && csInHandbrake && csC->firing);
    cs_human_spawn(-100.8f,0,0,1);
    assert(cs_human_car() == -1);  // through a wall
    csOnFoot = 0;
    csC = &csCars[1];
    cs_car_reset(-96.0f,0,0,1);
    csC = &csCars[0];
    assert(!cs_human_exit() && !csOnFoot);  // other car blocks the right side
}

int main(void) {
    cs_terrain_init();
    cs_cars_init();
    cs_walls_init();
    for (int hz = 120; hz <= 240; hz *= 2) {
        cs_set_step_rate(hz);
        park_cars();
        motion();
        balance();
        contacts();
        vehicles();
        printf("PASS: human motion, contacts and vehicle transitions at %d Hz\n", hz);
    }
}
