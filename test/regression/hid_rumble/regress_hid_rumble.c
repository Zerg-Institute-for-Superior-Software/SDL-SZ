/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests of the thread that sends the rumble packets of the HIDAPI drivers */
#include "SDL_internal.h"

static SDL_Mutex *CreateRumbleLock(void);

#pragma push_macro("SDL_CreateMutex")
#undef SDL_CreateMutex
#define SDL_CreateMutex CreateRumbleLock
#include "joystick/hidapi/SDL_hidapi_rumble.c"
#pragma pop_macro("SDL_CreateMutex")

#include "regression.h"

static SDL_Thread *second_thread;
static SDL_Semaphore *second_started;
static bool second_was_ready;

static int SDLCALL UseRumbleOnSecondThread(void *userdata)
{
    SDL_SignalSemaphore(second_started);
    if (SDL_HIDAPI_LockRumble()) {
        second_was_ready = (SDL_HIDAPI_rumble_lock && rumble_context.request_sem && rumble_context.thread);
        SDL_HIDAPI_UnlockRumble();
    }
    return 0;
}

/* While the first thread prepares the rumble thread, a second one wants to use it */
static SDL_Mutex *CreateRumbleLock(void)
{
    second_was_ready = false;
    second_thread = SDL_CreateThread(UseRumbleOnSecondThread, "Second", NULL);
    REQUIRE(second_thread != NULL);
    SDL_WaitSemaphore(second_started);
    SDL_Delay(50);
    return SDL_CreateMutex();
}

static void first_use_on_two_threads(void)
{
    int i;

    second_started = SDL_CreateSemaphore(0);
    REQUIRE(second_started != NULL);

    /* It starts again after quitting */
    for (i = 0; i < 2; ++i) {
        REQUIRE(SDL_HIDAPI_LockRumble());
        SDL_HIDAPI_UnlockRumble();
        SDL_WaitThread(second_thread, NULL);
        CHECK(second_was_ready);

        SDL_HIDAPI_QuitRumble();
        CHECK(!SDL_HIDAPI_rumble_lock && !rumble_context.request_sem && !rumble_context.thread);
    }

    /* This does nothing if it isn't running */
    SDL_HIDAPI_QuitRumble();

    SDL_DestroySemaphore(second_started);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "first_use_on_two_threads", first_use_on_two_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
