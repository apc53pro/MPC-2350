// Include before any Valve header. System headers come first, because
// _WIN32 is then hidden: Valve's headers would use 32-bit Visual C assembly.
#ifndef HL_VALVE_H
#define HL_VALVE_H
#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/stat.h>
#undef _WIN32
#undef stricmp
#undef strnicmp
#define stricmp strcasecmp
#define strnicmp strncasecmp
struct hull_s;      // named in Valve's callback list before it is declared
struct edict_s;
#endif
