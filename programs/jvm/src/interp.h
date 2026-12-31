#ifndef INTERP_H
#define INTERP_H
#include "native.h"
extern uint64_t op_counts[256];                     // by original opcode, with -Xcount
bool cp_class(Thread *, Ref cls, uint32_t cp, Ref *out);        // as class_ready: false means run the thread, then repeat
// new int[a][b]...: false when something was thrown
bool multi_array(Thread *, Ref cls, const uint32_t *sizes, uint32_t dims, Ref *result);
// What a call of the interface's method m runs on an object of cls. 0: something was thrown
Ref  interface_target(Thread *, Ref cls, Ref m);
Ref  interface_cached(Ref cls, Ref m);
double exact_fmod(double, double);
float  exact_fmodf(float, float);
#endif
