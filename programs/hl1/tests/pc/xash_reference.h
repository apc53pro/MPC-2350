#include "../../src/core/trace.h"
void ref_init(const HlMap *map);
void ref_trace(const float start[3], const float end[3], int size, Trace *out);
int  ref_stuck(const float p[3], int size);
