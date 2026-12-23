/* The parts of DJGPP's <sys/nearptr.h> that SDL uses */
#ifndef fake_sys_nearptr_h_
#define fake_sys_nearptr_h_

#include <stdint.h>

/* The physical memory of the fake PC, see fakedos.h */
#define FAKE_MEMORY_SIZE (16 * 1024 * 1024)
extern unsigned char fake_memory[FAKE_MEMORY_SIZE];

#define __djgpp_conventional_base ((uintptr_t)fake_memory)

#define __djgpp_nearptr_enable() ((void)0)

#endif /* fake_sys_nearptr_h_ */
