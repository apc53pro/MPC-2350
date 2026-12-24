// gcc -O2 -std=c99 tests/npc_test.c -o npc_test -lm
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_human.tch"

static void reset(void) {
    csActive = 0;
    csC = &csCars[1]; cs_car_reset(-110,20,1,0); cs_engine_off(csC);
    csC = &csCars[0]; cs_car_reset(0,0,0,1);
    cs_park(csC); csInHandbrake = 1;
    cs_loadout();
    cs_human_spawn(-3.05f,-2.8f,0.78f,0.62578f);
    cs_npc_reset();
}

static void advance(float t) {
    int steps = (int)roundf(t*csStepHz);
    for (int i = 0; i < steps; ++i) {
        cs_world_step(csStep);
        if (csOnFoot) cs_human_step(csStep);
        cs_npc_step(csStep);
        for (int k = 0; k < CS_NPCS*CS_JOINTS; ++k)
            for (int d = 0; d < 3; ++d) assert(isfinite(csNpcBody[k].p[d]));
    }
}

static void shots(void) {
    reset();
    struct CsJoint player[CS_JOINTS+4];
    memcpy(player,csBody,sizeof player);
    cs_npc_spawn(0,6,4,0,-1);
    cs_npc_spawn(1,6,2,0,-1);
    assert(!memcmp(player,csBody,sizeof player));
    float v[3] = {0,0,1}, p[3] = {6,1.2f,0}, end[3];
    assert(cs_shot_ray(p,v,end) == CS_CARS+1 && end[2] < 2);
    assert(csNpc[1].hp == 100 && !csNpc[1].awake);
    p[1] = 1.69f;
    int joint;
    assert(cs_trace_shot(p,v,end,&joint) == CS_CARS+1 && joint == CS_HEAD);
    p[1] = 0.66f; p[0] = 6.115f;
    assert(cs_shot_ray(p,v,end) == CS_CARS+1);
    p[0] = 6.65f;
    assert(cs_shot_ray(p,v,end) == CS_HIT_NONE);
    // A parked car or wall shields an NPC. The rear NPC cannot take
    // damage from a shot stopped by a nearer surface.
    cs_npc_spawn(0,0,5,0,-1);
    p[0] = 0; p[1] = 1; p[2] = -5;
    assert(cs_shot_ray(p,v,end) == 0);
    cs_npc_spawn(0,-99,0,-1,0);
    p[0] = -104; p[1] = 0.6f; p[2] = 0; v[0] = 1; v[2] = 0;
    assert(cs_shot_ray(p,v,end) == CS_HIT_WALL);
    // Fire through the real hand and bore solver. A lethal shot must
    // leave the second NPC and the player upright.
    for (int gun = CS_PISTOL; gun <= CS_CARBINE; ++gun) {
        reset();
        csMainItem = gun;
        cs_human_spawn(6,0,0,1);
        cs_npc_spawn(0,6,4,0,-1);
        cs_npc_spawn(1,6,6,0,-1);
        csHumanPitch = 0.09f;
        cs_weapon_input(1,0,0);
        int rounds = gun == CS_PISTOL ? 3 : 2;
        int damage = gun == CS_PISTOL ? 34 : 50;
        for (int k = 0; k < rounds; ++k) {
            advance(0.65f);
            float impulse[3] = {0,0,0};
            for (int i = 0; i < CS_JOINTS; ++i)
                for (int d = 0; d < 3; ++d)
                    impulse[d] -= csNpcBody[i].mass*csNpcBody[i].v[d];
            cs_weapon_fire();
            assert(csShotHit == CS_CARS);
            for (int i = 0; i < CS_JOINTS; ++i)
                for (int d = 0; d < 3; ++d)
                    impulse[d] += csNpcBody[i].mass*csNpcBody[i].v[d];
            assert(fabsf(sqrtf(cs_dot3(impulse,impulse)) - (gun == CS_PISTOL ? 18 : 26)) < 0.001f);
            if (k == 0) assert(csNpc[0].stagger > 0 && !csNpc[1].stagger);
            assert(csNpc[0].hp == (k+1 == rounds ? 0 : 100-damage*(k+1)));
            assert(csNpc[1].hp == 100 && !csLimp);
        }
        advance(2.5f);
        assert(csNpcBody[CS_HEAD].p[1] < 0.45f && csNpc[0].hp == 0);
        assert(csNpcBody[CS_JOINTS+CS_HEAD].p[1] > 1.6f);
        cs_npc_reset();
        assert(csNpc[0].hp == 100 && csNpc[1].hp == 100 && csNpcNotice == -1);
    }
}

static int drive(float speed, int car) {
    reset();
    csOnFoot = 0;
    cs_npc_spawn(1,0.56f,2.52f,0,-1);
    if (car) {
        cs_car_reset(40,0,0,1);
        csC = &csCars[1]; cs_car_reset(0,0,0,1);
    }
    csVel[2] = speed; csInHandbrake = 0;
    csC = &csCars[0];
    advance(0.28f);
    assert(csNpc[0].hp == 100 && !csLimp);
    return csNpc[1].hp;
}

static void body_contacts(void) {
    for (int run = 0; run < 2; ++run) {
        for (int offset = 0; offset < 2; ++offset) {
            reset();
            csMainItem = 0;
            cs_human_spawn(10.0f+0.12f*offset,0,0,1);
            cs_npc_spawn(0,10,2,0,-1);
            cs_human_move(1,0,run);
            int contact = 0;
            for (int i = 0; i < 2*csStepHz; ++i) {
                advance(csStep);
                float dx = csNpcBody[0].p[0]-csBody[0].p[0];
                float dz = csNpcBody[0].p[2]-csBody[0].p[2];
                float d2 = dx*dx+dz*dz;
                // A fallen player collides joint by joint below the
                // standing person's trunk, not via the upright envelope.
                if (!csLimp) assert(d2 > 0.515f*0.515f);
                if (d2 < 0.525f*0.525f) contact = 1;
            }
            assert(contact && csNpc[0].hp == 100);
            if (run) assert(csLimp && csBody[0].p[1] < 0.65f);
            else if (!offset) assert(!csLimp && csBody[0].p[2] < 1.8f && csNpcBody[0].p[2] > 2.02f);
            else assert(csBody[0].p[2] > 2.4f);
        }
    }
    // Two sleeping NPCs spawned in exactly the same place must wake
    // and separate, even when the player is driving.
    reset(); csOnFoot = 0;
    cs_npc_spawn(0,10,2,0,-1);
    cs_npc_spawn(1,10,2,0,-1);
    advance(0.25f);
    assert(csNpc[0].awake && csNpc[1].awake);
    assert(fabsf(csNpcBody[0].p[0]-csNpcBody[CS_JOINTS].p[0]) > 0.49f);
    // A fallen body stays solid. Start a hand in contact with the
    // muzzle and verify the positional response and impulse on both.
    reset();
    cs_npc_spawn(0,10,2,0,-1);
    csNpc[0].hp = 0;
    struct CsJoint *a = &csNpcBody[CS_HAND], *b = &csBody[CS_MUZZLE];
    for (int d = 0; d < 3; ++d) a->p[d] = b->p[d];
    a->p[0] += a->radius + b->radius - 0.03f;
    float x = a->p[0], tip = b->p[0];
    assert(cs_npc_bump(csNpcBody,csBody,csBodyCount,csStep));
    assert(a->p[0] > x && b->p[0] < tip && a->v[0] > 0 && b->v[0] < 0);
}

static void impacts(void) {
    // A nonlethal leg hit takes away support. The other NPC is untouched.
    reset();
    cs_npc_spawn(0,6,2,0,-1);
    float direction[3] = {0,0,1};
    cs_npc_shot(0,CS_KNEE,direction,18.0f,34);
    advance(0.7f);
    assert(csNpc[0].hp == 66 && csNpc[0].down > 0.0f && csNpc[1].hp == 100);
    assert(csNpcBody[CS_PELVIS].p[1] < 0.5f);
    advance(1.7f);
    assert(csNpc[0].hp == 66 && csNpcBody[CS_HEAD].p[1] > 1.6f);
    reset();
    cs_npc_spawn(0,6,2,0,-1);
    cs_human_spawn(6,1.73f,0,1);
    cs_npc_step(csStep);
    assert(csNpc[0].hp == 100 && csNpc[0].awake);
    assert(csNpcBody[CS_PELVIS].v[2] > 0 && csBody[CS_PELVIS].v[2] < 0);
    assert(drive(0,0) == 100);
    int remaining = drive(5,0);
    assert(remaining > 40 && remaining < 80 && csNpc[1].down > 0);
    assert(csNpcBody[CS_JOINTS].p[2] > 3.0f);
    cs_npc_impact(1,0,3,0);
    assert(csNpc[1].hp == remaining);
    // Clear the car. A surviving NPC can recover without healing.
    cs_car_reset(60,0,0,1);
    advance(3);
    assert(csNpc[1].hp == remaining && csNpcBody[CS_JOINTS+CS_HEAD].p[1] > 1.6f);
    assert(drive(15,0) == 0);
    assert(drive(15,1) == 0);
    // A prone joint in a wheel path is hit even below the box. A stationary
    // wheel or a joint between the tyres cannot cause rolling damage.
    reset();
    struct CsJoint *b = &csNpcBody[0];
    float tyre[6];
    cs_tyre_pose(csC,0,tyre);
    for (int d = 0; d < 3; ++d) b[CS_HAND].p[d] = tyre[d];
    b[CS_HAND].p[1] -= 0.3f;
    cs_npc_tyres(0,0,b);
    assert(csNpc[0].hp == 100);
    csVel[2] = 3.0f;
    b[CS_HAND].p[0] = 0;
    cs_npc_tyres(0,0,b);
    assert(csNpc[0].hp == 100);
    b[CS_HAND].p[0] = tyre[0];
    cs_npc_tyres(0,0,b);
    assert(csNpc[0].hp > 0 && csNpc[0].hp < 100);
}

int main(void) {
    cs_terrain_init(); cs_cars_init(); cs_walls_init();
    for (int hz = 120; hz <= 240; hz *= 2) {
        cs_set_step_rate(hz);
        shots();
        body_contacts();
        impacts();
        printf("PASS: independent NPCs, shot occlusion, damage, falls, both cars and tyres at %d Hz\n",hz);
    }
}
