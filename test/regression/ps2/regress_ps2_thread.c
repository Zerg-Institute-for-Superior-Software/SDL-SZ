/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The threads of the PS2. Everything else, like semaphores and TLS, comes from the host. */

#include "SDL_internal.h"

#undef SDL_THREAD_PTHREAD
#define SDL_THREAD_PS2 1

#include "../../../src/thread/SDL_thread.c"
#include "../../../src/thread/ps2/SDL_systhread.c"

#include "../regression.h"

static SDL_TLSID tls;
static int destructor_calls;

static void SDLCALL count_destructor(void *value)
{
    CHECK(value != NULL && SDL_strcmp((const char *)value, "value") == 0);
    ++destructor_calls;
}

static int SDLCALL wait_and_finish(void *data)
{
    SDL_WaitSemaphore((SDL_Semaphore *)data);
    CHECK(SDL_GetCurrentThreadName() != NULL && SDL_strcmp(SDL_GetCurrentThreadName(), "worker") == 0);
    CHECK(SDL_SetTLS(&tls, "value", count_destructor));
    SDL_SetError("an error of the thread");
    return 42;
}

static void joined_threads(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);
    SDL_Thread *thread;
    int i, status;

    for (i = 0; i < 3; ++i) {
        /* The thread ends before or while the main thread waits for it */
        thread = SDL_CreateThread(wait_and_finish, "worker", semaphore);
        REQUIRE(thread != NULL);
        CHECK_INT(SDL_GetThreadState(thread), SDL_THREAD_ALIVE);
        CHECK_INT(FakePS2_CountThreads(), 1);
        CHECK(SDL_GetThreadID(thread) != SDL_GetCurrentThreadID());
        SDL_SignalSemaphore(semaphore);
        if (i > 0) {
            FakePS2_WaitUntilDormant((int)SDL_GetThreadID(thread));
            CHECK_INT(SDL_GetThreadState(thread), SDL_THREAD_COMPLETE);
        }
        status = 0;
        SDL_WaitThread(thread, &status);
        CHECK_INT(status, 42);
        CHECK_INT(destructor_calls, i + 1);
        CHECK_INT(FakePS2_CountThreads(), 0);
        CHECK_INT(FakePS2_CountSemaphores(), 0);
    }

    /* Detached when it has already ended */
    thread = SDL_CreateThread(wait_and_finish, "worker", semaphore);
    REQUIRE(thread != NULL);
    SDL_SignalSemaphore(semaphore);
    FakePS2_WaitUntilDormant((int)SDL_GetThreadID(thread));
    SDL_DetachThread(thread);
    CHECK_INT(destructor_calls, i + 1);
    CHECK_INT(FakePS2_CountThreads(), 0);
    CHECK_INT(FakePS2_CountSemaphores(), 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "joined_threads", joined_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
