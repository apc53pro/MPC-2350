// gcc -std=c99 -O2 tests/city_test.c -o city_test -lm
#include <math.h>
#include <stdio.h>
#include <assert.h>
typedef unsigned int uint;
#include "../cs_terrain.tch"
#include "../cs_physics.tch"
#include "../cs_collide.tch"
#include "../cs_human.tch"

static void indexed_shots(void) {
    // Compare the block query with testing every building, at ground and
    // roof height, from both sides of every street.
    for (int i=0; i<4000; ++i) {
        float p[3] = {(i*73)%335-167, 0.8f+(i%13), (i*43)%333-166};
        float angle = i*0.274f;
        float v[3] = {cosf(angle),sinf(0.3f*angle)*0.12f,sinf(angle)};
        float distance = 180;
        for (int w=0; w<csWallCount; ++w) {
            if (csCityKind[w]==CS_BROKEN) continue;
            struct CsObstacle box;
            cs_human_obstacle(&box,CS_CARS+w);
            distance = cs_shot_box(p,v,&box,distance);
        }
        assert(fabsf(cs_city_ray(p,v,180)-distance) < 0.001f);
    }
}

static void walk(float x, float z, float seconds) {
    cs_loadout();
    cs_human_spawn(x,z,0,1);
    cs_human_move(1,0,0);
    for (int i=0; i<(int)(seconds*csStepHz); ++i) {
        cs_doors_step(csStep);
        cs_human_step(csStep);
    }
}

// Walk using the ordinary motors and contacts, including the approach,
// stair returns and descent. No position writes once outside the door.
static int toward(float x, float z) {
    float *p=csBody[CS_PELVIS].p;
    for (int i=0; i<csStepHz*10; ++i) {
        float dx=x-p[0], dz=z-p[2];
        if (dx*dx+dz*dz<0.026f) return 1;
        cs_human_move(dz*2,dx*2,0);
        cs_doors_step(csStep);
        cs_human_step(csStep);
        if(csLimp) break;
    }
    printf("stuck %.2f %.2f %.2f aiming %.2f %.2f limp %d\n",p[0],p[1],p[2],x,z,csLimp);
    return 0;
}
static int tour_building(struct CsBuilding *a) {
    float x=a->x,z=a->z,front=z-a->rz;
    float sx=x+a->rx-1.70f;
    cs_loadout();
    cs_human_spawn(x,front-2,0,1);
    if(!toward(x,front+1.2f) || !toward(sx,front+1.2f)) return 0;
    if(a->angle<0.96f) return 0;
    for (int k=1; k<a->levels; ++k) {
        if(!toward(sx,z+4.82f)) return 0;
        if(fabsf(csBody[CS_PELVIS].p[1]-k*CS_RISE-0.94f)>0.25f) return 0;
        if (k+1<a->levels && (!toward(sx-2.30f,z+4.82f) || !toward(sx-2.30f,z-4.82f) || !toward(sx,z-4.82f))) return 0;
    }
    if(!toward(sx,z-4.82f)) return 0;
    return fabsf(csBody[CS_PELVIS].p[1]-(a->levels-2)*CS_RISE-0.94f)<0.25f;
}

static void interiors(int hz) {
    cs_walls_init();
    cs_set_step_rate(hz);
    int types[9]={0}, count=0, floors=0, total=0;
    for (int b=0; b<CS_BLOCKS; ++b) {
        int type=csDistrict[b];
        if (type!=CS_PARK) total+=1+(type==CS_SHOP || type==CS_FLATS);
        struct CsBuilding *a=&csBuilding[b];
        if (!a->kind) continue;
        ++count;
        ++types[a->kind];
        floors+=a->levels;
        assert(a->levels>=2 && csCityKind[a->door]==CS_DOOR);
        assert(tour_building(a));
    }
    assert(count*2==total && !csCityOverflow);
    for (int i=1; i<=8; ++i) if (i!=CS_PARK) assert(types[i]>0);
    printf("PASS %d Hz: walked into %d/%d buildings, %d floors and every return landing\n",hz,count,total,floors);
}

static int pane_at(float x, float y, float z) {
    float p[3]={x,y,z}, v[3]={0,0,1};
    assert(cs_city_ray(p,v,5)<5);
    int w=csRayWall;
    assert(w>=0 && csCityKind[w]==CS_GLASS);
    return w;
}

static void glass(int hz) {
    cs_set_step_rate(hz);
    cs_walls_init();
    csC=&csCars[0];
    cs_car_reset(5.4f,-20,0,1);
    cs_park(csC);
    csInHandbrake=1;
    csC=&csCars[1];
    cs_car_reset(-57.4f,63,0,-1);
    cs_park(csC);
    csInHandbrake=1;
    csC=&csCars[0];
    cs_npc_reset();
    for (int b=0; b<CS_BLOCKS; ++b) {
        struct CsBuilding *a=&csBuilding[b];
        if (!a->kind) continue;
        for (int k=0; k<a->levels; ++k) for (int face=0; face<4; ++face) {
            int f=k*5+face, panes=0;
            for (int w=a->face[f]; w<a->face[f+1]; ++w) {
                if (csCityKind[w]!=CS_GLASS) continue;
                ++panes;
                // Check both sides of each pane without disturbing it.
                int axis=cs_glass_axis(w);
                for (int s=-1; s<=1; s+=2) {
                    float p[3], v[3]={0,0,0};
                    for (int d=0; d<3; ++d) p[d]=csWallCentre[3*w+d];
                    p[axis]+=s*0.28f; v[axis]=-s;
                    float len=cs_city_ray(p,v,0.4f);
                    assert(csRayWall==w && fabsf(len-0.245f)<0.001f);
                }
            }
            if (a->kind==CS_GARAGE && face==2 && k>0) assert(!panes);
            else assert(panes>=2);
        }
    }
    int front=pane_at(-21,1.6f,10), other=pane_at(-16,1.6f,10), above=pane_at(-21,5.6f,10);
    float p[3]={-21,1.6f,10}, v[3]={0,0,1}, end[3];
    int joint=-1;
    assert(cs_shot_ray(p,v,end)==CS_HIT_WALL && fabsf(end[2]-14.165f)<0.001f);
    assert(!csBrokenCount && !csShardCount);
    cs_live_shot(p,v,end,&joint);
    assert(csCityKind[front]==CS_BROKEN && csCityKind[other]==CS_GLASS && csCityKind[above]==CS_GLASS);
    assert(csBrokenCount>=2 && csShardCount>=48 && end[2]>37.8f);
    assert(cs_city_ray(p,v,5)==5);
    for (int i=0; i<hz*2; ++i) cs_glass_step(csStep);
    assert(csShardCount==0 && cs_city_ray(p,v,5)==5);
    cs_walls_init();
    // A divider behind this window stops the shot before the far pane.
    p[0]=-30;
    cs_live_shot(p,v,end,&joint);
    assert(csBrokenCount==1 && csShardCount==24 && fabsf(end[2]-27.56f)<0.01f);
    indexed_shots();
    cs_walls_init();
    // A body immediately behind the pane catches the round. Glass farther
    // along the same line stays intact.
    cs_npc_spawn(0,-21,16,0,-1);
    p[0]=-21; p[1]=1.45f;
    assert(cs_live_shot(p,v,end,&joint)==CS_CARS && joint>=0);
    assert(csBrokenCount==1 && csCityKind[front]==CS_BROKEN && end[2]<16);
    cs_walls_init();
    // A falling NPC can also knock glass outward from inside the lobby.
    cs_npc_spawn(0,-21,15,0,-1);
    csNpc[0].down=1; csNpc[0].awake=1;
    for (int i=0; i<CS_JOINTS; ++i) csNpcBody[i].v[2]=-8;
    for (int i=0; i<hz/5; ++i) cs_npc_simulate(0,csStep);
    assert(csCityKind[front]==CS_BROKEN && csShard[0].vel[2]<0);
    cs_npc_reset();
    cs_walls_init();
    // Walk, sprint and a hard throw into exactly the same bay.
    walk(-21,10,3);
    assert(!csBrokenCount && !csLimp && csBody[CS_PELVIS].p[2]<14.165f);
    cs_human_spawn(-21,10,0,1);
    cs_human_move(1,0,1);
    for (int i=0; i<hz; ++i) cs_human_step(csStep);
    assert(csCityKind[front]==CS_BROKEN && csShardCount==24);
    cs_walls_init();
    cs_loadout();
    cs_human_spawn(-21,11.8f,0,1);
    csHumanPitch=-0.08f;
    for (int i=0; i<hz/2; ++i) cs_human_step(csStep);
    cs_release_item(0,10);
    for (int i=0; i<hz/2; ++i) cs_loose_step(csStep);
    assert(csCityKind[front]==CS_BROKEN && csLoose[0].p[2]>14.25f);
    cs_walls_init();
    csOnFoot=0;
    csActive=0;
    csC=&csCars[0];
    cs_car_reset(-21,8,0,1);
    csInHandbrake=0;
    csVel[2]=14;
    for (int i=0; i<hz/2; ++i) cs_world_step(csStep);
    assert(csCityKind[front]==CS_BROKEN && csPos[2]<14);
    cs_walls_init();
    assert(!csBrokenCount && !csShardCount && csCityKind[front]==CS_GLASS);
    printf("PASS %d Hz: every window face, shots, cover, NPCs, walking, running, throwing, cars and reset\n",hz);
}

static void valley(int hz) {
    cs_set_step_rate(hz);
    csOnFoot=0;
    csActive=0;
    csC=&csCars[1];
    cs_car_reset(-55,32,0,1);
    cs_park(csC);
    csC=&csCars[0];
    for (int mode=0; mode<2; ++mode) {
        cs_car_reset(2.6f,0,0,1);
        csWheelShape=mode;
        csInThrottle=1; csInHandbrake=0;
        cs_select_gear(csC,1);
        float high=0;
        for (int tick=0; tick<csStepHz*70 && csPos[2]<1600; ++tick) {
            if (csGear>=1 && csGear<4 && csC->clutchLocked && csEngineRpm>5750)
                cs_select_gear(csC,csGear+1);
            csInSteer=cs_clampf((2.6f-csPos[0])*0.012f-0.33f*csRot[2]-csAng[1]*0.06f,-0.1f,0.1f);
            cs_world_step(csStep);
            float n[3], height=cs_ground(csPos[0],csPos[2],n);
            assert(csRot[4]>0.90f && fabsf(csPos[0]-2.6f)<1);
            assert(fabsf(csPos[1]-height-0.5f)<0.25f);
            if (height>high) high=height;
        }
        assert(csPos[2]>=1600 && high>138);
        printf("PASS %d Hz: %s tyres from the city to 1.6 km, pass %.1f m\n",hz,mode ? "shape" : "ray",high);
    }
    for (int side=-1; side<=1; side+=2) for (int axis=0; axis<=2; axis+=2) {
        float n[3], p[3]={0,0,0}, down[3]={0,-1,0};
        p[axis]=side*1231;
        p[2-axis]=427;
        float h=cs_ground(p[0],p[2],n);
        assert(h>165 && fabsf(cs_dot3(n,n)-1)<0.001f);
        p[1]=h+3;
        assert(fabsf(cs_shot_ground(p,down,180)-3)<0.001f);
    }
}

static void contacts(int hz) {
    cs_walls_init();
    cs_set_step_rate(hz);
    csC = &csCars[1];
    cs_car_reset(-57.4f,63,0,-1);
    cs_engine_off(csC);
    csInHandbrake = 1;
    csC = &csCars[0];
    cs_car_reset(5.4f,-20,0,1);
    cs_park(csC);
    csInHandbrake = 1;
    cs_npc_reset();
    assert(csNpc[0].present && csNpc[1].present);
    assert(cs_human_clear(7.85f,-22.7f));
    cs_loadout();
    cs_human_spawn(7.85f,-22.7f,-0.32f,0.94742f);
    assert(cs_human_car() == 0);
    for (int i=1; i<9; ++i)
        assert(cs_human_clear(csCityTeleport[4*i],csCityTeleport[4*i+1]));
    // A closed door stops shots. Contact pushes its collider out of the
    // way, exposing the back wall. The frame beside it stays solid.
    float p[3]={-26,1.6f,0}, v[3]={0,0,1}, end[3];
    assert(cs_shot_ray(p,v,end)==CS_HIT_WALL && fabsf(end[2]-14.133f)<0.01f);
    walk(-26,10,3);
    assert(csBody[CS_PELVIS].p[2] > 17 && !csLimp);
    assert(csBuilding[20].angle>1);
    // The outer pier is masonry. The former -18 m wall is now a pane
    // inset 16.5 cm from the face, tested separately below.
    walk(-12.5f,10,3);
    assert(csBody[CS_PELVIS].p[2] < 14);
    assert(cs_shot_ray(p,v,end) == CS_HIT_WALL && fabsf(end[2]-37.6f) < 0.01f);
    p[0]=-12.5f;
    assert(cs_shot_ray(p,v,end) == CS_HIT_WALL && fabsf(end[2]-14) < 0.01f);
    float hand[3]={-26,0.95f,15};
    assert(cs_door_use(hand,1));
    assert(csBuilding[20].omega<0);
    float before=csBuilding[20].omega;
    cs_doors_step(csStep);
    assert(csBuilding[20].omega>before && csBuilding[20].omega<0);
    // A car can pass beneath the elevated deck, but cannot drive
    // through the shutter next to it.
    csOnFoot=0;
    for (int lane=0; lane<2; ++lane) {
        cs_car_reset(lane ? 88 : 80.6f,-99,0,1);
        csInHandbrake=0;
        csVel[2]=16;
        for (int j=0; j<3*hz; ++j) cs_world_step(csStep);
        if (lane) assert(csPos[2] < -92);
        else assert(csPos[2] > -64);
    }
    printf("PASS city at %d Hz with %d solids, entrance, wall, NPCs, parking lanes and shots\n",hz,csWallCount);
}

int main(void) {
    cs_cars_init();
    cs_terrain_init();
    cs_walls_init();
    assert(csPatchCount == 9 && csWallCount == 4);
    csCity=1;
    cs_terrain_clear();
    cs_walls_init();
    assert(csPatchCount == 0 && csWallCount > 100 && !csCityOverflow);
    indexed_shots();
    contacts(120);
    contacts(240);
    interiors(120);
    interiors(240);
    indexed_shots();
    glass(120);
    glass(240);
    valley(120);
    valley(240);
    csCity=0;
    cs_terrain_init();
    cs_walls_init();
    assert(csPatchCount == 9 && csWallCount == 4 && !csTerrainDropped);
    return 0;
}
