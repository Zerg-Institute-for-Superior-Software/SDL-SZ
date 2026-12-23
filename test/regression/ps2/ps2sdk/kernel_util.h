/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* See kernel.h */
#ifndef fake_ps2_kernel_util_h_
#define fake_ps2_kernel_util_h_

#include "kernel.h"

/* Waits forever without a timeout, which is in microseconds. Returns the ID, or a negative number on failure. */
int WaitSemaEx(int sema_id, int signal, u64 *timeout);

#endif /* fake_ps2_kernel_util_h_ */
