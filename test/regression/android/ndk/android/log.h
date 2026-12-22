/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the NDK's log API that SDL uses. The messages go to the output of the test. */
#ifndef fake_android_log_h_
#define fake_android_log_h_

#include <stdio.h>

enum
{
    ANDROID_LOG_VERBOSE = 2,
    ANDROID_LOG_DEBUG,
    ANDROID_LOG_INFO,
    ANDROID_LOG_WARN,
    ANDROID_LOG_ERROR
};

#define __android_log_print(priority, tag, ...) ((void)(priority), printf("%s: ", tag), printf(__VA_ARGS__), printf("\n"))

#endif /* fake_android_log_h_ */
