#ifndef MPC3D_NARM_HOST_H
#define MPC3D_NARM_HOST_H

// Forced-include prelude (cl /FI) for compiling Tiny-C as C on Windows.
// The PC build targets 32-bit x86 so pointers, int and long are 32 bits and
// structure layouts match the RP2350; /J makes plain char unsigned as on NARM.

typedef unsigned int uint;

#define MPC3D_HOST 1

#endif
