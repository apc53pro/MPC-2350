// What native_io.c gives to native_nio.c.
#ifndef FILE_NATIVES_H
#define FILE_NATIVES_H
#include "native.h"
enum { FILE_DATE = 946684800 };                     // the firmware tells no dates: every file is of 2000-01-01
bool collect_and_wait(NativeCall *);                    // something is used up that forgotten objects give back: if true, return NAT_WAIT to be called again
NativeResult wait_for_typing(NativeCall *);          // plat_in gave -1
NativeResult throw_io(NativeCall *, int error);     // an IOException for minus the error
int32_t file_to_vm(int fd, int64_t at, Ref to, uint32_t bytes);        // at: -1 for the file's own position; bytes read, or minus the error
int32_t file_from_vm(int fd, int64_t at, Ref from, uint32_t bytes);    // all of them, or minus the error
int     folder_names(const char *path, Ref *names, uint32_t *count);   // for native_free; the names follow the first word, each with a zero, then one more zero. *names 0: no memory
#endif
