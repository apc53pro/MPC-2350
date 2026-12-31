// Method handles: what java.lang.invoke asks of the VM, calls through handles, and every use of invokedynamic that lambda.c does not know.
#ifndef HANDLES_H
#define HANDLES_H
#include "native.h"

// How the constant pool entry of a call is to be run.
enum { HC_NONE, HC_INVOKE,      // MethodHandle.invoke and invokeExact: a call site
       HC_BASIC,                // MethodHandle.invokeBasic: the handle's own code
       HC_DIRECT, HC_SELECT };  // MethodHandle.linkTo...: the method named by the last argument, or what the first argument's class has for it
uint32_t handle_call(Ref cls, uint32_t cp);

// A site is a method and an object that it takes as its last argument (or 0); for a constant only the object.
enum { SITE_CONSTANT, SITE_INVOKE, SITE_DYNAMIC };
// False: something was thrown, or a frame was pushed; then the instruction is repeated.
bool handle_site(Thread *, Ref cls, uint32_t cp, uint32_t what, uint32_t *site);
Ref  site_method(uint32_t site);
Ref  site_object(uint32_t site);
Ref  handle_entry(Ref handle);                  // the method that invokeBasic runs
Ref  member_target(Ref member);                 // a java.lang.invoke.MemberName's method or field
enum { MEMBER_EXTRA = 8 };                      // bytes that the VM adds to each MemberName, for it and a spare
void handles_each_root(Ref (*visit)(Ref));
void handles_start(void);
#endif
