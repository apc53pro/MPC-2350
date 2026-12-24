// The board's text functions under other names, beside the PC's.
#include <stddef.h>
#include <string.h>
#define vsnprintf hl_vsnprintf
#define snprintf hl_snprintf
#define vsprintf hl_vsprintf
#define sprintf hl_sprintf
#define sscanf hl_sscanf
#define atof hl_atof
#define strtok hl_strtok
#define strstr hl_strstr
#define strcat hl_strcat
#define strchr hl_strchr
#define strrchr hl_strrchr
#define isspace hl_isspace
#define isalpha hl_isalpha
#define isdigit hl_isdigit
#define isalnum hl_isalnum
#define toupper hl_toupper
#define tolower hl_tolower
#define fopen hl_fopen
#define fclose hl_fclose
#define fprintf hl_fprintf
#define fputs hl_fputs
#define fwrite hl_fwrite
#define puts hl_puts
#define mkdir hl_mkdir
#include "../../src/platform/format.c"
