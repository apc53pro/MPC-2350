/*
 * Copyright (c) 1998, 2024, Oracle and/or its affiliates. All rights reserved.
 * DO NOT ALTER OR REMOVE COPYRIGHT NOTICES OR THIS FILE HEADER.
 *
 * This code is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 only, as
 * published by the Free Software Foundation.  Oracle designates this
 * particular file as subject to the "Classpath" exception as provided
 * by Oracle in the LICENSE file that accompanied this code.
 *
 * This code is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * version 2 for more details (a copy is included in the LICENSE file that
 * accompanied this code).
 *
 * You should have received a copy of the GNU General Public License version
 * 2 along with this work; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA.
 *
 * Please contact Oracle, 500 Oracle Parkway, Redwood Shores, CA 94065 USA
 * or visit www.oracle.com if you need additional information or have any
 * questions.
 */
// Translated from OpenJDK's FdLibm.java, for StrictMath and Math.
#include "fdlibm.h"
#include "vm.h"
#include <string.h>
#pragma GCC optimize ("wrapv")              // as Java's int

#define INFINITY __builtin_inf()
#define PI 0x1.921fb54442d18p1
#define TWO24 0x1.0p24
#define TWO54 0x1.0p54
#define HUGE 1.0e+300
#define USHR(a, n) ((int)((uint32_t)(a) >> ((n) & 31)))
enum { SIGN_BIT = (int)0x80000000, EXP_BITS = 0x7ff00000, EXP_SIGNIF_BITS = 0x7fffffff };

static uint64_t bits(double x) { uint64_t w; memcpy(&w, &x, 8); return w; }
static double value(uint64_t w) { double x; memcpy(&x, &w, 8); return x; }
static int __LO(double x) { return (int)bits(x); }
static int __HI(double x) { return (int)(bits(x) >> 32); }
static double with_low(double x, int low) { return value((bits(x) & 0xffffffff00000000) | (uint32_t)low); }
static double with_high(double x, int high) { return value((uint32_t)bits(x) | (uint64_t)(uint32_t)high << 32); }
static double __HI_LO(int high, int low) { return value((uint64_t)(uint32_t)high << 32 | (uint32_t)low); }
static double power_of_two(int n) { return value((uint64_t)(n + 1023) << 52); }
static double floor_of(double x) {
    int e = (__HI(x) >> 20 & 0x7ff) - 1023;
    if (e >= 52) return x;
    if (e < 0) return x < 0 ? -1.0 : x == 0 || bits(x) >> 63 ? x : 0.0;
    double t = value(bits(x) & ~(0xfffffffffffffull >> e));
    return t > x ? t - 1 : t;
}
static double scale_by(double d, int n) {      // rounded once, as in java.lang.Math
    if (n > 2099) n = 2099;
    if (n < -2099) n = -2099;
    int step = n < 0 ? -512 : 512, t = USHR(n >> 8, 23), first = ((n + t) & 511) - t;
    d *= power_of_two(first);
    for (n -= first; n; n -= step) d *= power_of_two(step);
    return d;
}
static double __kernel_sin(double x, double y, int iy);
static double __kernel_cos(double x, double y);
static double __kernel_tan(double x, double y, int iy);
static int __ieee754_rem_pio2(double x, double *y);
static int __kernel_rem_pio2(double *x, double *y, int e0, int nx, int prec, const int *ipio2);
static double __ieee754_fmod(double x, double y);
static double signedZero(int sign);
static int exponent_of(int hz, int lz);

// ---- sin ----
double fd_sin(double x) {
    double y[2];
    double z = 0.0;
    int n, ix;
    // High word of x.
    ix = __HI(x);
    // |x| ~< pi/4
    ix &= EXP_SIGNIF_BITS;
    if (ix <= 0x3fe921fb) {
        return __kernel_sin(x, z, 0);
    } else if (ix >= EXP_BITS) {  // sin(Inf or NaN) is NaN
        return x - x;
    } else { // argument reduction needed
        n = __ieee754_rem_pio2(x, y);
        switch(n & 3) {
        case 0: return  __kernel_sin(y[0], y[1], 1);
        case 1: return  __kernel_cos(y[0], y[1]);
        case 2: return -__kernel_sin(y[0], y[1], 1);
        default:
            return -__kernel_cos(y[0], y[1]);
        }
    }
}
static const double
    sin_S1  = -0x1.5555555555549p-3,  // -1.66666666666666324348e-01
    sin_S2  =  0x1.111111110f8a6p-7,  //  8.33333333332248946124e-03
    sin_S3  = -0x1.a01a019c161d5p-13, // -1.98412698298579493134e-04
    sin_S4  =  0x1.71de357b1fe7dp-19, //  2.75573137070700676789e-06
    sin_S5  = -0x1.ae5e68a2b9cebp-26, // -2.50507602534068634195e-08
    sin_S6  =  0x1.5d93a5acfd57cp-33; //  1.58969099521155010221e-10
static double __kernel_sin(double x, double y, int iy) {
    double z, r, v;
    int ix;
    ix = __HI(x) & EXP_SIGNIF_BITS;    // high word of x
    if (ix < 0x3e400000) {            // |x| < 2**-27
        if ((int)x == 0)               // generate inexact
            return x;
    }
    z       =  x*x;
    v       =  z*x;
    r       =  sin_S2 + z*(sin_S3 + z*(sin_S4 + z*(sin_S5 + z*sin_S6)));
    if (iy == 0) {
        return x + v*(sin_S1 + z*r);
    } else {
        return x - ((z*(0.5*y - v*r) - y) - v*sin_S1);
    }
}

// ---- cos ----

double fd_cos(double x) {
    double y[2];
    double z = 0.0;
    int n, ix;
    // High word of x.
    ix = __HI(x);
    // |x| ~< pi/4
    ix &= EXP_SIGNIF_BITS;
    if (ix <= 0x3fe921fb) {
        return __kernel_cos(x, z);
    } else if (ix >= EXP_BITS) { // cos(Inf or NaN) is NaN
        return x - x;
    } else { // argument reduction needed
        n = __ieee754_rem_pio2(x,y);
        switch (n & 3) {
        case 0: return  __kernel_cos(y[0], y[1]);
        case 1: return -__kernel_sin(y[0], y[1],1);
        case 2: return -__kernel_cos(y[0], y[1]);
        default:
            return  __kernel_sin(y[0], y[1], 1);
        }
    }
}
static const double
    cos_C1  =  0x1.555555555554cp-5,  //  4.16666666666666019037e-02
    cos_C2  = -0x1.6c16c16c15177p-10, // -1.38888888888741095749e-03
    cos_C3  =  0x1.a01a019cb159p-16,  //  2.48015872894767294178e-05
    cos_C4  = -0x1.27e4f809c52adp-22, // -2.75573143513906633035e-07
    cos_C5  =  0x1.1ee9ebdb4b1c4p-29, //  2.08757232129817482790e-09
    cos_C6  = -0x1.8fae9be8838d4p-37; // -1.13596475577881948265e-11
static double __kernel_cos(double x, double y) {
    double a, hz, z, r, qx = 0.0;
    int ix;
    ix = __HI(x) & EXP_SIGNIF_BITS;       // ix = |x|'s high word
    if (ix < 0x3e400000) {           // if x < 2**27
        if (((int)x) == 0) {          // generate inexact
            return 1.0;
        }
    }
    z  = x*x;
    r  = z*(cos_C1 + z*(cos_C2 + z*(cos_C3 + z*(cos_C4 + z*(cos_C5 + z*cos_C6)))));
    if (ix < 0x3FD33333) {                    // if |x| < 0.3
        return 1.0 - (0.5*z - (z*r - x*y));
    } else {
        if (ix > 0x3fe90000) {               // x > 0.78125
            qx = 0.28125;
        } else {
            qx = __HI_LO(ix - 0x00200000, 0);
        }
        hz = 0.5*z - qx;
        a  = 1.0 - qx;
        return a - (hz - (z*r - x*y));
    }
}

// ---- tan ----

double fd_tan(double x) {
    double y[2];
    double z = 0.0;
    int n, ix;
    // High word of x.
    ix = __HI(x);
    // |x| ~< pi/4
    ix &= EXP_SIGNIF_BITS;
    if (ix <= 0x3fe921fb) {
        return __kernel_tan(x, z, 1);
    } else if (ix >= EXP_BITS) { // tan(Inf or NaN) is NaN
        return x - x;            // NaN
    } else {           // argument reduction needed
        n = __ieee754_rem_pio2(x, y);
        return __kernel_tan(y[0], y[1], 1 - ((n & 1) << 1)); // 1 -- n even; -1 -- n odd
    }
}
static const double
    tan_pio4  =  0x1.921fb54442d18p-1,  // 7.85398163397448278999e-01
    tan_pio4lo=  0x1.1a62633145c07p-55, // 3.06161699786838301793e-17
    tan_T[] = {
     0x1.5555555555563p-2,  //  3.33333333333334091986e-01
     0x1.111111110fe7ap-3,  //  1.33333333333201242699e-01
     0x1.ba1ba1bb341fep-5,  //  5.39682539762260521377e-02
     0x1.664f48406d637p-6,  //  2.18694882948595424599e-02
     0x1.226e3e96e8493p-7,  //  8.86323982359930005737e-03
     0x1.d6d22c9560328p-9,  //  3.59207910759131235356e-03
     0x1.7dbc8fee08315p-10, //  1.45620945432529025516e-03
     0x1.344d8f2f26501p-11, //  5.88041240820264096874e-04
     0x1.026f71a8d1068p-12, //  2.46463134818469906812e-04
     0x1.47e88a03792a6p-14, //  7.81794442939557092300e-05
     0x1.2b80f32f0a7e9p-14, //  7.14072491382608190305e-05
    -0x1.375cbdb605373p-16, // -1.85586374855275456654e-05
     0x1.b2a7074bf7ad4p-16, //  2.59073051863633712884e-05
};
static double __kernel_tan(double x, double y, int iy) {
    double z, r, v, w, s;
    int ix, hx;
    hx = __HI(x);   // high word of x
    ix = hx & EXP_SIGNIF_BITS;     // high word of |x|
    if (ix < 0x3e300000) {  // x < 2**-28
        if ((int)x == 0) {   // generate inexact
            if (((ix | __LO(x)) | (iy + 1)) == 0) {
                return 1.0 / __builtin_fabs(x);
            } else {
                if (iy == 1) {
                    return x;
                } else {    // compute -1 / (x+y) carefully
                    double a, t;
                    z = w = x + y;
                    z= with_low(z, 0);
                    v = y - (z - x);
                    t = a = -1.0 / w;
                    t = with_low(t, 0);
                    s = 1.0 + t * z;
                    return t + a * (s + t * v);
                }
            }
        }
    }
    if (ix >= 0x3FE59428) {  // |x| >= 0.6744
        if ( hx < 0) {
            x = -x;
            y = -y;
        }
        z = tan_pio4 - x;
        w = tan_pio4lo - y;
        x = z + w;
        y = 0.0;
    }
    z       =  x*x;
    w       =  z*z;
    r =    tan_T[1] + w*(tan_T[3] + w*(tan_T[5] + w*(tan_T[7] + w*(tan_T[9]  + w*tan_T[11]))));
    v = z*(tan_T[2] + w*(tan_T[4] + w*(tan_T[6] + w*(tan_T[8] + w*(tan_T[10] + w*tan_T[12])))));
    s = z*x;
    r = y + z*(s*(r + v) + y);
    r += tan_T[0]*s;
    w = x + r;
    if (ix >= 0x3FE59428) {
        v = (double)iy;
        return (double)(1-((hx >> 30) & 2))*(v - 2.0*(x - (w*w/(w + v) - r)));
    }
    if (iy == 1) {
        return w;
    } else {
        //  compute -1.0/(x + r) accurately
        double a,t;
        z = w;
        z = with_low(z, 0);
        v = r - (z - x);   // z + v = r + x
        t = a  = -1.0/w;    // a = -1.0/w
        t = with_low(t, 0);
        s = 1.0 + t*z;
        return t + a*(s + t*v);
    }
}

// ---- remPio2 ----
static const int remPio2_two_over_pi[] = {
    0xA2F983, 0x6E4E44, 0x1529FC, 0x2757D1, 0xF534DD, 0xC0DB62,
    0x95993C, 0x439041, 0xFE5163, 0xABDEBB, 0xC561B7, 0x246E3A,
    0x424DD2, 0xE00649, 0x2EEA09, 0xD1921C, 0xFE1DEB, 0x1CB129,
    0xA73EE8, 0x8235F5, 0x2EBB44, 0x84E99C, 0x7026B4, 0x5F7E41,
    0x3991D6, 0x398353, 0x39F49C, 0x845F8B, 0xBDF928, 0x3B1FF8,
    0x97FFDE, 0x05980F, 0xEF2F11, 0x8B5A0A, 0x6D1F6D, 0x367ECF,
    0x27CB09, 0xB74F46, 0x3F669E, 0x5FEA2D, 0x7527BA, 0xC7EBE5,
    0xF17B3D, 0x0739F7, 0x8A5292, 0xEA6BFB, 0x5FB11F, 0x8D5D08,
    0x560330, 0x46FC7B, 0x6BABF0, 0xCFBC20, 0x9AF436, 0x1DA9E3,
    0x91615E, 0xE61B08, 0x659985, 0x5F14A0, 0x68408D, 0xFFD880,
    0x4D7327, 0x310606, 0x1556CA, 0x73A8C9, 0x60E27B, 0xC08C6B,
};
static const int remPio2_npio2_hw[] = {
    0x3FF921FB, 0x400921FB, 0x4012D97C, 0x401921FB, 0x401F6A7A, 0x4022D97C,
    0x4025FDBB, 0x402921FB, 0x402C463A, 0x402F6A7A, 0x4031475C, 0x4032D97C,
    0x40346B9C, 0x4035FDBB, 0x40378FDB, 0x403921FB, 0x403AB41B, 0x403C463A,
    0x403DD85A, 0x403F6A7A, 0x40407E4C, 0x4041475C, 0x4042106C, 0x4042D97C,
    0x4043A28C, 0x40446B9C, 0x404534AC, 0x4045FDBB, 0x4046C6CB, 0x40478FDB,
    0x404858EB, 0x404921FB,
};
static const double
    remPio2_invpio2 =  0x1.45f306dc9c883p-1,   // 6.36619772367581382433e-01
    remPio2_pio2_1  =  0x1.921fb544p0,         // 1.57079632673412561417e+00
    remPio2_pio2_1t =  0x1.0b4611a626331p-34,  // 6.07710050650619224932e-11
    remPio2_pio2_2  =  0x1.0b4611a6p-34,       // 6.07710050630396597660e-11
    remPio2_pio2_2t =  0x1.3198a2e037073p-69,  // 2.02226624879595063154e-21
    remPio2_pio2_3  =  0x1.3198a2ep-69,        // 2.02226624871116645580e-21
    remPio2_pio2_3t =  0x1.b839a252049c1p-104; // 8.47842766036889956997e-32
static int __ieee754_rem_pio2(double x, double *y) {
    double z = 0.0, w, t, r, fn;
    double tx[3];
    int e0, i, j, nx, n, ix, hx;
    hx = __HI(x);           // high word of x
    ix = hx & EXP_SIGNIF_BITS;
    if (ix <= 0x3fe921fb) {   // |x| ~<= pi/4 , no need for reduction
        y[0] = x;
        y[1] = 0;
        return 0;
    }
    if (ix < 0x4002d97c) {  // |x| < 3pi/4, special case with n=+-1
        if (hx > 0) {
            z = x - remPio2_pio2_1;
            if (ix != 0x3ff921fb) {    // 33+53 bit pi is good enough
                y[0] = z - remPio2_pio2_1t;
                y[1] = (z - y[0]) - remPio2_pio2_1t;
            } else {                // near pi/2, use 33+33+53 bit pi
                z -= remPio2_pio2_2;
                y[0] = z - remPio2_pio2_2t;
                y[1] = (z-y[0])-remPio2_pio2_2t;
            }
            return 1;
        } else {    // negative x
            z = x + remPio2_pio2_1;
            if (ix != 0x3ff921fb) {    // 33+53 bit pi is good enough
                y[0] = z + remPio2_pio2_1t;
                y[1] = (z - y[0]) + remPio2_pio2_1t;
            } else {                // near pi/2, use 33+33+53 bit pi
                z += remPio2_pio2_2;
                y[0] = z + remPio2_pio2_2t;
                y[1] = (z - y[0]) + remPio2_pio2_2t;
            }
            return -1;
        }
    }
    if (ix <= 0x413921fb) { // |x| ~<= 2^19*(pi/2), medium size
        t  = __builtin_fabs(x);
        n  = (int) (t*remPio2_invpio2 + 0.5);
        fn = (double)n;
        r  = t - fn*remPio2_pio2_1;
        w  = fn*remPio2_pio2_1t;    // 1st round good to 85 bit
        if (n < 32 && ix != remPio2_npio2_hw[n - 1]) {
            y[0] = r - w;     // quick check no cancellation
        } else {
            j = ix >> 20;
            y[0] = r - w;
            i = j - (((__HI(y[0])) >> 20) & 0x7ff);
            if (i > 16) {  // 2nd iteration needed, good to 118
                t  = r;
                w  = fn*remPio2_pio2_2;
                r  = t - w;
                w  = fn*remPio2_pio2_2t - ((t - r) - w);
                y[0] = r - w;
                i = j - (((__HI(y[0])) >> 20) & 0x7ff);
                if (i > 49)  { // 3rd iteration need, 151 bits acc
                    t  = r; // will cover all possible cases
                    w  = fn*remPio2_pio2_3;
                    r  = t - w;
                    w  = fn*remPio2_pio2_3t - ((t - r) - w);
                    y[0] = r - w;
                }
            }
        }
        y[1] = (r - y[0]) - w;
        if (hx < 0) {
            y[0] = -y[0];
            y[1] = -y[1];
            return -n;
        } else {
            return n;
        }
    }
    if (ix >= EXP_BITS) {            // x is inf or NaN
        y[0] = y[1] = x - x;
        return 0;
    }
    // set z = scalbn(|x|, exponent_of(x)-23)
    z = with_low(z, __LO(x));
    e0 = (ix >> 20) - 1046;        // e0 = exponent_of(z) - 23;
    z = with_high(z, ix - (e0 << 20));
    for (i=0; i < 2; i++) {
        tx[i] = (double)((int)(z));
        z     = (z - tx[i])*TWO24;
    }
    tx[2] = z;
    nx = 3;
    while (tx[nx - 1] == 0.0) { // skip zero term
        nx--;
    }
    n = __kernel_rem_pio2(tx, y, e0, nx, 2, remPio2_two_over_pi);
    if (hx < 0) {
        y[0] = -y[0];
        y[1] = -y[1];
        return -n;
    }
    return n;
}

// ---- kernelRemPio2 ----
static const int kernelRemPio2_init_jk[] = {2, 3, 4, 6}; // initial value for jk
static const double kernelRemPio2_PIo2[] = {
    0x1.921fb4p0,    // 1.57079625129699707031e+00
    0x1.4442dp-24,   // 7.54978941586159635335e-08
    0x1.846988p-48,  // 5.39030252995776476554e-15
    0x1.8cc516p-72,  // 3.28200341580791294123e-22
    0x1.01b838p-96,  // 1.27065575308067607349e-29
    0x1.a25204p-120, // 1.22933308981111328932e-36
    0x1.382228p-145, // 2.73370053816464559624e-44
    0x1.9f31dp-169,  // 2.16741683877804819444e-51
};
static double
    twon24  = 0x1.0p-24; // 5.96046447753906250000e-08
static int __kernel_rem_pio2(double *x, double *y, int e0, int nx, int prec, const int *ipio2) {
    int jz, jx, jv, jp, jk, carry, n, i, j, k, m, q0, ih;
    int iq[20];
    double z,fw;
    double f[20];
    double fq[20] = {0};
    double q[20];
    // initialize jk
    jk = kernelRemPio2_init_jk[prec];
    jp = jk;
    // determine jx, jv, q0, note that 3 > q0
    jx = nx - 1;
    jv = (e0 - 3)/24;
    if (jv < 0) {
        jv = 0;
    }
    q0 =  e0 - 24*(jv + 1);
    // set up f[0] to f[jx+jk] where f[jx+jk] = ipio2[jv+jk]
    j = jv - jx;
    m = jx + jk;
    for (i = 0; i <= m; i++, j++) {
        f[i] = (j < 0) ? 0.0 : (double) ipio2[j];
    }
    // compute q[0],q[1],...q[jk]
    for (i=0; i <= jk; i++) {
        for(j = 0, fw = 0.0; j <= jx; j++) {
            fw += x[j]*f[jx + i - j];
        }
        q[i] = fw;
    }
    jz = jk;
    while(true) {
        // distill q[] into iq[] reversingly
        for(i=0, j=jz, z=q[jz]; j > 0; i++, j--) {
            fw    =  (double)((int)(twon24* z));
            iq[i] =  (int)(z - TWO24*fw);
            z     =  q[j - 1] + fw;
        }
        // compute n
        z  = scale_by(z, q0);              // actual value of z
        z -= 8.0*floor_of(z*0.125);        // trim off integer >= 8
        n  = (int) z;
        z -= (double)n;
        ih = 0;
        if (q0 > 0) {      // need iq[jz - 1] to determine n
            i  = (iq[jz - 1] >> (24 - q0));
            n += i;
            iq[jz - 1] -= i << (24 - q0);
            ih = iq[jz - 1] >> (23 - q0);
        } else if (q0 == 0) {
            ih = iq[jz-1]>>23;
        } else if (z >= 0.5) {
            ih=2;
        }
        if (ih > 0) {      // q > 0.5
            n += 1;
            carry = 0;
            for (i=0; i < jz; i++) {        // compute 1-q
                j = iq[i];
                if (carry == 0) {
                    if (j != 0) {
                        carry = 1;
                        iq[i] = 0x1000000 - j;
                    }
                } else {
                    iq[i] = 0xffffff - j;
                }
            }
            if (q0 > 0) {          // rare case: chance is 1 in 12
                switch(q0) {
                case 1:
                    iq[jz-1] &= 0x7fffff;
                    break;
                case 2:
                    iq[jz-1] &= 0x3fffff;
                    break;
                }
            }
            if (ih == 2) {
                z = 1.0 - z;
                if (carry != 0) {
                    z -= scale_by(1.0, q0);
                }
            }
        }
        // check if recomputation is needed
        if (z == 0.0) {
            j = 0;
            for (i = jz - 1; i >= jk; i--) {
                j |= iq[i];
            }
            if (j == 0) { // need recomputation
                for(k=1; iq[jk - k] == 0; k++);   // k = no. of terms needed
                for(i = jz + 1; i <= jz + k; i++) {   // add q[jz+1] to q[jz+k]
                    f[jx + i] = (double) ipio2[jv + i];
                    for (j=0, fw = 0.0; j <= jx; j++) {
                        fw += x[j]*f[jx + i - j];
                    }
                    q[i] = fw;
                }
                jz += k;
                continue;
            } else {
                break;
            }
        } else {
            break;
        }
    }
    // chop off zero terms
    if (z == 0.0) {
        jz -= 1;
        q0 -= 24;
        while (iq[jz] == 0) {
            jz--;
            q0-=24;
        }
    } else { // break z into 24-bit if necessary
        z = scale_by(z, -q0);
        if (z >= TWO24) {
            fw = (double)((int)(twon24*z));
            iq[jz] = (int)(z - TWO24*fw);
            jz += 1;
            q0 += 24;
            iq[jz] = (int) fw;
        } else {
            iq[jz] = (int) z;
        }
    }
    // convert integer "bit" chunk to floating-point value
    fw = scale_by(1.0, q0);
    for(i = jz; i>=0; i--) {
        q[i] = fw*(double)iq[i];
        fw *= twon24;
    }
    // compute kernelRemPio2_PIo2[0,...,jp]*q[jz,...,0]
    for(i = jz; i>=0; i--) {
        for (fw = 0.0, k = 0; k <= jp && k <= jz-i; k++) {
            fw += kernelRemPio2_PIo2[k]*q[i + k];
        }
        fq[jz - i] = fw;
    }
    // compress fq[] into y[]
    switch(prec) {
    case 0:
        fw = 0.0;
        for (i = jz; i >=0; i--) {
            fw += fq[i];
        }
        y[0] = (ih == 0)? fw: -fw;
        break;
    case 1:
    case 2:
        fw = 0.0;
        for (i = jz; i>=0; i--) {
            fw += fq[i];
        }
        y[0] = (ih == 0) ? fw: -fw;
        fw = fq[0] - fw;
        for (i = 1; i <= jz; i++) {
            fw += fq[i];
        }
        y[1] = (ih == 0)? fw: -fw;
        break;
    case 3:     // painful
        for (i = jz; i > 0; i--) {
            fw      = fq[i - 1] + fq[i];
            fq[i]  += fq[i - 1] - fw;
            fq[i - 1] = fw;
        }
        for (i = jz; i>1; i--) {
            fw      = fq[i - 1] + fq[i];
            fq[i]  += fq[i - 1] - fw;
            fq[i-1] = fw;
        }
        for (fw = 0.0, i = jz; i >= 2; i--) {
            fw += fq[i];
        }
        if (ih == 0) {
            y[0] =  fq[0];
            y[1] =  fq[1];
            y[2] =  fw;
        } else {
            y[0] = -fq[0];
            y[1] = -fq[1];
            y[2] = -fw;
        }
    }
    return n & 7;
}

// ---- asin ----

static const double
    asin_pio2_hi = 0x1.921fb54442d18p0,   //  1.57079632679489655800e+00
    asin_pio2_lo = 0x1.1a62633145c07p-54, //  6.12323399573676603587e-17
    asin_pio4_hi = 0x1.921fb54442d18p-1,  //  7.85398163397448278999e-01
// coefficient for R(x^2)
    asin_pS0 =  0x1.5555555555555p-3,     //  1.66666666666666657415e-01
    asin_pS1 = -0x1.4d61203eb6f7dp-2,     // -3.25565818622400915405e-01
    asin_pS2 =  0x1.9c1550e884455p-3,     //  2.01212532134862925881e-01
    asin_pS3 = -0x1.48228b5688f3bp-5,     // -4.00555345006794114027e-02
    asin_pS4 =  0x1.9efe07501b288p-11,    //  7.91534994289814532176e-04
    asin_pS5 =  0x1.23de10dfdf709p-15,    //  3.47933107596021167570e-05
    asin_qS1 = -0x1.33a271c8a2d4bp1,      // -2.40339491173441421878e+00
    asin_qS2 =  0x1.02ae59c598ac8p1,      //  2.02094576023350569471e+00
    asin_qS3 = -0x1.6066c1b8d0159p-1,     // -6.88283971605453293030e-01
    asin_qS4 =  0x1.3b8c5b12e9282p-4;     //  7.70381505559019352791e-02
double fd_asin(double x) {
    double t = 0, w, p, q, c, r, s;
    int hx, ix;
    hx = __HI(x);
    ix = hx & EXP_SIGNIF_BITS;
    if (ix >= 0x3ff00000) {           // |x| >= 1
        if(((ix - 0x3ff00000) | __LO(x)) == 0) {
            // asin(1) = +-pi/2 with inexact
            return x*asin_pio2_hi + x*asin_pio2_lo;
        }
        return (x - x)/(x - x);         // asin(|x| > 1) is NaN
    } else if (ix < 0x3fe00000) {     // |x| < 0.5
        if (ix < 0x3e400000) {        // if |x| < 2**-27
            if (HUGE + x > 1.0) {// return x with inexact if x != 0
                return x;
            }
        } else {
            t = x*x;
        }
        p = t*(asin_pS0 + t*(asin_pS1 + t*(asin_pS2 + t*(asin_pS3 + t*(asin_pS4 + t*asin_pS5)))));
        q = 1.0 + t*(asin_qS1 + t*(asin_qS2 + t*(asin_qS3 + t*asin_qS4)));
        w = p/q;
        return x + x*w;
    }
    // 1 > |x| >= 0.5
    w = 1.0 - __builtin_fabs(x);
    t = w*0.5;
    p = t*(asin_pS0 + t*(asin_pS1 + t*(asin_pS2 + t*(asin_pS3 + t*(asin_pS4 + t*asin_pS5)))));
    q = 1.0 + t*(asin_qS1 + t*(asin_qS2 + t*(asin_qS3 + t*asin_qS4)));
    s = __builtin_sqrt(t);
    if (ix >= 0x3FEF3333) {    // if |x| > 0.975
        w = p/q;
        t = asin_pio2_hi - (2.0*(s + s*w) - asin_pio2_lo);
    } else {
        w  = s;
        w  = with_low(w, 0);
        c  = (t - w*w)/(s + w);
        r  = p/q;
        p  = 2.0*s*r - (asin_pio2_lo - 2.0*c);
        q  = asin_pio4_hi - 2.0*w;
        t  = asin_pio4_hi - (p - q);
    }
    return (hx > 0) ? t : -t;
}

// ---- acos ----

static const double
    acos_pio2_hi =  0x1.921fb54442d18p0,   //  1.57079632679489655800e+00
    acos_pio2_lo =  0x1.1a62633145c07p-54, //  6.12323399573676603587e-17
    acos_pS0     =  0x1.5555555555555p-3,  //  1.66666666666666657415e-01
    acos_pS1     = -0x1.4d61203eb6f7dp-2,  // -3.25565818622400915405e-01
    acos_pS2     =  0x1.9c1550e884455p-3,  //  2.01212532134862925881e-01
    acos_pS3     = -0x1.48228b5688f3bp-5,  // -4.00555345006794114027e-02
    acos_pS4     =  0x1.9efe07501b288p-11, //  7.91534994289814532176e-04
    acos_pS5     =  0x1.23de10dfdf709p-15, //  3.47933107596021167570e-05
    acos_qS1     = -0x1.33a271c8a2d4bp1,   // -2.40339491173441421878e+00
    acos_qS2     =  0x1.02ae59c598ac8p1,   //  2.02094576023350569471e+00
    acos_qS3     = -0x1.6066c1b8d0159p-1,  // -6.88283971605453293030e-01
    acos_qS4     =  0x1.3b8c5b12e9282p-4;  //  7.70381505559019352791e-02
double fd_acos(double x) {
    double z, p, q, r, w, s, c, df;
    int hx, ix;
    hx = __HI(x);
    ix = hx & EXP_SIGNIF_BITS;
    if (ix >= 0x3ff00000) {    // |x| >= 1
        if (((ix - 0x3ff00000) | __LO(x)) == 0) {  // |x| == 1
            if (hx > 0) {// acos(1) = 0
                return 0.0;
            }else {       // acos(-1)= pi
                return PI + 2.0*acos_pio2_lo;
            }
        }
        return (x - x)/(x - x);         // acos(|x| > 1) is NaN
    }
    if (ix < 0x3fe00000) {     // |x| < 0.5
        if (ix <= 0x3c600000) {  // if |x| < 2**-57
            return acos_pio2_hi + acos_pio2_lo;
        }
        z = x*x;
        p = z*(acos_pS0 + z*(acos_pS1 + z*(acos_pS2 + z*(acos_pS3 + z*(acos_pS4 + z*acos_pS5)))));
        q = 1.0 + z*(acos_qS1 + z*(acos_qS2 + z*(acos_qS3 + z*acos_qS4)));
        r = p/q;
        return acos_pio2_hi - (x - (acos_pio2_lo - x*r));
    } else if (hx < 0) {             // x < -0.5
        z = (1.0 + x)*0.5;
        p = z*(acos_pS0 + z*(acos_pS1 + z*(acos_pS2 + z*(acos_pS3 + z*(acos_pS4 + z*acos_pS5)))));
        q = 1.0 + z*(acos_qS1 + z*(acos_qS2 + z*(acos_qS3 + z*acos_qS4)));
        s = __builtin_sqrt(z);
        r = p/q;
        w = r*s - acos_pio2_lo;
        return PI - 2.0*(s+w);
    } else {                        // x > 0.5
        z = (1.0 - x)*0.5;
        s = __builtin_sqrt(z);
        df = s;
        df = with_low(df, 0);
        c  = (z - df*df)/(s + df);
        p = z*(acos_pS0 + z*(acos_pS1 + z*(acos_pS2 + z*(acos_pS3 + z*(acos_pS4 + z*acos_pS5)))));
        q = 1.0 + z*(acos_qS1 + z*(acos_qS2 + z*(acos_qS3 + z*acos_qS4)));
        r = p/q;
        w = r*s + c;
        return 2.0*(df + w);
    }
}

// ---- atan ----

static const double atan_atanhi[] = {
    0x1.dac670561bb4fp-2,  // atan(0.5)hi 4.63647609000806093515e-01
    0x1.921fb54442d18p-1,  // atan(1.0)hi 7.85398163397448278999e-01
    0x1.f730bd281f69bp-1,  // atan(1.5)hi 9.82793723247329054082e-01
    0x1.921fb54442d18p0,   // atan(inf)hi 1.57079632679489655800e+00
};
static const double atan_atanlo[] = {
    0x1.a2b7f222f65e2p-56, // atan(0.5)lo 2.26987774529616870924e-17
    0x1.1a62633145c07p-55, // atan(1.0)lo 3.06161699786838301793e-17
    0x1.007887af0cbbdp-56, // atan(1.5)lo 1.39033110312309984516e-17
    0x1.1a62633145c07p-54, // atan(inf)lo 6.12323399573676603587e-17
};
static const double atan_aT[] = {
     0x1.555555555550dp-2, //  3.33333333333329318027e-01
    -0x1.999999998ebc4p-3, // -1.99999999998764832476e-01
     0x1.24924920083ffp-3, //  1.42857142725034663711e-01
    -0x1.c71c6fe231671p-4, // -1.11111104054623557880e-01
     0x1.745cdc54c206ep-4, //  9.09088713343650656196e-02
    -0x1.3b0f2af749a6dp-4, // -7.69187620504482999495e-02
     0x1.10d66a0d03d51p-4, //  6.66107313738753120669e-02
    -0x1.dde2d52defd9ap-5, // -5.83357013379057348645e-02
     0x1.97b4b24760debp-5, //  4.97687799461593236017e-02
    -0x1.2b4442c6a6c2fp-5, // -3.65315727442169155270e-02
     0x1.0ad3ae322da11p-6, //  1.62858201153657823623e-02
};
double fd_atan(double x) {
    double w, s1, s2, z;
    int ix, hx, id;
    hx = __HI(x);
    ix = hx & EXP_SIGNIF_BITS;
    if (ix >= 0x44100000) {    // if |x| >= 2^66
        if (ix > EXP_BITS ||
            (ix == EXP_BITS && (__LO(x) != 0))) {
            return x+x;             // NaN
        }
        if (hx > 0) {
            return atan_atanhi[3] + atan_atanlo[3];
        } else {
            return -atan_atanhi[3] - atan_atanlo[3];
        }
    } if (ix < 0x3fdc0000) {        // |x| < 0.4375
        if (ix < 0x3e200000) {      // |x| < 2^-29
            if (HUGE + x > 1.0) { // raise inexact
                return x;
            }
        }
        id = -1;
    } else {
        x = __builtin_fabs(x);
        if (ix < 0x3ff30000) {         // |x| < 1.1875
            if (ix < 0x3fe60000) {      // 7/16 <= |x| < 11/16
                id = 0;
                x = (2.0*x - 1.0)/(2.0 + x);
            } else {                    // 11/16 <= |x| < 19/16
                id = 1;
                x  = (x - 1.0)/(x + 1.0);
            }
        } else {
            if (ix < 0x40038000) {      // |x| < 2.4375
                id = 2;
                x  = (x - 1.5)/(1.0 + 1.5*x);
            } else {                    // 2.4375 <= |x| < 2^66
                id = 3;
                x  = -1.0/x;
            }
        }
    }
    // end of argument reduction
    z = x*x;
    w = z*z;
    // break sum from i=0 to 10 atan_aT[i]z**(i+1) into odd and even poly
    s1 = z*(atan_aT[0] + w*(atan_aT[2] + w*(atan_aT[4] + w*(atan_aT[6] + w*(atan_aT[8] + w*atan_aT[10])))));
    s2 = w*(atan_aT[1] + w*(atan_aT[3] + w*(atan_aT[5] + w*(atan_aT[7] + w*atan_aT[9]))));
    if (id < 0) {
        return x - x*(s1 + s2);
    } else {
        z = atan_atanhi[id] - ((x*(s1+s2) - atan_atanlo[id]) - x);
        return (hx < 0) ? -z: z;
    }
}

// ---- atan2 ----

static const double
    atan2_tiny    = 1.0e-300,
    atan2_pi_o_4  = 0x1.921fb54442d18p-1,  // 7.8539816339744827900E-01
    atan2_pi_o_2  = 0x1.921fb54442d18p0,   // 1.5707963267948965580E+00
    atan2_pi_lo   = 0x1.1a62633145c07p-53; // 1.2246467991473531772E-16
double fd_atan2(double y, double x) {
    double z;
    int k, m, hx, hy, ix, iy;
     int lx, ly;
    hx = __HI(x);
    ix = hx & EXP_SIGNIF_BITS;
    lx = __LO(x);
    hy = __HI(y);
    iy = hy & EXP_SIGNIF_BITS;
    ly = __LO(y);
    if (__builtin_isnan(x) || __builtin_isnan(y))
        return x + y;
    if (((hx - 0x3ff00000) | lx) == 0) // x = 1.0
        return fd_atan(y);
    m = ((hy >> 31) & 1)|((hx >> 30) & 2);  // 2*sign(x) + sign(y)
    // when y = 0
    if ((iy | ly) == 0) {
        switch(m) {
        case 0:
        case 1: return y;               // atan(+/-0, +anything)  = +/-0
        case 2: return  PI + atan2_tiny; // atan(+0,   -anything)  =  pi
        case 3: return -PI - atan2_tiny; // atan(-0,   -anything)  = -pi
        }
    }
    // when x = 0
    if ((ix | lx) == 0) {
        return (hy < 0)?  -atan2_pi_o_2 - atan2_tiny : atan2_pi_o_2 + atan2_tiny;
    }
    // when x is INF
    if (ix == EXP_BITS) {
        if (iy == EXP_BITS) {
            switch(m) {
            case 0: return  atan2_pi_o_4 + atan2_tiny;      // atan(+INF, +INF)
            case 1: return -atan2_pi_o_4 - atan2_tiny;      // atan(-INF, +INF)
            case 2: return  3.0*atan2_pi_o_4 + atan2_tiny;  // atan(+INF, -INF)
            case 3: return -3.0*atan2_pi_o_4 - atan2_tiny;  // atan(-INF, -INF)
            }
        } else {
            switch(m) {
            case 0: return  0.0;                // atan(+..., +INF)
            case 1: return -0.0;                // atan(-..., +INF)
            case 2: return  PI + atan2_tiny;     // atan(+..., -INF)
            case 3: return -PI - atan2_tiny;     // atan(-..., -INF)
            }
        }
    }
    // when y is INF
    if (iy == EXP_BITS) {
        return (hy < 0)? -atan2_pi_o_2 - atan2_tiny : atan2_pi_o_2 + atan2_tiny;
    }
    // compute y/x
    k = (iy - ix) >> 20;
    if (k > 60) {   // |y/x| >  2**60
        z = atan2_pi_o_2+0.5*atan2_pi_lo;
    } else if (hx < 0 && k < -60) { // |y|/x < -2**60
        z = 0.0;
    } else { // safe to do y/x
        z = fd_atan(__builtin_fabs(y/x));
    }
    switch (m) {
    case 0:  return  z;                     // atan(+, +)
    case 1:  return -z;                     // atan(-, +)
    case 2:  return  PI - (z - atan2_pi_lo); // atan(+, -)
    default: return (z - atan2_pi_lo) - PI;  // atan(-, -), case 3
    }
}

// ---- cbrt ----
// unsigned
static const int cbrt_B1 = 715094163;
static const int cbrt_B2 = 696219795;
static const double cbrt_C =  0x1.15f15f15f15f1p-1; //   19/35   ~= 5.42857142857142815906e-01
static const double cbrt_D = -0x1.691de2532c834p-1; // -864/1225 ~= 7.05306122448979611050e-01
static const double cbrt_E =  0x1.6a0ea0ea0ea0fp0;  //   99/70   ~= 1.41428571428571436819e+00
static const double cbrt_F =  0x1.9b6db6db6db6ep0;  //   45/28   ~= 1.60714285714285720630e+00
static const double cbrt_G =  0x1.6db6db6db6db7p-2; //    5/14   ~= 3.57142857142857150787e-01

double fd_cbrt(double x) {
    double  t = 0.0;
    double sign;
    if (x == 0.0 || !__builtin_isfinite(x))
        return x; // Handles signed zeros properly
    sign = (x < 0.0) ? -1.0:  1.0;
    x = __builtin_fabs(x);   // x <- |x|
    // Rough cbrt to 5 bits
    if (x < 0x1.0p-1022) {     // subnormal number
        t = 0x1.0p54;          // set t= 2**54
        t *= x;
        t = with_high(t, __HI(t)/3 + cbrt_B2);
    } else {
        int hx = __HI(x);           // high word of x
        t = with_high(t, hx/3 + cbrt_B1);
    }
    // New cbrt to 23 bits, may be implemented in single precision
    double  r, s, w;
    r = t * t/x;
    s = cbrt_C + r*t;
    t *= cbrt_G + cbrt_F/(s + cbrt_E + cbrt_D/s);
    // Chopped to 20 bits and make it larger than cbrt(x)
    t = with_low(t, 0);
    t = with_high(t, __HI(t) + 0x00000001);
    // One step newton iteration to 53 bits with error less than 0.667 ulps
    s = t * t;          // t*t is exact
    r = x / s;
    w = t + t;
    r = (r - t)/(w + r);  // r-s is exact
    t = t + t*r;
    // Restore the original sign bit
    return sign * t;
}

// ---- hypot ----
static const double TWO_MINUS_600 = 0x1.0p-600;
static const double TWO_PLUS_600  = 0x1.0p+600;

double fd_hypot(double x, double y) {
    double a = __builtin_fabs(x);
    double b = __builtin_fabs(y);
    if (!__builtin_isfinite(a) || !__builtin_isfinite(b)) {
        if (a == INFINITY || b == INFINITY)
            return INFINITY;
        else
            return a + b; // Propagate NaN significand bits
    }
    if (b > a) {
        double tmp = a;
        a = b;
        b = tmp;
    }
    // Doing bitwise conversion after screening for NaN allows
    // the code to not worry about the possibility of
    // "negative" NaN values.
    // Note: the ha and hb variables are the high-order
    // 32-bits of a and b stored as integer values. The ha and
    // hb values are used first for a rough magnitude
    // comparison of a and b and second for simulating higher
    // precision by allowing a and b, respectively, to be
    // decomposed into non-overlapping portions. Both of these
    // uses could be eliminated. The magnitude comparison
    // could be eliminated by extracting and comparing the
    // exponents of a and b or just be performing a
    // floating-point divide.  Splitting a floating-point
    // number into non-overlapping portions can be
    // accomplished by judicious use of multiplies and
    // additions. For details see T. J. Dekker, A Floating-Point
    // Technique for Extending the Available Precision,
    // Numerische Mathematik, vol. 18, 1971, pp.224-242 and
    // subsequent work.
    int ha = __HI(a);        // high word of a
    int hb = __HI(b);        // high word of b
    if ((ha - hb) > 0x3c00000) {
        return a + b;  // x / y > 2**60
    }
    int k = 0;
    if (a > 0x1.00000ffffffffp500) {   // a > ~2**500
        // scale a and b by 2**-600
        ha -= 0x25800000;
        hb -= 0x25800000;
        a = a * TWO_MINUS_600;
        b = b * TWO_MINUS_600;
        k += 600;
    }
    double t1, t2;
    if (b < 0x1.0p-500) {   // b < 2**-500
        if (b < 0x1.0p-1022) {      // subnormal b or 0 */
            if (b == 0.0)
                return a;
            t1 = 0x1.0p1022;   // t1 = 2^1022
            b *= t1;
            a *= t1;
            k -= 1022;
        } else {            // scale a and b by 2^600
            ha += 0x25800000;       // a *= 2^600
            hb += 0x25800000;       // b *= 2^600
            a = a * TWO_PLUS_600;
            b = b * TWO_PLUS_600;
            k -= 600;
        }
    }
    // medium size a and b
    double w = a - b;
    if (w > b) {
        t1 = 0;
        t1 = with_high(t1, ha);
        t2 = a - t1;
        w  = __builtin_sqrt(t1*t1 - (b*(-b) - t2 * (a + t1)));
    } else {
        double y1, y2;
        a  = a + a;
        y1 = 0;
        y1 = with_high(y1, hb);
        y2 = b - y1;
        t1 = 0;
        t1 = with_high(t1, ha + 0x00100000);
        t2 = a - t1;
        w  = __builtin_sqrt(t1*y1 - (w*(-w) - (t1*y2 + t2*b)));
    }
    if (k != 0) {
        return power_of_two(k) * w;
    } else
        return w;
}

// ---- pow ----

double fd_pow(double x, double y) {
    double z;
    double r, s, t, u, v, w;
    int i, j, k, n;
    // y == zero: x**0 = 1
    if (y == 0.0)
        return 1.0;
    // +/-NaN return x + y to propagate NaN significands
    if (__builtin_isnan(x) || __builtin_isnan(y))
        return x + y;
    double y_abs = __builtin_fabs(y);
    double x_abs   = __builtin_fabs(x);
    // Special values of y
    if (y == 2.0) {
        return x * x;
    } else if (y == 0.5) {
        if (x >= -0x1.fffffffffffffp1023) // Handle x == -infinity later
            return __builtin_sqrt(x + 0.0); // Add 0.0 to properly handle x == -0.0
    } else if (y_abs == 1.0) {        // y is  +/-1
        return (y == 1.0) ? x : 1.0 / x;
    } else if (y_abs == INFINITY) {       // y is +/-infinity
        if (x_abs == 1.0)
            return  y - y;         // inf**+/-1 is NaN
        else if (x_abs > 1.0) // (|x| > 1)**+/-inf = inf, 0
            return (y >= 0) ? y : 0.0;
        else                       // (|x| < 1)**-/+inf = inf, 0
            return (y < 0) ? -y : 0.0;
    }
    int hx = __HI(x);
    int ix = hx & EXP_SIGNIF_BITS;
    int y_is_int  = 0;
    if (hx < 0) {
        if (y_abs >= 0x1.0p53)   // |y| >= 2^53 = 9.007199254740992E15
            y_is_int = 2; // y is an even integer since ulp(2^53) = 2.0
        else if (y_abs >= 1.0) { // |y| >= 1.0
            int64_t y_abs_as_long = (int64_t) y_abs;
            if ( ((double) y_abs_as_long) == y_abs) {
                y_is_int = 2 -  (int)(y_abs_as_long & 0x1L);
            }
        }
    }
    // Special value of x
    if (x_abs == 0.0 ||
        x_abs == INFINITY ||
        x_abs == 1.0) {
        z = x_abs;                 // x is +/-0, +/-inf, +/-1
        if (y < 0.0)
            z = 1.0/z;     // z = (1/|x|)
        if (hx < 0) {
            if (((ix - 0x3ff00000) | y_is_int) == 0) {
                z = (z-z)/(z-z); // (-1)**non-int is NaN
            } else if (y_is_int == 1)
                z = -1.0 * z;             // (x < 0)**odd = -(|x|**odd)
        }
        return z;
    }
    n = (hx >> 31) + 1;
    // (x < 0)**(non-int) is NaN
    if ((n | y_is_int) == 0)
        return (x - x)/(x - x);
    s = 1.0; // s (sign of result -ve**odd) = -1 else = 1
    if ( (n | (y_is_int - 1)) == 0)
        s = -1.0; // (-ve)**(odd int)
    double p_h, p_l, t1, t2;
    // |y| is huge
    if (y_abs > 0x1.00000ffffffffp31) { // if |y| > ~2**31
        double INV_LN2   =  0x1.71547652b82fep0;   //  1.44269504088896338700e+00 = 1/ln2
        double INV_LN2_H =  0x1.715476p0;            //  1.44269502162933349609e+00 = 24 bits of 1/ln2
        double INV_LN2_L =  0x1.4ae0bf85ddf44p-26; //  1.92596299112661746887e-08 = 1/ln2 tail
        // Over/underflow if x is not close to one
        if (x_abs < 0x1.fffff00000000p-1) // |x| < ~0.9999995231628418
            return (y < 0.0) ? s * INFINITY : s * 0.0;
        if (x_abs > 0x1.00000ffffffffp0)         // |x| > ~1.0
            return (y > 0.0) ? s * INFINITY : s * 0.0;
        t = x_abs - 1.0;        // t has 20 trailing zeros
        w = (t * t) * (0.5 - t * (0.3333333333333333333333 - t * 0.25));
        u = INV_LN2_H * t;      // INV_LN2_H has 21 sig. bits
        v =  t * INV_LN2_L - w * INV_LN2;
        t1 = u + v;
        t1 =with_low(t1, 0);
        t2 = v - (t1 - u);
    } else {
        double CP      =  0x1.ec709dc3a03fdp-1;  //  9.61796693925975554329e-01 = 2/(3ln2)
        double CP_H    =  0x1.ec709ep-1;           //  9.61796700954437255859e-01 = (float)cp
        double CP_L    = -0x1.e2fe0145b01f5p-28; // -7.02846165095275826516e-09 = tail of CP_H
        double z_h, z_l, ss, s2, s_h, s_l, t_h, t_l;
        n = 0;
        // Take care of subnormal numbers
        if (ix < 0x00100000) {
            x_abs *= 0x1.0p53; // 2^53 = 9007199254740992.0
            n -= 53;
            ix = __HI(x_abs);
        }
        n  += ((ix) >> 20) - 0x3ff;
        j  = ix & 0x000fffff;
        // Determine interval
        ix = j | 0x3ff00000;          // Normalize ix
        if (j <= 0x3988E)
            k = 0;         // |x| <sqrt(3/2)
        else if (j < 0xBB67A)
            k = 1;         // |x| <sqrt(3)
        else {
            k = 0;
            n += 1;
            ix -= 0x00100000;
        }
        x_abs = with_high(x_abs, ix);
        // Compute ss = s_h + s_l = (x-1)/(x+1) or (x-1.5)/(x+1.5)
        double BP[]    = {1.0,
                               1.5};
        double DP_H[]  = {0.0,
                                0x1.2b8034p-1};        // 5.84962487220764160156e-01
        double DP_L[]  = {0.0,
                                0x1.cfdeb43cfd006p-27};// 1.35003920212974897128e-08
        // Poly coefs for (3/2)*(log(x)-2s-2/3*s**3
        double L1      =  0x1.3333333333303p-1;  //  5.99999999999994648725e-01
        double L2      =  0x1.b6db6db6fabffp-2;  //  4.28571428578550184252e-01
        double L3      =  0x1.55555518f264dp-2;  //  3.33333329818377432918e-01
        double L4      =  0x1.17460a91d4101p-2;  //  2.72728123808534006489e-01
        double L5      =  0x1.d864a93c9db65p-3;  //  2.30660745775561754067e-01
        double L6      =  0x1.a7e284a454eefp-3;  //  2.06975017800338417784e-01
        u = x_abs - BP[k];               // BP[0]=1.0, BP[1]=1.5
        v = 1.0 / (x_abs + BP[k]);
        ss = u * v;
        s_h = ss;
        s_h = with_low(s_h, 0);
        // t_h=x_abs + BP[k] High
        t_h = 0.0;
        t_h = with_high(t_h, ((ix >> 1) | 0x20000000) + 0x00080000 + (k << 18) );
        t_l = x_abs - (t_h - BP[k]);
        s_l = v * ((u - s_h * t_h) - s_h * t_l);
        // Compute log(x_abs)
        s2 = ss * ss;
        r = s2 * s2* (L1 + s2 * (L2 + s2 * (L3 + s2 * (L4 + s2 * (L5 + s2 * L6)))));
        r += s_l * (s_h + ss);
        s2  = s_h * s_h;
        t_h = 3.0 + s2 + r;
        t_h = with_low(t_h, 0);
        t_l = r - ((t_h - 3.0) - s2);
        // u+v = ss*(1+...)
        u = s_h * t_h;
        v = s_l * t_h + t_l * ss;
        // 2/(3log2)*(ss + ...)
        p_h = u + v;
        p_h = with_low(p_h, 0);
        p_l = v - (p_h - u);
        z_h = CP_H * p_h;             // CP_H + CP_L = 2/(3*log2)
        z_l = CP_L * p_h + p_l * CP + DP_L[k];
        // log2(x_abs) = (ss + ..)*2/(3*log2) = n + DP_H + z_h + z_l
        t = (double)n;
        t1 = (((z_h + z_l) + DP_H[k]) + t);
        t1 = with_low(t1, 0);
        t2 = z_l - (((t1 - t) - DP_H[k]) - z_h);
    }
    // Split up y into (y1 + y2) and compute (y1 + y2) * (t1 + t2)
    double y1  = y;
    y1 = with_low(y1, 0);
    p_l = (y - y1) * t1 + y * t2;
    p_h = y1 * t1;
    z = p_l + p_h;
    j = __HI(z);
    i = __LO(z);
    if (j >= 0x40900000) {                           // z >= 1024
        if (((j - 0x40900000) | i)!=0)               // if z > 1024
            return s * INFINITY;                     // Overflow
        else {
            double OVT     =  8.0085662595372944372e-0017; // -(1024-log2(ovfl+.5ulp))
            if (p_l + OVT > z - p_h)
                return s * INFINITY;   // Overflow
        }
    } else if ((j & EXP_SIGNIF_BITS) >= 0x4090cc00 ) {        // z <= -1075
        if (((j - 0xc090cc00) | i)!=0)           // z < -1075
            return s * 0.0;           // Underflow
        else {
            if (p_l <= z - p_h)
                return s * 0.0;      // Underflow
        }
    }
    // Poly coefs for (3/2)*(log(x)-2s-2/3*s**3
    double P1      =  0x1.555555555553ep-3;  //  1.66666666666666019037e-01
    double P2      = -0x1.6c16c16bebd93p-9;  // -2.77777777770155933842e-03
    double P3      =  0x1.1566aaf25de2cp-14; //  6.61375632143793436117e-05
    double P4      = -0x1.bbd41c5d26bf1p-20; // -1.65339022054652515390e-06
    double P5      =  0x1.6376972bea4d0p-25; //  4.13813679705723846039e-08
    double LG2     =  0x1.62e42fefa39efp-1;  //  6.93147180559945286227e-01
    double LG2_H   =  0x1.62e43p-1;            //  6.93147182464599609375e-01
    double LG2_L   = -0x1.05c610ca86c39p-29; // -1.90465429995776804525e-09
    i = j & EXP_SIGNIF_BITS;
    k = (i >> 20) - 0x3ff;
    n = 0;
    if (i > 0x3fe00000) {              // if |z| > 0.5, set n = [z + 0.5]
        n = j + (0x00100000 >> (k + 1));
        k = ((n & EXP_SIGNIF_BITS) >> 20) - 0x3ff;     // new k for n
        t = 0.0;
        t = with_high(t, (n & ~(0x000fffff >> k)) );
        n = ((n & 0x000fffff) | 0x00100000) >> (20 - k);
        if (j < 0)
            n = -n;
        p_h -= t;
    }
    t = p_l + p_h;
    t = with_low(t, 0);
    u = t * LG2_H;
    v = (p_l - (t - p_h)) * LG2 + t * LG2_L;
    z = u + v;
    w = v - (z - u);
    t  = z * z;
    t1  = z - t * (P1 + t * (P2 + t * (P3 + t * (P4 + t * P5))));
    r  = (z * t1)/(t1 - 2.0) - (w + z * w);
    z  = 1.0 - (r - z);
    j  = __HI(z);
    j += (n << 20);
    if ((j >> 20) <= 0)
        z = scale_by(z, n); // subnormal output
    else {
        int z_hi = __HI(z);
        z_hi += (n << 20);
        z = with_high(z, z_hi);
    }
    return s * z;
}

// ---- exp ----

static const double exp_half[] = {0.5, -0.5,};
static const double exp_huge    = 1.0e+300;
static const double exp_twom1000=     0x1.0p-1000;             //  9.33263618503218878990e-302 = 2^-1000
static const double exp_o_threshold=  0x1.62e42fefa39efp9;     //  7.09782712893383973096e+02
static const double exp_u_threshold= -0x1.74910d52d3051p9;     // -7.45133219101941108420e+02;
static const double exp_ln2HI[]   ={  0x1.62e42feep-1,         //  6.93147180369123816490e-01
                                         -0x1.62e42feep-1};        // -6.93147180369123816490e-01
static const double exp_ln2LO[]   ={  0x1.a39ef35793c76p-33,   //  1.90821492927058770002e-10
                                         -0x1.a39ef35793c76p-33};  // -1.90821492927058770002e-10
static const double exp_invln2 =      0x1.71547652b82fep0;     //  1.44269504088896338700e+00
static const double exp_P1   =  0x1.555555555553ep-3;  //  1.66666666666666019037e-01
static const double exp_P2   = -0x1.6c16c16bebd93p-9;  // -2.77777777770155933842e-03
static const double exp_P3   =  0x1.1566aaf25de2cp-14; //  6.61375632143793436117e-05
static const double exp_P4   = -0x1.bbd41c5d26bf1p-20; // -1.65339022054652515390e-06
static const double exp_P5   =  0x1.6376972bea4d0p-25; //  4.13813679705723846039e-08
double fd_exp(double x) {
    double y;
    double hi = 0.0;
    double lo = 0.0;
    double c;
    double t;
    int k = 0;
    int xsb;
     int hx;
    hx  = __HI(x);
    xsb = (hx >> 31) & 1;
    hx &= EXP_SIGNIF_BITS;
    if (hx >= 0x40862E42) {
        if (hx >= 0x7ff00000) {
            if (((hx & 0xfffff) | __LO(x)) != 0)
                return x + x;
            else
                return (xsb == 0) ? x : 0.0;
        }
        if (x > exp_o_threshold)
            return exp_huge * exp_huge;
        if (x < exp_u_threshold) // unsigned compare needed here?
            return exp_twom1000 * exp_twom1000;
    }
    if (hx > 0x3fd62e42) {
        if(hx < 0x3FF0A2B2) {
            hi = x - exp_ln2HI[xsb];
            lo=exp_ln2LO[xsb];
            k = 1 - xsb - xsb;
        } else {
            k  = (int)(exp_invln2 * x + exp_half[xsb]);
            t  = k;
            hi = x - t*exp_ln2HI[0];
            lo = t*exp_ln2LO[0];
        }
        x  = hi - lo;
    } else if (hx < 0x3e300000)  {
        if (exp_huge + x > 1.0)
            return 1.0 + x;
    } else {
        k = 0;
    }
    t  = x * x;
    c  = x - t*(exp_P1 + t*(exp_P2 + t*(exp_P3 + t*(exp_P4 + t*exp_P5))));
    if (k == 0)
        return 1.0 - ((x*c)/(c - 2.0) - x);
    else
        y = 1.0 - ((lo - (x*c)/(2.0 - c)) - hi);
    if(k >= -1021) {
        y = with_high(y, __HI(y) + (k << 20));
        return y;
    } else {
        y = with_high(y, __HI(y) + ((k + 1000) << 20));
        return y * exp_twom1000;
    }
}

// ---- log ----

static const double
    log_ln2_hi = 0x1.62e42feep-1,       // 6.93147180369123816490e-01
    log_ln2_lo = 0x1.a39ef35793c76p-33, // 1.90821492927058770002e-10
    log_Lg1    = 0x1.5555555555593p-1,  // 6.666666666666735130e-01
    log_Lg2    = 0x1.999999997fa04p-2,  // 3.999999999940941908e-01
    log_Lg3    = 0x1.2492494229359p-2,  // 2.857142874366239149e-01
    log_Lg4    = 0x1.c71c51d8e78afp-3,  // 2.222219843214978396e-01
    log_Lg5    = 0x1.7466496cb03dep-3,  // 1.818357216161805012e-01
    log_Lg6    = 0x1.39a09d078c69fp-3,  // 1.531383769920937332e-01
    log_Lg7    = 0x1.2f112df3e5244p-3;  // 1.479819860511658591e-01
double fd_log(double x) {
    double hfsq, f, s, z, R, w, t1, t2, dk;
    int k, hx, i, j;
     int lx;
    hx = __HI(x);           // high word of x
    lx = __LO(x);           // low  word of x
    k=0;
    if (hx < 0x00100000) {                  // x < 2**-1022
        if (((hx & EXP_SIGNIF_BITS) | lx) == 0) { // log(+-0) = -inf
            return -TWO54/0.0;
        }
        if (hx < 0) {                        // log(-#) = NaN
            return (x - x)/0.0;
        }
        k -= 54;
        x *= TWO54;    // subnormal number, scale up x
        hx = __HI(x);  // high word of x
    }
    if (hx >= EXP_BITS) {
        return x + x;
    }
    k += (hx >> 20) - 1023;
    hx &= 0x000fffff;
    i = (hx + 0x95f64) & 0x100000;
    x =with_high(x, hx | (i ^ 0x3ff00000));  // normalize x or x/2
    k += (i >> 20);
    f = x - 1.0;
    if ((0x000fffff & (2 + hx)) < 3) {// |f| < 2**-20
        if (f == 0.0) {
            if (k == 0) {
                return 0.0;
            } else {
                dk = (double)k;
                return dk*log_ln2_hi + dk*log_ln2_lo;
            }
        }
        R = f*f*(0.5 - 0.33333333333333333*f);
        if (k == 0) {
            return f - R;
        } else {
            dk = (double)k;
            return dk*log_ln2_hi - ((R - dk*log_ln2_lo) - f);
        }
    }
    s = f/(2.0 + f);
    dk = (double)k;
    z = s*s;
    i = hx - 0x6147a;
    w = z*z;
    j = 0x6b851 - hx;
    t1= w*(log_Lg2 + w*(log_Lg4 + w*log_Lg6));
    t2= z*(log_Lg1 + w*(log_Lg3 + w*(log_Lg5 + w*log_Lg7)));
    i |= j;
    R = t2 + t1;
    if (i > 0) {
        hfsq = 0.5*f*f;
        if (k == 0) {
            return f-(hfsq - s*(hfsq + R));
        } else {
            return dk*log_ln2_hi - ((hfsq - (s*(hfsq + R) + dk*log_ln2_lo)) - f);
        }
    } else {
        if (k == 0) {
            return f - s*(f - R);
        } else {
            return dk*log_ln2_hi - ((s*(f - R) - dk*log_ln2_lo) - f);
        }
    }
}

// ---- log10 ----
static const double log10_ivln10    = 0x1.bcb7b1526e50ep-2;  // 4.34294481903251816668e-01
static const double log10_log10_2hi = 0x1.34413509f6p-2;     // 3.01029995663611771306e-01;
static const double log10_log10_2lo = 0x1.9fef311f12b36p-42; // 3.69423907715893078616e-13;

double fd_log10(double x) {
    double y, z;
    int i, k;
    int hx = __HI(x); // high word of x
    int lx = __LO(x); // low word of x
    k=0;
    if (hx < 0x00100000) {
        if (((hx & EXP_SIGNIF_BITS) | lx) == 0) {
            return -TWO54/0.0;
        }
        if (hx < 0) {
            return (x - x)/0.0;
        }
        k -= 54;
        x *= TWO54;
        hx = __HI(x);
    }
    if (hx >= EXP_BITS) {
        return x + x;
    }
    k += (hx >> 20) - 1023;
    i  = USHR(k  & SIGN_BIT, 31); // unsigned shift
    hx = (hx & 0x000fffff) | ((0x3ff - i) << 20);
    y  = (double)(k + i);
    x = with_high(x, hx); // replace high word of x with hx
    z  = y * log10_log10_2lo + log10_ivln10 * fd_log(x);
    return  z + y * log10_log10_2hi;
}

// ---- log1p ----
static const double log1p_ln2_hi = 0x1.62e42feep-1;       // 6.93147180369123816490e-01
static const double log1p_ln2_lo = 0x1.a39ef35793c76p-33; // 1.90821492927058770002e-10
static const double log1p_Lp1    = 0x1.5555555555593p-1;  // 6.666666666666735130e-01
static const double log1p_Lp2    = 0x1.999999997fa04p-2;  // 3.999999999940941908e-01
static const double log1p_Lp3    = 0x1.2492494229359p-2;  // 2.857142874366239149e-01
static const double log1p_Lp4    = 0x1.c71c51d8e78afp-3;  // 2.222219843214978396e-01
static const double log1p_Lp5    = 0x1.7466496cb03dep-3;  // 1.818357216161805012e-01
static const double log1p_Lp6    = 0x1.39a09d078c69fp-3;  // 1.531383769920937332e-01
static const double log1p_Lp7    = 0x1.2f112df3e5244p-3;  // 1.479819860511658591e-01
double fd_log1p(double x) {
    double hfsq, f=0, c=0, s, z, R, u;
    int k, hx, hu=0, ax;
    hx = __HI(x);
    ax = hx & EXP_SIGNIF_BITS;
    k = 1;
    if (hx < 0x3FDA827A) {
        if (ax >= 0x3ff00000) {
            if (x == -1.0)
                return -INFINITY;
            else
                return __builtin_nan("");
        }
        if (ax < 0x3e200000) {
            if (TWO54 + x > 0.0
               && ax < 0x3c900000)
                return x;
            else
                return x - x*x*0.5;
        }
        if (hx > 0 || hx <= (int)0xbfd2bec3) {
            k=0;
            f=x;
            hu=1;
        }
    }
    if (hx >= EXP_BITS) {
        return x + x;
    }
    if (k != 0) {
        if (hx < 0x43400000) {
            u  = 1.0 + x;
            hu = __HI(u);
            k  = (hu >> 20) - 1023;
            c  = (k > 0)? 1.0 - (u-x) : x-(u-1.0);
            c /= u;
        } else {
            u  = x;
            hu = __HI(u);
            k  = (hu >> 20) - 1023;
            c  = 0;
        }
        hu &= 0x000fffff;
        if (hu < 0x6a09e) {
            u = with_high(u, hu | 0x3ff00000);
        } else {
            k += 1;
            u = with_high(u, hu | 0x3fe00000);
            hu = (0x00100000 - hu) >> 2;
        }
        f = u - 1.0;
    }
    hfsq = 0.5*f*f;
    if (hu == 0) {
        if (f == 0.0) {
            if (k == 0) {
                return 0.0;
            } else {
                c += k * log1p_ln2_lo;
                return k * log1p_ln2_hi + c;
            }
        }
        R = hfsq * (1.0 - 0.66666666666666666*f);
        if (k == 0) {
            return f - R;
        } else {
            return k * log1p_ln2_hi - ((R-(k * log1p_ln2_lo+c)) - f);
        }
    }
    s = f/(2.0 + f);
    z = s * s;
    R = z * (log1p_Lp1 + z * (log1p_Lp2 + z * (log1p_Lp3 + z * (log1p_Lp4 + z * (log1p_Lp5 + z * (log1p_Lp6 + z*log1p_Lp7))))));
    if (k == 0) {
        return f - (hfsq - s*(hfsq + R));
    } else {
        return k * log1p_ln2_hi - ((hfsq - (s*(hfsq + R) + (k * log1p_ln2_lo+c))) - f);
    }
}

// ---- expm1 ----
static const double expm1_huge        =  1.0e+300;
static const double expm1_tiny        =  1.0e-300;
static const double expm1_o_threshold =  0x1.62e42fefa39efp9;   //  7.09782712893383973096e+02
static const double expm1_ln2_hi      =  0x1.62e42feep-1;       //  6.93147180369123816490e-01
static const double expm1_ln2_lo      =  0x1.a39ef35793c76p-33; //  1.90821492927058770002e-10
static const double expm1_invln2      =  0x1.71547652b82fep0;   //  1.44269504088896338700e+00
// scaled coefficients related to expm1
static const double expm1_Q1          = -0x1.11111111110f4p-5;  // -3.33333333333331316428e-02
static const double expm1_Q2          =  0x1.a01a019fe5585p-10; //  1.58730158725481460165e-03
static const double expm1_Q3          = -0x1.4ce199eaadbb7p-14; // -7.93650757867487942473e-05
static const double expm1_Q4          =  0x1.0cfca86e65239p-18; //  4.00821782732936239552e-06
static const double expm1_Q5          = -0x1.afdb76e09c32dp-23; // -2.01099218183624371326e-07
double fd_expm1(double x) {
    double y, hi, lo, c=0, t, e, hxs, hfx, r1;
    int k, xsb;
     int hx;
    hx  = __HI(x);  // high word of x
    xsb = hx & SIGN_BIT;                 // sign bit of x
    hx &= EXP_SIGNIF_BITS;               // high word of |x|
    // filter out expm1_huge and non-finite argument
    if (hx >= 0x4043687A) {                  // if |x| >= 56*ln2
        if (hx >= 0x40862E42) {              // if |x| >= 709.78...
            if (hx >= 0x7ff00000) {
                if (((hx & 0xfffff) | __LO(x)) != 0) {
                    return x + x;     // NaN
                } else {
                    return (xsb == 0)? x : -1.0; // exp(+-inf)={inf,-1}
                }
            }
            if (x > expm1_o_threshold) {
                return expm1_huge*expm1_huge; // overflow
            }
        }
        if (xsb != 0) { // x < -56*ln2, return -1.0 with inexact
            if (x + expm1_tiny < 0.0) {         // raise inexact
                return expm1_tiny - 1.0;        // return -1
            }
        }
    }
    // argument reduction
    if (hx > 0x3fd62e42) {         // if  |x| > 0.5 ln2
        if (hx < 0x3FF0A2B2) {     // and |x| < 1.5 ln2
            if (xsb == 0) {
                hi = x - expm1_ln2_hi;
                lo = expm1_ln2_lo;
                k =  1;
            } else {
                hi = x + expm1_ln2_hi;
                lo = -expm1_ln2_lo;
                k = -1;
            }
        } else {
            k  = (int)(expm1_invln2*x + ((xsb == 0) ? 0.5 : -0.5));
            t  = k;
            hi = x - t*expm1_ln2_hi;      // t*expm1_ln2_hi is exact here
            lo = t*expm1_ln2_lo;
        }
        x  = hi - lo;
        c  = (hi - x) - lo;
    } else if (hx < 0x3c900000) {  // when |x| < 2**-54, return x
        t = expm1_huge + x; // return x with inexact flags when x != 0
        return x - (t - (expm1_huge + x));
    } else {
        k = 0;
    }
    // x is now in primary range
    hfx = 0.5*x;
    hxs = x*hfx;
    r1 = 1.0 + hxs*(expm1_Q1 + hxs*(expm1_Q2 + hxs*(expm1_Q3 + hxs*(expm1_Q4 + hxs*expm1_Q5))));
    t  = 3.0 - r1*hfx;
    e  = hxs *((r1 - t)/(6.0 - x*t));
    if (k == 0) {
        return x - (x*e - hxs);          // c is 0
    } else {
        e  = (x*(e - c) - c);
        e -= hxs;
        if (k == -1) {
            return 0.5*(x - e) - 0.5;
        }
        if (k == 1) {
            if (x < -0.25) {
                return -2.0*(e - (x + 0.5));
            } else {
                return 1.0 + 2.0*(x - e);
            }
        }
        if (k <= -2 || k > 56) {   // suffice to return exp(x) - 1
            y = 1.0 - (e - x);
            y = with_high(y, __HI(y) + (k << 20));     // add k to y's exponent
            return y - 1.0;
        }
        t = 1.0;
        if (k < 20) {
            t = with_high(t, 0x3ff00000 - (0x200000 >> k));  // t = 1-2^-k
            y = t - ( e - x);
            y = with_high(y, __HI(y) + (k << 20));     // add k to y's exponent
        } else {
            t = with_high(t, ((0x3ff - k) << 20));     // 2^-k
            y = x - (e + t);
            y += 1.0;
            y = with_high(y, __HI(y) + (k << 20));     // add k to y's exponent
        }
    }
    return y;
}

// ---- sinh ----
static const double sinh_shuge = 1.0e307;
double fd_sinh(double x) {
    double t, w, h;
    int ix, jx;
     int lx;
    // High word of |x|
    jx = __HI(x);
    ix = jx & EXP_SIGNIF_BITS;
    // x is INF or NaN
    if (ix >= EXP_BITS) {
        return x + x;
    }
    h = 0.5;
    if (jx < 0) {
        h = -h;
    }
    // |x| in [0,22], return sign(x)*0.5*(E+E/(E+1)))
    if (ix < 0x40360000) {          // |x| < 22
        if (ix < 0x3e300000)        // |x| < 2**-28
            if (sinh_shuge + x > 1.0) {   // sinh(tiny) = tiny with inexact
                return x;
            }
        t = fd_expm1(__builtin_fabs(x));
        if (ix < 0x3ff00000) {
            return h*(2.0 * t - t*t/(t + 1.0));
        }
        return h*(t + t/(t + 1.0));
    }
    // |x| in [22, log(maxdouble)] return 0.5*exp(|x|)
    if (ix < 0x40862E42) {
        return h*fd_exp(__builtin_fabs(x));
    }
    // |x| in [log(maxdouble), overflowthreshold]
    lx = __LO(x);
    if (ix < 0x408633CE ||
        ((ix == 0x408633ce) &&
         ((uint32_t)lx <= (uint32_t)0x8fb9f87d ))) {
        w = fd_exp(0.5 * __builtin_fabs(x));
        t = h * w;
        return t * w;
    }
    // |x| > overflowthreshold, sinh(x) overflow
    return x * sinh_shuge;
}

// ---- cosh ----

static const double cosh_huge = 1.0e300;
double fd_cosh(double x) {
    double t, w;
    int ix;
     int lx;
    // High word of |x|
    ix = __HI(x);
    ix &= EXP_SIGNIF_BITS;
    // x is INF or NaN
    if (ix >= EXP_BITS) {
        return x*x;
    }
    // |x| in [0,0.5*ln2], return 1+expm1(|x|)^2/(2*exp(|x|))
    if (ix < 0x3fd62e43) {
        t = fd_expm1(__builtin_fabs(x));
        w = 1.0 + t;
        if (ix < 0x3c800000) { // cosh(tiny) = 1
            return w;
        }
        return 1.0 + (t * t)/(w + w);
    }
    // |x| in [0.5*ln2, 22], return (exp(|x|) + 1/exp(|x|)/2
    if (ix < 0x40360000) {
        t = fd_exp(__builtin_fabs(x));
        return 0.5*t + 0.5/t;
    }
    // |x| in [22, log(maxdouble)] return 0.5*exp(|x|)
    if (ix < 0x40862E42) {
        return 0.5*fd_exp(__builtin_fabs(x));
    }
    // |x| in [log(maxdouble), overflowthreshold]
    lx = __LO(x);
    if (ix<0x408633CE ||
        ((ix == 0x408633ce) &&
         ((uint32_t)lx <= (uint32_t)0x8fb9f87d))) {
        w = fd_exp(0.5*__builtin_fabs(x));
        t = 0.5*w;
        return t*w;
    }
    // |x| > overflowthreshold, cosh(x) overflow
    return cosh_huge*cosh_huge;
}

// ---- tanh ----

static const double tanh_tiny = 1.0e-300;
double fd_tanh(double x) {
    double t, z;
    int jx, ix;
    // High word of |x|.
    jx = __HI(x);
    ix = jx & EXP_SIGNIF_BITS;
    // x is INF or NaN
    if (ix >= EXP_BITS) {
        if (jx >= 0) {  // tanh(+-inf)=+-1
            return 1.0/x + 1.0;
        } else {        // tanh(NaN) = NaN
            return 1.0/x - 1.0;
        }
    }
    // |x| < 22
    if (ix < 0x40360000) {          // |x| < 22
        if (ix<0x3c800000)          // |x| < 2**-55
            return x*(1.0 + x);      // tanh(small) = small
        if (ix>=0x3ff00000) {       // |x| >= 1
            t = fd_expm1(2.0*__builtin_fabs(x));
            z = 1.0 - 2.0/(t + 2.0);
        } else {
            t = fd_expm1(-2.0*__builtin_fabs(x));
            z= -t/(t + 2.0);
        }
    } else { // |x| > 22, return +-1
        z = 1.0 - tanh_tiny;             // raised inexact flag
    }
    return (jx >= 0)? z: -z;
}

// ---- remainder ----

double fd_remainder(double x, double p) {
    int hx, hp;
     int sx, lx, lp;
    double p_half;
    hx = __HI(x);           // high word of x
    lx = __LO(x);           // low  word of x
    hp = __HI(p);           // high word of p
    lp = __LO(p);           // low  word of p
    sx = hx & SIGN_BIT;
    hp &= EXP_SIGNIF_BITS;
    hx &= EXP_SIGNIF_BITS;
    // purge off exception values
    if ((hp | lp) == 0) {// p = 0
        return (x*p)/(x*p);
    }
    if ((hx >= EXP_BITS) ||                   // not finite
        ((hp >= EXP_BITS) &&                   // p is NaN
         (((hp - EXP_BITS) | lp) != 0)))
        return (x*p)/(x*p);
    if (hp <= 0x7fdfffff) {  // now x < 2p
        x = __ieee754_fmod(x, p + p);
    }
    if (((hx - hp) | (lx - lp)) == 0) {
        return 0.0*x;
    }
    x  = __builtin_fabs(x);
    p  = __builtin_fabs(p);
    if (hp < 0x00200000) {
        if (x + x > p) {
            x -= p;
            if (x + x >= p) {
                x -= p;
            }
        }
    } else {
        p_half = 0.5*p;
        if (x > p_half) {
            x -= p;
            if (x >= p_half) {
                x -= p;
            }
        }
    }
    return with_high(x, __HI(x)^sx);
}
static double __ieee754_fmod(double x, double y) {
    int n, hx, hy, hz, ix, iy, sx;
     int lx, ly, lz;
    hx = __HI(x);           // high word of x
    lx = __LO(x);           // low  word of x
    hy = __HI(y);           // high word of y
    ly = __LO(y);           // low  word of y
    sx = hx & SIGN_BIT;     // sign of x
    hx ^= sx;               // |x|
    hy &= EXP_SIGNIF_BITS;  // |y|
    // purge off exception values
    if ((hy | ly) == 0 || (hx >= EXP_BITS)||       // y = 0, or x not finite
       ((hy | (USHR(ly | -ly, 31))) > EXP_BITS))    // or y is NaN, unsigned shift
        return (x*y)/(x*y);
    if (hx <= hy) {
        if ((hx < hy) || ((uint32_t)lx < (uint32_t)ly)) { // |x| < |y| return x
            return x;
        }
        if (lx == ly) {
            return signedZero(sx);  // |x| = |y| return x*0
        }
    }
    ix = exponent_of(hx, lx);
    iy = exponent_of(hy, ly);
    // set up {hx, lx}, {hy, ly} and align y to x
    if (ix >= -1022)
        hx = 0x00100000 | (0x000fffff & hx);
    else {          // subnormal x, shift x to normal
        n = -1022 - ix;
        if (n <= 31) {
            hx = (hx << n) | (USHR(lx, 32 - n)); // unsigned shift
            lx <<= n;
        } else {
            hx = lx << (n - 32);
            lx = 0;
        }
    }
    if (iy >= -1022)
        hy = 0x00100000 | (0x000fffff & hy);
    else {          // subnormal y, shift y to normal
        n = -1022 - iy;
        if (n <= 31) {
            hy = (hy << n)|(USHR(ly, 32 - n)); // unsigned shift
            ly <<= n;
        } else {
            hy = ly << (n - 32);
            ly = 0;
        }
    }
    // fix point fmod
    n = ix - iy;
    while (n-- != 0) {
        hz = hx - hy;
        lz = lx - ly;
        if ((uint32_t)lx < (uint32_t)ly) {
            hz -= 1;
        }
        if (hz < 0){
            hx = hx + hx +(USHR(lx, 31)); // unsigned shift
            lx = lx + lx;
        } else {
            if ((hz | lz) == 0) {        // return sign(x)*0
                return signedZero(sx);
            }
            hx = hz + hz + (USHR(lz, 31)); // unsigned shift
            lx = lz + lz;
        }
    }
    hz = hx - hy;
    lz = lx - ly;
    if ((uint32_t)lx < (uint32_t)ly) {
        hz -= 1;
    }
    if (hz >= 0) {
        hx = hz;
        lx = lz;
    }
    // convert back to floating value and restore the sign
    if ((hx | lx) == 0) {                  // return sign(x)*0
        return signedZero(sx);
    }
    while (hx < 0x00100000) {      // normalize x
        hx = hx + hx + (USHR(lx, 31)); // unsigned shift
        lx = lx + lx;
        iy -= 1;
    }
    if (iy >= -1022) {        // normalize output
        hx = ((hx - 0x00100000) | ((iy + 1023) << 20));
        x = __HI_LO(hx | sx, lx);
    } else {                // subnormal output
        n = -1022 - iy;
        if (n <= 20) {
            lx = (USHR(lx, n))|(hx << (32 - n)); // unsigned shift
            hx >>= n;
        } else if (n <= 31) {
            lx = (hx << (32 - n))|(USHR(lx, n)); // unsigned shift
            hx = sx;
        } else {
            lx = hx >>(n - 32);
            hx = sx;
        }
        x = __HI_LO(hx | sx, lx);
        x *= 1.0;           // create necessary signal
    }
    return x;               // exact output
}
static double signedZero(int sign) {
    return +0.0 * ( (double)sign);
}
static int exponent_of(int hz, int lz) {
    int iz, i;
    if (hz < 0x00100000) {     // subnormal z
        if (hz == 0) {
            for (iz = -1043, i = lz; i > 0; i <<= 1) {
                iz -= 1;
            }
        } else {
            for (iz = -1022, i = (hz << 11); i > 0; i <<= 1) {
                iz -= 1;
            }
        }
    } else {
        iz = (hz >> 20) - 1023;
    }
    return iz;
}
