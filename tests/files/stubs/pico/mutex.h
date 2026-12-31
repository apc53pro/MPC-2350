#pragma once
#define auto_init_recursive_mutex(name) static int name
inline void recursive_mutex_enter_blocking(int *m) { ++*m; }
inline void recursive_mutex_exit(int *m) { --*m; }
