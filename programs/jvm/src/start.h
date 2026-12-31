#ifndef START_H
#define START_H
#include "native.h"
void start_property(const char *key_value);         // -Dkey=value; the text must stay where it is
void vm_start(const char *main_class, uint32_t count, const char *const *args);     // makes the first thread; interp_run then runs it
extern uint64_t vm_started;                 // plat_nanos when the VM began
// The program's clocks. With -Xclock they are slower than the real one while the program works, so that it is not surprised by how long everything takes.
uint64_t vm_nanos(void);
int64_t vm_millis(void);
uint64_t vm_deadline(uint64_t nanos);       // what vm_nanos says when so much has passed
void vm_wait(uint64_t moment);              // until vm_nanos says that. Nobody works meanwhile, so it takes as long as the program expects
void vm_picture(void);                      // a picture was shown
_Noreturn void vm_exit(int status);                 // prints the counts, if wanted

// The parts of the native library
void native_lang_start(void);
void native_reflect_start(void);
void native_unsafe_start(void);
void native_io_start(void);
void native_nio_start(void);
void native_net_start(void);
void native_zip_start(void);
void native_awt_start(void);
void native_gl_start(void);
void native_al_start(void);
void native_thread_start(void);

// native_thread.c
void threads_start(void);                           // after link_start
void thread_attach(Thread *, Ref java);             // this java.lang.Thread runs on it
void thread_detach(Thread *);                       // it has ended
void thread_count(void);                            // one more running thread that is no daemon
bool threads_wait_for_others(Thread *);             // until those have ended. False: there are none
void uncaught_failure(Thread *, Ref exception);     // the handler of uncaught exceptions threw this one
#endif
