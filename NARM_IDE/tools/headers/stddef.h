#ifndef __NCC_STDDEF_H
#define __NCC_STDDEF_H
typedef unsigned int size_t;
typedef int ptrdiff_t;
typedef unsigned int wchar_t;
#ifndef NULL
#define NULL ((void *)0)
#endif
#define offsetof(type, member) __builtin_offsetof(type, member)
#endif
