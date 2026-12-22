/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The cooperative threads of the DOS port. SDL_WaitSemaphore() switches to other threads. */

#include "SDL_internal.h"

#undef SDL_THREAD_PTHREAD
#undef SDL_THREAD_PTHREAD_RECURSIVE_MUTEX
#define SDL_THREAD_DOS 1

#include "fakedos.h"

#include "../../../src/core/dos/SDL_dos_scheduler.c"
#include "../../../src/thread/SDL_thread.c"
#include "../../../src/thread/dos/SDL_sysmutex.c"
#include "../../../src/thread/dos/SDL_syssem.c"
#include "../../../src/thread/dos/SDL_systhread.c"
#include "../../../src/thread/dos/SDL_systls.c"

#include "../regression.h"

unsigned char inportb(unsigned short port)
{
    return 0xFF;
}

void outportb(unsigned short port, unsigned char data)
{
}

static SDL_TLSID tls_first;
static SDL_TLSID tls_second;
static int destructor_calls;

static void SDLCALL count_destructor(void *value)
{
    ++destructor_calls;
}

static int SDLCALL set_own_tls(void *data)
{
    CHECK(SDL_GetTLS(&tls_first) == NULL);
    SDL_SetTLS(&tls_first, "thread", count_destructor);
    SDL_SetTLS(&tls_second, "second", NULL);
    SDL_WaitSemaphore((SDL_Semaphore *)data);
    CHECK(SDL_GetTLS(&tls_first) != NULL && SDL_strcmp((const char *)SDL_GetTLS(&tls_first), "thread") == 0);
    CHECK(SDL_GetCurrentThreadName() != NULL && SDL_strcmp(SDL_GetCurrentThreadName(), "worker") == 0);
    return 0;
}

static void tls_keeps_values(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);
    SDL_Thread *thread;

    /* A second value on the same thread */
    CHECK(SDL_SetTLS(&tls_first, "main", NULL));
    SDL_SetError("an error");
    CHECK(SDL_SetTLS(&tls_second, "second", NULL));
    CHECK(SDL_GetTLS(&tls_first) != NULL && SDL_strcmp((const char *)SDL_GetTLS(&tls_first), "main") == 0);
    CHECK(SDL_strcmp(SDL_GetError(), "an error") == 0);

    /* Values on another thread */
    thread = SDL_CreateThread(set_own_tls, "worker", semaphore);
    REQUIRE(thread != NULL);
    DOS_Yield();
    CHECK(SDL_SetTLS(&tls_second, "changed", NULL));
    SDL_SignalSemaphore(semaphore);
    SDL_WaitThread(thread, NULL);
    CHECK_INT(destructor_calls, 1);
    CHECK(SDL_GetTLS(&tls_first) != NULL && SDL_strcmp((const char *)SDL_GetTLS(&tls_first), "main") == 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static SDL_TLSID tls_number;

static int SDLCALL use_tls(void *data)
{
    SDL_Semaphore *semaphore = (SDL_Semaphore *)data;
    const SDL_ThreadID id = SDL_GetCurrentThreadID();
    char error[32];

    CHECK(SDL_GetTLS(&tls_number) == NULL);
    CHECK(SDL_SetTLS(&tls_number, (void *)(uintptr_t)id, NULL));
    SDL_snprintf(error, sizeof(error), "error %d", (int)id);
    SDL_SetError("%s", error);
    SDL_WaitSemaphore(semaphore);
    CHECK_INT((uintptr_t)SDL_GetTLS(&tls_number), id);
    CHECK(SDL_strcmp(SDL_GetError(), error) == 0);
    return 0;
}

static void tls_in_all_threads(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);
    SDL_Thread *threads_created[DOS_MAX_THREADS - 1];
    int i;

    CHECK(SDL_SetTLS(&tls_number, (void *)(uintptr_t)1000, NULL));
    for (i = 0; i < SDL_arraysize(threads_created); ++i) {
        threads_created[i] = SDL_CreateThread(use_tls, "worker", semaphore);
        REQUIRE(threads_created[i] != NULL);
    }
    DOS_Yield();
    CHECK_INT((uintptr_t)SDL_GetTLS(&tls_number), 1000);

    for (i = 0; i < SDL_arraysize(threads_created); ++i) {
        SDL_SignalSemaphore(semaphore);
    }
    for (i = 0; i < SDL_arraysize(threads_created); ++i) {
        SDL_WaitThread(threads_created[i], NULL);
    }
    CHECK_INT((uintptr_t)SDL_GetTLS(&tls_number), 1000);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static int SDLCALL store_thread_id(void *data)
{
    *(SDL_ThreadID *)data = SDL_GetCurrentThreadID();
    return 0;
}

static void thread_id(void)
{
    SDL_ThreadID ids[2] = { 0, 0 };
    SDL_Thread *first = SDL_CreateThread(store_thread_id, "first", &ids[0]);
    SDL_Thread *second = SDL_CreateThread(store_thread_id, "second", &ids[1]);

    REQUIRE(first != NULL && second != NULL);
    DOS_Yield();
    CHECK(ids[0] != 0 && ids[1] != 0);
    CHECK_INT(SDL_GetThreadID(first), ids[0]);
    CHECK_INT(SDL_GetThreadID(second), ids[1]);
    CHECK(ids[0] != ids[1]);
    CHECK(SDL_GetThreadID(first) != SDL_GetCurrentThreadID());
    CHECK(SDL_GetThreadID(second) != SDL_GetCurrentThreadID());
    CHECK_INT(SDL_GetThreadID(NULL), SDL_GetCurrentThreadID());

    SDL_WaitThread(first, NULL);
    SDL_WaitThread(second, NULL);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "tls_keeps_values", tls_keeps_values },
    { "tls_in_all_threads", tls_in_all_threads },
    { "thread_id", thread_id },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
