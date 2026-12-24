#ifndef __NCC_STDARG_H
#define __NCC_STDARG_H
/* Arguments are 32-bit words in order (64-bit values take two); a function
 * with '...' keeps all of them in memory, so va_list walks them. */
typedef char *va_list;
#define __va_words(x) ((sizeof(x) + 3u) & ~3u)
#define va_start(ap, last) ((void)((ap) = (char *)&(last) + __va_words(last)))
#define va_arg(ap, type) (*(type *)(((ap) += __va_words(type)) - __va_words(type)))
#define va_end(ap) ((void)0)
#define va_copy(dest, src) ((void)((dest) = (src)))
#endif
