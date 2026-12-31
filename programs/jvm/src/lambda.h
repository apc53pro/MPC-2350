// Lambdas and method references: invokedynamic with java.lang.invoke.LambdaMetafactory.
#ifndef LAMBDA_H
#define LAMBDA_H
#include "thread.h"

// Whether lambda.c makes this site's class. Every other use of invokedynamic is linked by handles.c.
bool lambda_known(Ref cls, uint32_t cp_index);
// The static method that a call site runs from then on; it takes the captured values and returns the object.
// False: something was thrown, or a frame was pushed; then the instruction is repeated.
bool lambda_site(Thread *, Ref cls, uint32_t cp_index, Ref *factory);
#endif
