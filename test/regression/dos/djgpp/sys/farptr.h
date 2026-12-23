/* The parts of DJGPP's <sys/farptr.h> that SDL uses. SDL only passes the selector for conventional memory. */
#ifndef fake_sys_farptr_h_
#define fake_sys_farptr_h_

unsigned char _farpeekb(unsigned short selector, unsigned long offset);
unsigned short _farpeekw(unsigned short selector, unsigned long offset);
unsigned long _farpeekl(unsigned short selector, unsigned long offset);

#endif /* fake_sys_farptr_h_ */
