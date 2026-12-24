// Compile on the host to check the generated mesh without the Nano GPU.
#include <math.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;
#include "../cs_terrain.tch"

#define CS_3D_FLAGS 7
#define CS_FOCAL 461.0f
// Zero planes disable frustum rejection while measuring the entire mesh.
static float csCamFwd[3], csCamRight[3];
#define CS_ASPHALT 1
#define CS_GOLD 2
#define CS_MARKING 3
static int csStamp, csVstamp[448], csVcode[448];
static float csCamPos[3], csVcz[448], vertices[448][3];
static float nearStep, farStep;
static double area;
static int samples;
static float forward[3], right[3], visible[4096][3][3];
static int replay, count, expected;

// Compare the optimized traversal against an uncropped mesh with the
// ordinary per-triangle side-plane tests. Preserve triangle order too.
static void check_strip(int a, int b, int c) {
    int indices[3]={a,b,c}, mask=3;
    for (int i=0; i<3; ++i) {
        float x=0,z=0;
        for (int d=0; d<3; ++d) {
            float v=vertices[indices[i]][d]-csCamPos[d];
            x+=v*right[d];
            z+=v*forward[d];
        }
        mask&=(CS_FOCAL*x < -320*z ? 1 : 0) | (CS_FOCAL*x > 320*z ? 2 : 0);
    }
    if (mask) return;
    assert(count<4096);
    for (int i=0; i<3; ++i) {
        float *v=vertices[indices[i]];
        if (replay) assert(count<expected && !memcmp(visible[count][i],v,3*sizeof(float)));
        else memcpy(visible[count][i],v,3*sizeof(float));
    }
    ++count;
}

static void cs_set_object(int rotation, const float *pos) {
    (void)rotation;
    (void)pos;
    ++csStamp;
}

static void cs_vertex(int id, const float *p) {
    assert(id>=0 && id<448);
    for (int i=0; i<3; ++i) vertices[id][i]=p[i];
    csVstamp[id]=csStamp;
    csVcz[id]=p[2]-csCamPos[2];
}

static uint cs_city_mix(uint a, uint b, int mist) {
    (void)b;
    (void)mist;
    return a;
}

static void cs_triangle(int a,int b,int c,uint paint,uint flags) {
    assert(flags==CS_3D_FLAGS);
    assert(csVstamp[a]==csStamp && csVstamp[b]==csStamp && csVstamp[c]==csStamp);
    check_strip(a,b,c);
    if (replay) return;
    if (paint==CS_GOLD || paint==CS_MARKING) return;
    const float *p=vertices[a], *q=vertices[b], *r=vertices[c];
    float dx=r[0]-p[0], dz=r[2]-p[2];
    double size=fabs((q[0]-p[0])*dz-(q[2]-p[2])*dx)*0.5;
    assert(size>0);
    area+=size;
    float step=fmaxf(fabsf(dx),fabsf(dz));
    farStep=fmaxf(step,farStep);
    if (fabsf(p[0]-csCamPos[0])<45 && fabsf(p[2]-csCamPos[2])<45) {
        nearStep=fmaxf(step,nearStep);
        ++samples;
        float n[3], x=(p[0]+q[0]+r[0])/3, z=(p[2]+q[2]+r[2])/3;
        float y=cs_ground(x,z,n);
        assert(fabsf(y-(p[1]+q[1]+r[1])/3)<0.001f);
    }
}

#include "../cs_valley_render.tch"

int main(void) {
    csCity=1;
    for (int i=0; i<320; ++i) {
        csCamPos[0]=(i*173)%3210-1605;
        csCamPos[2]=(i*229)%3370-1685;
        if (i%3==0) csCamPos[0]=3;
        if (i%3==1) csCamPos[2]=-2;
        csCamPos[1]=cs_ground(csCamPos[0],csCamPos[2],(float[3]){0})+2;
        nearStep=0;
        farStep=0;
        area=0;
        samples=0;
        float yaw=i*0.789f, pitch=0.79f*sinf(i*0.27f), roll=0.42f*cosf(i*0.19f);
        forward[0]=sinf(yaw)*cosf(pitch);
        forward[1]=sinf(pitch);
        forward[2]=cosf(yaw)*cosf(pitch);
        right[0]=cosf(yaw)*cosf(roll)-sinf(yaw)*sinf(pitch)*sinf(roll);
        right[1]=cosf(pitch)*sinf(roll);
        right[2]=-sinf(yaw)*cosf(roll)-cosf(yaw)*sinf(pitch)*sinf(roll);
        memset(csCamFwd,0,sizeof(csCamFwd));
        memset(csCamRight,0,sizeof(csCamRight));
        replay=0; count=0;
        cs_valley_draw();
        int central=fabsf(csCamPos[0])<192 && fabsf(csCamPos[2])<192;
        int span=central ? 4096 : 8192;
        assert(area==(double)span*span-4*CS_PLAIN*CS_PLAIN);
        assert(farStep==(central ? 256 : 512));
        if (fabsf(csCamPos[0])>CS_PLAIN+50 || fabsf(csCamPos[2])>CS_PLAIN+50)
            assert(samples && nearStep<=CS_VALLEY_STEP);
        expected=count;
        memcpy(csCamFwd,forward,sizeof(forward));
        memcpy(csCamRight,right,sizeof(right));
        replay=1; count=0;
        cs_valley_draw();
        assert(count==expected);
    }
    puts("PASS 320 views: valley coverage, contact heights and identical visible triangles with strip culling");
    return 0;
}
