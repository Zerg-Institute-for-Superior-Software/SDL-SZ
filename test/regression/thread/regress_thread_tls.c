/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Thread-local storage if the system or the application has no memory for it, and its cleanup */

#include "SDL_internal.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

static bool fail_key_create = false;
static bool fail_setspecific = false;
static int setspecific_calls = 0;
static int num_keys = 0;
static bool fail_original_realloc = false;
static SDL_realloc_func original_realloc;

static int fake_pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    const int result = fail_key_create ? EAGAIN : pthread_key_create(key, destructor);
    if (result == 0) {
        ++num_keys;
    }
    return result;
}

static int fake_pthread_key_delete(pthread_key_t key)
{
    --num_keys;
    return pthread_key_delete(key);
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

static void *SDLCALL fake_original_realloc(void *memory, size_t size)
{
    return fail_original_realloc ? NULL : original_realloc(memory, size);
}

static void GetFakeOriginalMemoryFunctions(SDL_malloc_func *malloc_func, SDL_calloc_func *calloc_func, SDL_realloc_func *realloc_func, SDL_free_func *free_func)
{
    SDL_GetOriginalMemoryFunctions(malloc_func, calloc_func, &original_realloc, free_func);
    if (realloc_func) {
        *realloc_func = fake_original_realloc;
    }
}

#undef SDL_GetOriginalMemoryFunctions
#define SDL_GetOriginalMemoryFunctions GetFakeOriginalMemoryFunctions
/* NetBSD implements some pthread calls as macros. Keep them in the wrappers above. */
#undef pthread_key_create
#undef pthread_key_delete
#undef pthread_setspecific
#define pthread_key_create  fake_pthread_key_create
#define pthread_key_delete  fake_pthread_key_delete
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

static SDL_TLSID tls_many[10 * TLS_ALLOC_CHUNKSIZE];

static int SDLCALL set_many_values(void *data)
{
    int i;
    for (i = 0; i < SDL_arraysize(tls_many); ++i) {
        CHECK(SDL_SetTLS(&tls_many[i], &tls_many[i], NULL));
    }
    for (i = 0; i < SDL_arraysize(tls_many); ++i) {
        CHECK(SDL_GetTLS(&tls_many[i]) == &tls_many[i]);
    }
    return 0;
}

/* A process has a limited number of keys, so a library that is unloaded has to give its key back */
static void key_deleted_by_quit(void)
{
    SDL_Thread *thread;

    REQUIRE(SDL_Init(0));
    CHECK_INT(num_keys, 1);
    CHECK(SDL_SetTLS(&tls_value, "value", NULL));
    SDL_Quit();
    CHECK_INT(num_keys, 0);

    REQUIRE(SDL_Init(0));
    CHECK_INT(num_keys, 1);
    set_many_values(NULL);
    thread = SDL_CreateThread(set_many_values, "thread", NULL);
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, NULL);
    CHECK_INT(num_keys, 1);
    SDL_Quit();
    CHECK_INT(num_keys, 0);
}

/* The text of an error is stored in memory from the original functions as well */
static void no_memory_for_error_text(void)
{
    const char *error;

    SDL_SetError("the first error");
    CHECK(SDL_strcmp(SDL_GetError(), "the first error") == 0);

    fail_original_realloc = true;
    SDL_SetError("the second error");
    error = SDL_GetError();
    CHECK(error != NULL);
    CHECK(error && SDL_strcmp(error, "Out of memory") == 0);

    fail_original_realloc = false;
    SDL_SetError("the third error");
    CHECK(SDL_strcmp(SDL_GetError(), "the third error") == 0);
    SDL_SetError("the fourth error");
    CHECK(SDL_strcmp(SDL_GetError(), "the fourth error") == 0);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "no_memory_for_first_error", no_memory_for_first_error },
    { "no_memory_for_generic_storage", no_memory_for_generic_storage },
    { "no_memory_in_new_thread", no_memory_in_new_thread },
    { "storage_cannot_be_set", storage_cannot_be_set },
    { "key_deleted_by_quit", key_deleted_by_quit },
    { "no_memory_for_error_text", no_memory_for_error_text },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
