/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The semaphores of the Vita and the PSP. SDL_syssem.c takes the place of the one for the host. */

#include "SDL_internal.h"

#ifdef SDL_THREAD_PSP
#include "fakepsp.h"
#else
#include "fakevita.h"
#endif

#include "../regression.h"

#define SEMAPHORE_ID 5
#define NEVER        SDL_MAX_UINT64

/* The kernel. Waiting takes no real time, it only changes the clock. */

static Uint64 now;         /* in microseconds */
static Uint64 signal_time; /* when another thread signals the semaphore */
static Uint64 delete_time; /* when another thread deletes it */
static int count;

SceUID sceKernelCreateSema(const char *name, SceUInt attributes, int initial_count, int max_count, SceKernelSemaOptParam *options)
{
    count = initial_count;
    return SEMAPHORE_ID;
}

int sceKernelDeleteSema(SceUID id)
{
    return 0;
}

int sceKernelSignalSema(SceUID id, int signal)
{
    count += signal;
    return 0;
}

int sceKernelPollSema(SceUID id, int signal)
{
    if (count < signal) {
        return (int)SCE_KERNEL_ERROR_SEMA_ZERO;
    }
    count -= signal;
    return 0;
}

int sceKernelWaitSema(SceUID id, int signal, SceUInt *timeout)
{
    const Uint64 event_time = SDL_min(signal_time, delete_time);
    const Uint64 end = timeout ? (now + *timeout) : NEVER;

    CHECK_INT(id, SEMAPHORE_ID);
    if (count >= signal) {
        count -= signal;
        return 0;
    }
    if (event_time >= end) {
        if (!timeout) {
            printf("deadlock\n");
            exit(1);
        }
        now = end;
        *timeout = 0;
        return (int)SCE_KERNEL_ERROR_WAIT_TIMEOUT;
    }
    now = SDL_max(now, event_time);
    if (timeout) {
        *timeout = (SceUInt)(end - now); /* the time that is left */
    }
    if (delete_time < signal_time) {
        return (int)SCE_KERNEL_ERROR_WAIT_DELETE;
    }
    signal_time = NEVER;
    return 0;
}

#ifdef SDL_THREAD_PSP
int sceKernelReferSemaStatus(SceUID id, SceKernelSemaInfo *info)
#else
int sceKernelGetSemaInfo(SceUID id, SceKernelSemaInfo *info)
#endif
{
    info->currentCount = count;
    return 0;
}

static SDL_Semaphore *create_semaphore(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);

    REQUIRE(semaphore != NULL);
    signal_time = NEVER;
    delete_time = NEVER;
    return semaphore;
}

/* The longest timeouts of the kernel are a bit less than 72 minutes */
static void long_timeouts(void)
{
    static const Sint32 timeouts_ms[] = { 1, 1000, 4294967, 4294968, 90 * 60 * 1000, 24 * 60 * 60 * 1000, SDL_MAX_SINT32 };
    SDL_Semaphore *semaphore = create_semaphore();
    int i;

    for (i = 0; i < (int)SDL_arraysize(timeouts_ms); ++i) {
        const Uint64 timeout_us = (Uint64)timeouts_ms[i] * 1000;

        printf("timeout after %d ms\n", (int)timeouts_ms[i]);
        now = 0;
        CHECK(!SDL_WaitSemaphoreTimeout(semaphore, timeouts_ms[i]));
        CHECK_INT(now, timeout_us);

        printf("signal just before the timeout\n");
        now = 0;
        signal_time = timeout_us - 1;
        CHECK(SDL_WaitSemaphoreTimeout(semaphore, timeouts_ms[i]));
        CHECK_INT(now, timeout_us - 1);
    }

    printf("no timeout\n");
    now = 0;
    signal_time = SDL_UINT64_C(1000000000000);
    CHECK(SDL_WaitSemaphoreTimeout(semaphore, -1));
    CHECK_INT(now, SDL_UINT64_C(1000000000000));

    printf("semaphore deleted after 100 ms\n");
    now = 0;
    delete_time = 100000;
    CHECK(!SDL_WaitSemaphoreTimeout(semaphore, SDL_MAX_SINT32));
    CHECK_INT(now, 100000);

    SDL_DestroySemaphore(semaphore);
}

static const RegressionCase cases[] = {
    { "long_timeouts", long_timeouts },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
