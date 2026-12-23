/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The semaphores of the PS2. SDL_syssem.c takes the place of the one for the host. */

#include "SDL_internal.h"

#include "../regression.h"

static void take_semaphore(void)
{
    static const Sint32 timeouts_ms[] = { 0, 1, 1000, -1 };
    SDL_Semaphore *semaphore;
    int i;

    /* So the semaphore of the test isn't the first one */
    SDL_Semaphore *other = SDL_CreateSemaphore(3);
    REQUIRE(other != NULL);

    semaphore = SDL_CreateSemaphore(2);
    REQUIRE(semaphore != NULL);
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 2);

    CHECK(SDL_TryWaitSemaphore(semaphore));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 1);
    CHECK(SDL_TryWaitSemaphore(semaphore));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 0);
    CHECK(!SDL_TryWaitSemaphore(semaphore));
    CHECK(!SDL_WaitSemaphoreTimeout(semaphore, 1));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 0);

    for (i = 0; i < (int)SDL_arraysize(timeouts_ms); ++i) {
        printf("timeout of %d ms\n", (int)timeouts_ms[i]);
        SDL_SignalSemaphore(semaphore);
        CHECK_INT(SDL_GetSemaphoreValue(semaphore), 1);
        CHECK(SDL_WaitSemaphoreTimeout(semaphore, timeouts_ms[i]));
        CHECK_INT(SDL_GetSemaphoreValue(semaphore), 0);
    }

    CHECK_INT(SDL_GetSemaphoreValue(other), 3);
    SDL_DestroySemaphore(semaphore);
    SDL_DestroySemaphore(other);
}

static const RegressionCase cases[] = {
    { "take_semaphore", take_semaphore },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
