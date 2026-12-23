/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The semaphores and condition variables for Windows. Hooks show what happens if another thread
   does something at the worst moment, and how long the functions wait, without real waiting. */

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

/* A clock that only moves if somebody looks at it or waits */
static Uint64 fake_time = SDL_NS_PER_SECOND;

static Uint64 HookedGetTicksNS(void)
{
    fake_time += 100;
    return fake_time;
}

#undef SDL_GetTicksNS
#define SDL_GetTicksNS HookedGetTicksNS

/* What the last call of a function that waits got as the timeout, and how many there were */
static DWORD last_timeout;
static int num_waits;

static void FakeWait(DWORD timeout)
{
    last_timeout = timeout;
    ++num_waits;

    /* The waits of Windows depend on the timer interrupt, so they can end a bit early */
    fake_time += SDL_MS_TO_NS((Uint64)timeout) - ((timeout > 0) ? SDL_US_TO_NS(300) : 0);
}

static DWORD WINAPI HookedWaitForSingleObjectEx(HANDLE handle, DWORD timeout, BOOL alertable)
{
    FakeWait(timeout);
    return WAIT_TIMEOUT;
}

#define WaitForSingleObjectEx HookedWaitForSingleObjectEx

#include "../../../src/thread/windows/SDL_syssem.c"
#include "../../../src/thread/windows/SDL_syscond_cv.c"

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

static BOOL WINAPI FakeWaitOnAddress(volatile VOID *address, PVOID compare, SIZE_T size, DWORD timeout)
{
    FakeWait(timeout);
    SetLastError(ERROR_TIMEOUT);
    return FALSE;
}

static const Sint64 timeouts[] = {
    1,
    SDL_US_TO_NS(10),
    SDL_NS_PER_MS,
    SDL_US_TO_NS(1500),
    SDL_MS_TO_NS(20),
    SDL_MS_TO_NS(20) + 1,
    SDL_SECONDS_TO_NS((Sint64)60 * 86400) /* more milliseconds than a DWORD can store */
};

/* The function must not return before the time is over, or wait much longer than that */
static void semaphore_timeout(void)
{
    int i;

    semaphore = CreateSemaphore_atom(0);
    pWaitOnAddress = FakeWaitOnAddress;

    for (i = 0; i < SDL_arraysize(timeouts); ++i) {
        const Uint64 timeout = (Uint64)timeouts[i];
        const Uint64 start = fake_time;
        Uint64 waited;

        num_waits = 0;
        CHECK(!SDL_WaitSemaphoreTimeoutNS(semaphore, timeouts[i]));
        waited = fake_time - start;
        if (waited < timeout || waited > timeout + SDL_US_TO_NS(1200) || num_waits > 3) {
            printf("timeout %llu ns: waited %llu ns in %d steps\n", (unsigned long long)timeout, (unsigned long long)waited, num_waits);
            CHECK(!"wrong time");
        }
    }

    num_waits = 0;
    CHECK(!SDL_WaitSemaphoreTimeoutNS(semaphore, 0));
    CHECK_INT(num_waits, 0);

    SDL_DestroySemaphore(semaphore);
}

/* The timeouts of the functions that wait only once are never shorter than what was asked for, except if that's
   not possible. */
static DWORD GetExpectedTimeout(Sint64 timeoutNS)
{
    const Sint64 ms = (timeoutNS + SDL_NS_PER_MS - 1) / SDL_NS_PER_MS;

    return (ms < (Sint64)INFINITE) ? (DWORD)ms : (INFINITE - 1);
}

static void kernel_semaphore_timeout(void)
{
    int i;

    SDL_SetHint(SDL_HINT_WINDOWS_FORCE_SEMAPHORE_KERNEL, "1");
    semaphore = SDL_CreateSemaphore(0);
    REQUIRE(semaphore != NULL);
    REQUIRE(SDL_sem_impl_active.Create == SDL_CreateSemaphore_kern);

    for (i = 0; i < SDL_arraysize(timeouts); ++i) {
        CHECK(!SDL_WaitSemaphoreTimeoutNS(semaphore, timeouts[i]));
        CHECK_INT(last_timeout, GetExpectedTimeout(timeouts[i]));
    }

    CHECK(!SDL_WaitSemaphoreTimeoutNS(semaphore, 0));
    CHECK_INT(last_timeout, 0);
    CHECK(!SDL_WaitSemaphoreTimeoutNS(semaphore, -1));
    CHECK_INT(last_timeout, INFINITE);

    SDL_DestroySemaphore(semaphore);
}

static BOOL WINAPI FakeSleepConditionVariableSRW(PCONDITION_VARIABLE cond, PSRWLOCK lock, DWORD timeout, ULONG flags)
{
    FakeWait(timeout);
    SetLastError(ERROR_TIMEOUT);
    return FALSE;
}

static void condition_timeout(void)
{
    SDL_Mutex *mutex = SDL_CreateMutex();
    SDL_Condition *condition = SDL_CreateCondition();
    int i;

    REQUIRE(mutex != NULL && condition != NULL);
    if (SDL_cond_impl_active.Create != SDL_CreateCondition_cv || SDL_mutex_impl_active.Type != SDL_MUTEX_SRW) {
        SKIP("SRW locks or condition variables are not available");
    }
    pSleepConditionVariableSRW = FakeSleepConditionVariableSRW;

    SDL_LockMutex(mutex);
    for (i = 0; i < SDL_arraysize(timeouts); ++i) {
        CHECK(!SDL_WaitConditionTimeoutNS(condition, mutex, timeouts[i]));
        CHECK_INT(last_timeout, GetExpectedTimeout(timeouts[i]));
    }

    CHECK(!SDL_WaitConditionTimeoutNS(condition, mutex, 0));
    CHECK_INT(last_timeout, 0);
    CHECK(!SDL_WaitConditionTimeoutNS(condition, mutex, -1));
    CHECK_INT(last_timeout, INFINITE);
    SDL_UnlockMutex(mutex);

    SDL_DestroyCondition(condition);
    SDL_DestroyMutex(mutex);
}

/* This process has no semaphore yet, so nothing has selected one of the implementations */
static void null_before_first_semaphore(void)
{
    REQUIRE(SDL_sem_impl_active.Create == NULL);

    SDL_DestroySemaphore(NULL);
    SDL_SignalSemaphore(NULL);
    SDL_WaitSemaphore(NULL);
    CHECK(SDL_TryWaitSemaphore(NULL));
    CHECK(SDL_WaitSemaphoreTimeout(NULL, 10));
    CHECK_INT(SDL_GetSemaphoreValue(NULL), 0);

    /* It's the same afterwards */
    SDL_DestroySemaphore(SDL_CreateSemaphore(0));
    SDL_DestroySemaphore(NULL);
    SDL_SignalSemaphore(NULL);
    CHECK(SDL_TryWaitSemaphore(NULL));
    CHECK_INT(SDL_GetSemaphoreValue(NULL), 0);
}

static const RegressionCase cases[] = {
    { "try_wait_during_change", try_wait_during_change },
    { "semaphore_timeout", semaphore_timeout },
    { "kernel_semaphore_timeout", kernel_semaphore_timeout },
    { "condition_timeout", condition_timeout },
    { "null_before_first_semaphore", null_before_first_semaphore },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
