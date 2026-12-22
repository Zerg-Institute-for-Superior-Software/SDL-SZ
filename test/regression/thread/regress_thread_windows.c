/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The semaphores for Windows. A hook shows what happens if another thread does something at the
   worst moment. */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

/* What another thread does right before a semaphore's value is changed */
static void (*before_exchange_hook)(void);

static LONG HookedInterlockedCompareExchange(volatile LONG *destination, LONG exchange, LONG comparand)
{
    void (*hook)(void) = before_exchange_hook;

    if (hook) {
        before_exchange_hook = NULL;
        hook();
    }
    return InterlockedCompareExchange(destination, exchange, comparand);
}

#undef InterlockedCompareExchange
#define InterlockedCompareExchange HookedInterlockedCompareExchange

#include "../../../src/thread/windows/SDL_syssem.c"

#include "../regression.h"

static SDL_Semaphore *semaphore;

static SDL_Semaphore *CreateSemaphore_atom(Uint32 value)
{
    SDL_Semaphore *sem = SDL_CreateSemaphore(value);

    REQUIRE(sem != NULL);
    if (SDL_sem_impl_active.Create != SDL_CreateSemaphore_atom) {
        SKIP("WaitOnAddress() is not available");
    }
    return sem;
}

static void TakeOne(void)
{
    CHECK(SDL_TryWaitSemaphore(semaphore));
}

static void TakeAll(void)
{
    while (SDL_GetSemaphoreValue(semaphore) > 0) {
        TakeOne();
    }
}

static void AddOne(void)
{
    SDL_SignalSemaphore(semaphore);
}

/* Another thread changes the value of the semaphore during the call */
static void try_wait_during_change(void)
{
    semaphore = CreateSemaphore_atom(2);

    before_exchange_hook = TakeOne;
    CHECK(SDL_TryWaitSemaphore(semaphore));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 0);
    CHECK(!SDL_TryWaitSemaphore(semaphore));

    SDL_SignalSemaphore(semaphore);
    before_exchange_hook = AddOne;
    CHECK(SDL_TryWaitSemaphore(semaphore));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 1);

    /* The other thread was faster */
    before_exchange_hook = TakeAll;
    CHECK(!SDL_TryWaitSemaphore(semaphore));
    CHECK_INT(SDL_GetSemaphoreValue(semaphore), 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "try_wait_during_change", try_wait_during_change },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
