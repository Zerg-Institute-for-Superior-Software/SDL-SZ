/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Thread-local storage if the system or the application has no memory for it */

#include "SDL_internal.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

static bool fail_key_create = false;
static bool fail_setspecific = false;
static int setspecific_calls = 0;

static int fake_pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    return fail_key_create ? EAGAIN : pthread_key_create(key, destructor);
}

static int fake_pthread_setspecific(pthread_key_t key, const void *value)
{
    if (fail_setspecific) {
        /* This is called again without end if every failure sets an error */
        if (++setspecific_calls == 100) {
            printf("pthread_setspecific() was called %d times\n", setspecific_calls);
            exit(1);
        }
        return ENOMEM;
    }
    return pthread_setspecific(key, value);
}

#define pthread_key_create  fake_pthread_key_create
#define pthread_setspecific fake_pthread_setspecific

#include "../../../src/thread/SDL_thread.c"
#include "../../../src/thread/pthread/SDL_systls.c"

#include "../regression.h"

/* An allocator that has no memory left. It stops refusing at some point, so that endless
   attempts to report the error end without a stack overflow. */

#define MAX_REFUSED 100

static SDL_ThreadID allowed_thread;  /* the only one that gets memory, or 0 */
static SDL_AtomicInt num_refused;

static bool refuse(void)
{
    return (!allowed_thread || allowed_thread != SDL_GetCurrentThreadID()) &&
           SDL_AddAtomicInt(&num_refused, 1) < MAX_REFUSED;
}

static void *SDLCALL refusing_malloc(size_t size)
{
    return refuse() ? NULL : malloc(size);
}

static void *SDLCALL refusing_calloc(size_t count, size_t size)
{
    return refuse() ? NULL : calloc(count, size);
}

static void *SDLCALL refusing_realloc(void *memory, size_t size)
{
    return refuse() ? NULL : realloc(memory, size);
}

static void SDLCALL refusing_free(void *memory)
{
    free(memory);
}

static void check_failing_malloc(void)
{
    void *memory;

    REQUIRE(SDL_SetMemoryFunctions(refusing_malloc, refusing_calloc, refusing_realloc, refusing_free));
    memory = SDL_malloc(16);
    CHECK(memory == NULL);
    CHECK(SDL_strcmp(SDL_GetError(), "Out of memory") == 0);
    CHECK(SDL_GetAtomicInt(&num_refused) < 10);
    SDL_free(memory);
    REQUIRE(SDL_SetMemoryFunctions(malloc, calloc, realloc, free));
    SDL_Quit();
}

static void no_memory_for_first_error(void)
{
    check_failing_malloc();
}

static void no_memory_for_generic_storage(void)
{
    fail_key_create = true;
    check_failing_malloc();
}

static int SDLCALL return_seven(void *data)
{
    return 7;
}

static void no_memory_in_new_thread(void)
{
    SDL_Thread *thread;
    int status = 0;

    allowed_thread = SDL_GetCurrentThreadID();
    REQUIRE(SDL_SetMemoryFunctions(refusing_malloc, refusing_calloc, refusing_realloc, refusing_free));
    thread = SDL_CreateThread(return_seven, "thread", NULL);
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, &status);
    CHECK_INT(status, 7);
    CHECK(SDL_GetAtomicInt(&num_refused) < 10);
    SDL_Quit();
}

static SDL_TLSID tls_value;

static void storage_cannot_be_set(void)
{
    fail_setspecific = true;
    CHECK(!SDL_SetError("an error"));
    CHECK(!SDL_SetTLS(&tls_value, "value", NULL));
    CHECK(SDL_GetTLS(&tls_value) == NULL);
    fail_setspecific = false;

    CHECK(SDL_SetTLS(&tls_value, "value", NULL));
    CHECK(SDL_GetTLS(&tls_value) != NULL);
    SDL_SetError("an error");
    CHECK(SDL_strcmp(SDL_GetError(), "an error") == 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "no_memory_for_first_error", no_memory_for_first_error },
    { "no_memory_for_generic_storage", no_memory_for_generic_storage },
    { "no_memory_in_new_thread", no_memory_in_new_thread },
    { "storage_cannot_be_set", storage_cannot_be_set },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
