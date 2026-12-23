/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the RISC OS header that SDL uses */
#ifndef fake_kernel_h_
#define fake_kernel_h_

typedef struct
{
    int errnum;
    char errmess[252];
} _kernel_oserror;

typedef struct
{
    int r[10];
} _kernel_swi_regs;

extern _kernel_oserror *_kernel_swi(int no, _kernel_swi_regs *in, _kernel_swi_regs *out);

#endif /* fake_kernel_h_ */
