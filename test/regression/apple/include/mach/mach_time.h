/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The clock of the Mach kernel, and the run loop that SDL's HID code for iOS waits with, see fake_bluetooth.m */
#ifndef fake_mach_time_h_
#define fake_mach_time_h_

#include <stdint.h>

typedef struct
{
    uint32_t numer;
    uint32_t denom;
} mach_timebase_info_data_t;

extern int mach_timebase_info(mach_timebase_info_data_t *info);
extern uint64_t mach_approximate_time(void);

typedef enum
{
    kCFRunLoopRunFinished = 1,
    kCFRunLoopRunStopped,
    kCFRunLoopRunTimedOut,
    kCFRunLoopRunHandledSource
} CFRunLoopRunResult;

#define kCFRunLoopDefaultMode NULL
extern CFRunLoopRunResult CFRunLoopRunInMode(const void *mode, double seconds, unsigned char return_after_source_handled);

#endif /* fake_mach_time_h_ */
