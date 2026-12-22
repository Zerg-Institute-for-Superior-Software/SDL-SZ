/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef run_with_timeout_h_
#define run_with_timeout_h_

#include "regression.h"

/* Runs a function in another thread, and ends the test if it doesn't return */
static void RunWithTimeout(SDL_ThreadFunction function, void *userdata)
{
    SDL_Thread *thread = SDL_CreateThread(function, "regress_joystick", userdata);
    const Uint64 timeout = SDL_GetTicks() + 5000;

    REQUIRE(thread != NULL);
    while (SDL_GetThreadState(thread) != SDL_THREAD_COMPLETE) {
        REQUIRE(SDL_GetTicks() < timeout);
        SDL_Delay(1);
    }
    SDL_WaitThread(thread, NULL);
}

#endif /* run_with_timeout_h_ */
