/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* How threads get their name on Windows. A hook lets another thread start at the worst moment. */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

static SDL_AtomicInt num_named_threads;

static HRESULT WINAPI FakeSetThreadDescription(HANDLE thread, PCWSTR description)
{
    SDL_AddAtomicInt(&num_named_threads, 1);
    return S_OK;
}

/* What happens when SDL asks for the first function */
static void (*lookup_hook)(void);

static FARPROC WINAPI HookedGetProcAddress(HMODULE module, LPCSTR name)
{
    void (*hook)(void) = lookup_hook;

    if (hook) {
        lookup_hook = NULL;
        hook();
    }
    if (SDL_strcmp(name, "SetThreadDescription") == 0) {
        return (FARPROC)FakeSetThreadDescription;
    }
    return GetProcAddress(module, name);
}

#undef GetProcAddress
#define GetProcAddress HookedGetProcAddress

#include "../../../src/thread/windows/SDL_systhread.c"

#include "../regression.h"

static SDL_AtomicInt num_finished_threads;

static int SDLCALL Finish(void *userdata)
{
    SDL_AddAtomicInt(&num_finished_threads, 1);
    return 0;
}

static SDL_Thread *second_thread;

static void StartSecondThread(void)
{
    int i;

    second_thread = SDL_CreateThread(Finish, "second", NULL);
    REQUIRE(second_thread != NULL);

    /* The thread may also wait for the one that calls this */
    for (i = 0; i < 100 && SDL_GetAtomicInt(&num_finished_threads) == 0; ++i) {
        SDL_Delay(10);
    }
}

/* The second thread gets its name while the first one looks up the function for that */
static void two_new_threads(void)
{
    SDL_Thread *first_thread;

    lookup_hook = StartSecondThread;
    first_thread = SDL_CreateThread(Finish, "first", NULL);
    REQUIRE(first_thread != NULL);
    SDL_WaitThread(first_thread, NULL);
    REQUIRE(second_thread != NULL);
    SDL_WaitThread(second_thread, NULL);

    CHECK_INT(SDL_GetAtomicInt(&num_finished_threads), 2);
    CHECK_INT(SDL_GetAtomicInt(&num_named_threads), 2);
}

static const RegressionCase cases[] = {
    { "two_new_threads", two_new_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
