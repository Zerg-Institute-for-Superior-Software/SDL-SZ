/* The parts of DJGPP's <sys/movedata.h> that SDL uses */
#ifndef fake_sys_movedata_h_
#define fake_sys_movedata_h_

#include <stddef.h>

void dosmemput(const void *buffer, size_t length, unsigned long offset);

#endif /* fake_sys_movedata_h_ */
