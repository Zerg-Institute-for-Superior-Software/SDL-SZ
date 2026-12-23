/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the QNX kernel functions that SDL uses. */
#ifndef fake_neutrino_h_
#define fake_neutrino_h_

#include <sched.h>
#include <sys/types.h>

/* QNX has these in <errno.h> and <sched.h>, and more in the structure than the host */
#define EOK 0
#define SCHED_NOCHANGE 0
#define sched_param qnx_sched_param
struct sched_param
{
    int sched_priority;
    int sched_curpriority;
};

int SchedGet(pid_t pid, int tid, struct sched_param *param);
int SchedSet(pid_t pid, int tid, int policy, const struct sched_param *param);

#endif /* fake_neutrino_h_ */
