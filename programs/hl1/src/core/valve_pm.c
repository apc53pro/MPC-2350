// Valve's movement code, compiled as published. Its hull type and the one in
// its callback list are declared separately, which newer compilers reject.
// The build passes the vendor folders as system folders, so <> finds this file.
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"
#include "valve.h"
#include <pm_shared.c>
