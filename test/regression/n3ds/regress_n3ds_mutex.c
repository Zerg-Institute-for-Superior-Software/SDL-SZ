/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The mutexes of the 3DS. SDL_sysmutex.c takes the place of the one for the host. */

#include "SDL_internal.h"

#include <3ds.h>

#include "../regression.h"

int fake_thread = 1;

static void try_lock(void)
{
    SDL_Mutex *mutex = SDL_CreateMutex();
    REQUIRE(mutex != NULL);

    printf("free mutex\n");
    CHECK(SDL_TryLockMutex(mutex));
    fake_thread = 2;
    CHECK(!SDL_TryLockMutex(mutex));

    printf("mutex that the thread has locked already\n");
    fake_thread = 1;
    CHECK(SDL_TryLockMutex(mutex));
    SDL_UnlockMutex(mutex);
    fake_thread = 2;
    CHECK(!SDL_TryLockMutex(mutex));

    printf("mutex that is free again\n");
    fake_thread = 1;
    SDL_UnlockMutex(mutex);
    fake_thread = 2;
    CHECK(SDL_TryLockMutex(mutex));
    SDL_UnlockMutex(mutex);

    printf("mutex locked with SDL_LockMutex()\n");
    SDL_LockMutex(mutex);
    fake_thread = 1;
    CHECK(!SDL_TryLockMutex(mutex));
    fake_thread = 2;
    SDL_UnlockMutex(mutex);

    printf("no mutex\n");
    CHECK(SDL_TryLockMutex(NULL));

    SDL_DestroyMutex(mutex);
}

static const RegressionCase cases[] = {
    { "try_lock", try_lock },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
