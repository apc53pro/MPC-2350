// gcc -std=c99 -O2 tests/weapon_test.c -o weapon_test -lm
#include <assert.h>
#include <math.h>
#include <stdio.h>
typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_human.tch"

static void advance(float t) {
    int steps = (int)roundf(t*csStepHz);
    while (steps-- > 0) {
        cs_world_step(csStep);
        if (csLooseCount) cs_loose_step(csStep);
        if (csOnFoot) cs_human_step(csStep);
        for (int i = 0; i < csBodyCount; ++i)
            for (int d = 0; d < 3; ++d)
                assert(isfinite(csBody[i].p[d]) && isfinite(csBody[i].v[d]));
    }
}

static void start(int gun, int other) {
    cs_loadout();
    csC = &csCars[1]; cs_car_reset(-110,20,1,0);
    cs_engine_off(csC); csInHandbrake = 1;
    csC = &csCars[0]; csActive = 0;
    cs_car_reset(0,0,0,1); cs_park(csC); csInHandbrake = 1;
    csMainItem = gun; csOffItem = other;
    cs_human_spawn(-3.05f,-2.8f,0.78f,0.62578f);
    csHumanPitch = 0.245f;
    cs_weapon_input(0,0,0);
    advance(0.45f);
}

static void check_links(void) {
    assert(csBodyCount == CS_JOINTS+2*((csMainItem != 0)+(csOffItem != 0)));
    for (int i = CS_LINKS; i < CS_LINKS+csGripCount; ++i) {
        const float *a = csBody[csEnds[2*i]].p, *b = csBody[csEnds[2*i+1]].p;
        float delta[3];
        for (int d = 0; d < 3; ++d) delta[d] = b[d]-a[d];
        assert(fabsf(sqrtf(cs_dot3(delta,delta))-csLengths[i]) < 0.005f);
    }
}

static float momentum(int d) {
    float p = csC->mass*csC->vel[d];
    for (int i = 0; i < csBodyCount; ++i) p += csBody[i].mass*csBody[i].v[d];
    return p;
}

static void palm_contact(void) {
    start(CS_CARBINE,0);
    struct CsJoint *a = &csBody[csGunBase], *b = a+1, *h = &csBody[csPalmJoint];
    // A hand anywhere along the guard can slide freely along the axis.
    for (int d = 0; d < 3; ++d) a->p[d] = b->p[d] = h->p[d] = 0.0f;
    b->p[2] = csBarrel;
    h->p[1] = -csPalmRadius;
    h->p[2] = 0.32f;
    cs_fore_end(csBody);
    assert(h->p[2] == 0.32f && a->p[2] == 0 && b->p[2] == csBarrel);
    assert(a->p[1] == 0 && b->p[1] == 0);
    // Deflect that same hand down. Its reaction must preserve the
    // centre of mass and exert no net torque on the three particles.
    h->p[1] -= 0.02f;
    float old = h->p[1];
    cs_fore_end(csBody);
    float wrist = (h->p[1]-old)*h->mass;
    float rear = a->p[1]*a->mass, front = b->p[1]*b->mass;
    assert(wrist > 0 && rear < 0 && front < 0);
    assert(fabsf(wrist+rear+front) < 1e-6f);
    assert(fabsf(wrist*h->p[2]+front*csBarrel) < 1e-6f);
}

static void ready(int gun, int other, int aim, int left, int release) {
    start(left ? other : gun,left ? gun : other);
    cs_weapon_input(aim,0,0);
    advance(2.6f);
    check_links();
    assert(csGunLeft == left && csPalmJoint == (other ? 0 : CS_HAND+left));
    // Disable just the contact in the control run. Targets and masses
    // remain identical, isolating what the bracing link does.
    if (release) csPalmJoint = 0;
}

static float recoil(int gun, int other, int aim, int left, int release) {
    ready(gun,other,aim,left,release);
    int base = csGunBase, wrist = CS_HAND+1-left;
    float right[3], up[3], bore[3], before[3], vel[CS_JOINTS+4][3];
    cs_item_axes(gun,csBody[base].p,csBody[base+1].p,csBody[wrist].p,right,up,bore);
    if (aim) assert(fabsf(bore[1]+sinf(csHumanPitch)) < 0.015f);
    for (int d = 0; d < 3; ++d) {
        before[d] = momentum(d);
        for (int i = 0; i < csBodyCount; ++i) vel[i][d] = csBody[i].v[d];
    }
    assert(csC->sleeping);
    cs_weapon_fire();
    assert(csShotHit == 0 && !csC->sleeping && cs_dot3(csC->ang,csC->ang) > 0);
    // No direct impulse to the shooter, or torque imposed on the barrel.
    // Both endpoints get the same velocity change in every pose.
    float dv = (gun == CS_CARBINE ? 9.0f : 6.5f)/cs_item_mass(gun);
    for (int d = 0; d < 3; ++d) {
        assert(fabsf(momentum(d)-before[d]) < 0.0001f);
        assert(fabsf(csShotFrom[d]-csBody[base+1].p[d]) < 1e-5f);
        for (int i = 0; i < csBodyCount; ++i) {
            float delta = (i == base || i == base+1) ? -dv*bore[d] : 0.0f;
            assert(fabsf(csBody[i].v[d]-vel[i][d]-delta) < 1e-5f);
        }
    }
    // Repeat with the trigger so the shot lands between the motor
    // update and constraint solve, as in the game.
    ready(gun,other,aim,left,release);
    int shots = csShots;
    cs_weapon_input(aim,1,0);
    float peak = 0.0f;
    for (int i = 1; i <= csStepHz/4; ++i) {
        advance(csStep);
        if (i == 1) cs_weapon_input(aim,0,0);
        float axis[3];
        for (int d = 0; d < 3; ++d) axis[d] = csBody[base+1].p[d]-csBody[base].p[d];
        float rise = atan2f(cs_dot3(axis,up),cs_dot3(axis,bore));
        peak = fmaxf(peak,rise);
        if (i == csStepHz/30) {
            if (gun == CS_PISTOL) assert(csSlide > 0.015f && csSlide <= 0.037f);
            else assert(csSlide == 0.0f);
            assert(cs_dot3(csBody[wrist].v,bore) < -0.002f);
            assert(cs_dot3(csBody[CS_CHEST].v,bore) < -0.002f);
            assert(cs_dot3(csBody[CS_PELVIS].v,bore) < -0.002f);
        }
    }
    assert(csShots == shots+1 && csSlide == 0.0f && csSlideRate == 0.0f);
    advance(1.0f);
    check_links();
    for (int d = 0; d < 3; ++d)
        assert(fabsf((csBody[base+1].p[d]-csBody[base].p[d])/csBarrel-bore[d]) < 0.005f);
    return peak;
}

static float bearing(void) {
    float *a = csBody[CS_BREECH].p, *b = csBody[CS_MUZZLE].p;
    return atan2f(b[0]-a[0], b[2]-a[2]);
}

static float turn_response(int gun, int aim) {
    start(gun,0);
    cs_weapon_input(aim,0,0);
    advance(0.8f);
    float old = bearing(), step = 0.349066f; // sudden 20 degree mouse turn
    float yaw = atan2f(csHumanFx,csHumanFz)+step;
    csHumanFx = sinf(yaw); csHumanFz = cosf(yaw);
    float first = 0, peak = 0;
    for (int i=1;i<=csStepHz;++i) {
        advance(csStep);
        float ratio = (bearing()-old)/step;
        if (i == csStepHz/20) first = ratio;
        if (ratio > peak) peak = ratio;
    }
    assert(first > 0.05f && first < 0.52f);  // still trailing at 50 ms
    assert(peak > 1.01f && peak < 1.2f);      // restrained overshoot
    assert(fabsf(bearing()-old-step) < 0.005f);
    return first;
}

static void inertia(void) {
    // With no ground contact and zero net velocity, changing aim may
    // redistribute momentum between joints but cannot move the centre of mass.
    start(CS_CARBINE,CS_CASE);
    for (int i=0; i<csBodyCount; ++i)
        for (int d=0; d<3; ++d) csBody[i].v[d] = 0;
    csHumanFx = 1; csHumanFz = 0;
    csAim = 0.5f;
    float before[3];
    for (int d=0; d<3; ++d) before[d] = momentum(d);
    cs_human_motors(csStep,-10.0f);
    for (int d=0; d<3; ++d) assert(fabsf(momentum(d)-before[d]) < 0.0001f);

    start(CS_PISTOL,CS_CASE);
    // Turn quickly. Both held masses stay behind, then approach their goals.
    float x = csBody[CS_MUZZLE].p[0], left = csBody[csOffBase].p[0];
    csHumanFx = 1; csHumanFz = 0;
    advance(csStep);
    assert(fabsf(x-csBody[CS_MUZZLE].p[0]) < 0.05f);
    assert(fabsf(left-csBody[csOffBase].p[0]) < 0.05f);
    advance(0.4f);
    assert(fabsf(left-csBody[csOffBase].p[0]) > 0.10f);
    check_links();
    // Hand-off preserves momentum. No teleport or reset of the old muzzle.
    struct CsJoint tip = csBody[CS_MUZZLE];
    cs_hold(CS_CASE,CS_PISTOL);
    for (int d = 0; d < 3; ++d) {
        assert(tip.p[d] == csBody[csOffBase+1].p[d]);
        assert(tip.v[d] == csBody[csOffBase+1].v[d]);
    }
    advance(0.48f);
    check_links();
    // The legs start the strafe before the upper body and carried objects.
    float z = csBody[CS_PELVIS].p[2], obj = csBody[CS_BREECH].p[2];
    cs_human_move(0,1,1);
    advance(0.08f);
    assert(csBody[CS_PELVIS].p[2]-z < csBody[CS_BREECH].p[2]-obj-0.003f);
    cs_human_move(0,0,0);
    advance(0.5f);
    cs_release_item(0,0);
    advance(2.0f);
    assert(csDropped[CS_CASE] && cs_pickup_near() == CS_CASE);
    cs_inventory_input(0,0,0,1,1,0.03f);
    assert(csMainItem == CS_CASE && !csLooseCount);
    advance(0.5f);
    cs_release_item(0,8.0f);
    csOnFoot = 0;
    float from = csLoose[12].p[0];
    advance(0.25f);
    assert(csLoose[12].p[0] > from+1.5f);
    advance(2.0f);
    for (int i = 12; i < 15; ++i) assert(csLoose[i].p[1] >= csLoose[i].radius-0.001f);
}

static void steep_aim(void) {
    for (int gun = CS_PISTOL; gun <= CS_CARBINE; ++gun) {
        start(gun,0);
        csHumanPitch = 1.515f;
        cs_weapon_input(1,0,0);
        advance(1.5f);
        assert(!csLimp && csGrounded);
        // The neck flexes, while the grip remains on the front side of
        // the sloping torso. A barrel pointing down clears the jacket.
        float *head = csBody[CS_HEAD].p, *chest = csBody[CS_CHEST].p;
        float *hip = csBody[CS_PELVIS].p, *hand = csBody[CS_HAND+1].p;
        float neck = (head[0]-chest[0])*csHumanFx+(head[2]-chest[2])*csHumanFz;
        float z = (hand[0]-chest[0])*csHumanFx+(hand[2]-chest[2])*csHumanFz;
        float tilt = (chest[0]-hip[0])*csHumanFx+(chest[2]-hip[2])*csHumanFz;
        assert(neck > 0.17f);
        assert((z*(chest[1]-hip[1])-tilt*(hand[1]-chest[1]))/0.51f > 0.18f);
        assert(csBody[CS_BREECH].p[1]-csBody[CS_MUZZLE].p[1] > 0.95f*csBarrel);
    }
}

static void contacts(void) {
    float p[3] = {-104,0.6f,0}, dir[3] = {1,0,0}, end[3];
    assert(cs_shot_ray(p,dir,end) == CS_HIT_WALL && fabsf(end[0]+100.5f) < 0.002f);
    dir[0] = 0; dir[1] = -1;
    for (int i = 0; i < csPatchCount; ++i) {
        float n[3];
        p[0] = csPatchSphere[4*i]; p[2] = csPatchSphere[4*i+2]; p[1] = 50;
        assert(cs_shot_ray(p,dir,end) == CS_HIT_GROUND);
        assert(fabsf(end[1]-cs_ground(p[0],p[2],n)) < 0.001f);
    }
    start(CS_CARBINE,CS_CASE);
    cs_human_spawn(-101.0f,0,1,0);
    csDuck = 1;
    cs_human_move(1,0,0);
    advance(0.8f);
    for (int i = CS_BREECH; i < csBodyCount; ++i)
        assert(csBody[i].p[0] <= -100.5f || csBody[i].p[1] > 1.2f);
    cs_human_drop();
    cs_weapon_input(1,1,0);
    int shots = csShots;
    advance(2);
    assert(csShots == shots && csLimp);
    for (int i = CS_BREECH; i < csBodyCount; ++i) assert(csBody[i].p[1] >= csBody[i].radius-0.001f);
}

static void magazines(void) {
    start(CS_CARBINE,0);
    int original = csInserted[CS_CARBINE];
    csMagazine[original] = 6;
    cs_weapon_input(0,0,1);
    assert(csReload > 0);
    advance(0.13f);
    assert(!csPalmJoint && csGripCount == 5);
    cs_human_drop();
    assert(csPalmJoint == CS_HAND && csGripCount == 3);
    advance(1.1f);
    assert(csInserted[CS_CARBINE] == original && !csOffItem && cs_rounds(CS_CARBINE) == 6);
    cs_human_spawn(-3.05f,-2.8f,0.78f,0.62578f);
    cs_weapon_input(0,0,1);
    advance(0.9f);
    assert(csOffItem == original && cs_rounds(original) == 6 && !csInserted[CS_CARBINE]);
    int fired = csShots;
    cs_weapon_input(0,1,0);
    advance(0.4f);
    assert(csShots == fired);
    cs_release_item(1,0.0f);
    advance(1.0f);
    assert(csDropped[original] && cs_rounds(original) == 6 && !csInserted[CS_CARBINE]);
    cs_inventory_input(1,0,0,1,1,0.03f);
    assert(csOffItem == original && !csLooseCount && cs_rounds(csOffItem) == 6);
    cs_slot_click(1,4,0);
    cs_slot_click(1,2,0);
    assert(csOffItem == CS_PISTOL_MAG);
    cs_weapon_input(0,0,1);
    assert(!csReload && csReloadHint > 0);
    cs_slot_click(1,2,0);
    cs_slot_click(1,3,0);
    cs_weapon_input(0,0,1);
    advance(1.0f);
    assert(!csOffItem && csInserted[CS_CARBINE] == CS_CARBINE_MAG);
    assert(cs_rounds(CS_CARBINE) == 24 && cs_rounds(original) == 6);
    cs_weapon_input(0,0,0);
    cs_weapon_input(0,1,0);
    advance(3.2f);
    assert(csShots-fired == 24 && !cs_rounds(CS_CARBINE));
    // Eject the empty spare into the right hand with the gun on the left.
    cs_hold(0,CS_CARBINE);
    cs_weapon_input(0,0,1);
    advance(1.0f);
    assert(csMainItem == CS_CARBINE_MAG && !csInserted[CS_CARBINE]);
    cs_slot_click(0,3,0);
    cs_slot_click(0,4,0);
    cs_weapon_input(0,0,1);
    advance(1.0f);
    assert(csInserted[CS_CARBINE] == original && cs_rounds(CS_CARBINE) == 6 && !csMainItem);
    assert(csGunLeft && csGunBase == CS_BREECH && csGripCount == 3 && csPalmJoint == CS_HAND+1);
    cs_slot_click(0,5,0);
    assert(csGunLeft && csGunBase == CS_BREECH+2 && csGripCount == 6);
    cs_weapon_input(1,0,0);
    advance(1.4f);
    cs_weapon_fire();
    assert(cs_rounds(CS_CARBINE) == 5 && csMainItem == CS_CASE);
    assert(csShotFrom[2] == csBody[csGunBase+1].p[2]);
}

static void belt(void) {
    start(CS_PISTOL,0);
    // Random and repeated actions must never duplicate, lose or hide an ID.
    unsigned seed = 417;
    for (int i = 0; i < 5000; ++i) {
        seed = seed*1664525u + 1013904223u;
        int op = (seed>>16)%7;
        if (op < 5) cs_slot_click((seed>>12)&1,op+1,(seed>>9)&1);
        else if (op == 5) cs_hold(csOffItem,csMainItem);
        else if (csWeapon) cs_finish_mag();
        for (int id = 1; id <= CS_ITEMS; ++id) {
            int slot = csBeltSlot[id];
            int owners = (slot != 0)+(csMainItem == id)+(csOffItem == id)+
                         (csInserted[1] == id)+(csInserted[2] == id);
            assert(owners == 1);
            if (!slot) continue;
            assert(slot >= 1 && slot <= 5 && (slot == 1) == cs_is_gun(id));
            int first = cs_slot_item(slot,0), second = cs_slot_item(slot,first);
            assert(id == first || id == second);
            if (second) assert(cs_mag_for(first) && cs_mag_for(second));
        }
        for (int gun = 1; gun <= 2; ++gun)
            assert(!csInserted[gun] || cs_mag_for(csInserted[gun]) == gun);
    }
}

int main(void) {
    cs_terrain_init(); cs_cars_init(); cs_walls_init();
    for (int hz = 120; hz <= 240; hz *= 2) {
        cs_set_step_rate(hz);
        palm_contact();
        float pistol = turn_response(CS_PISTOL,0);
        float rifle = turn_response(CS_CARBINE,0);
        assert(pistol > rifle*1.5f);
        assert(turn_response(CS_PISTOL,1) > pistol);
        assert(turn_response(CS_CARBINE,1) > rifle);
        for (int gun = CS_PISTOL; gun <= CS_CARBINE; ++gun) {
            for (int left = 0; left <= 1; ++left) {
                for (int aim = 0; aim <= 1; ++aim) {
                    float braced = recoil(gun,0,aim,left,0);
                    float released = recoil(gun,0,aim,left,1);
                    float occupied = recoil(gun,gun == CS_CARBINE ? CS_CARBINE_MAG : CS_PISTOL_MAG,aim,left,0);
                    assert(braced > 0 && released > braced && occupied > braced);
                    if (!left && aim) printf("%d Hz gun %d peak pitch (deg): two hands %.2f, contact removed %.2f, spare %.2f\n",
                                            hz,gun,braced*57.29578f,released*57.29578f,occupied*57.29578f);
                }
            }
        }
        inertia();
        steep_aim();
        contacts();
        magazines();
        belt();
        printf("PASS: recoil, momentum, hand-offs, throws, contacts and reloads at %d Hz\n",hz);
    }
}
