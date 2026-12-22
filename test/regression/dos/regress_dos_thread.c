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

/* This locks the list of valid objects, so other threads can run if one of them has locked it */
static bool wait_for_object_list = false;
#define SDL_SetObjectValid(object, type, valid)  \
    do {                                         \
        SDL_SetObjectValid(object, type, valid); \
        if (wait_for_object_list) {              \
            DOS_Yield();                         \
        }                                        \
    } while (0)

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

/* Counts the allocated stacks, which are recognized by their size */
#define STACK_SIZE (64 * 1024 + 48)
static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static void *stacks[DOS_MAX_THREADS];
static int stack_count;
static int finished_count;

static void *SDLCALL stack_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory && size == STACK_SIZE) {
        REQUIRE(stack_count < SDL_arraysize(stacks));
        stacks[stack_count++] = memory;
    }
    return memory;
}

static void SDLCALL stack_free(void *memory)
{
    int i;

    for (i = 0; memory && i < stack_count; ++i) {
        if (stacks[i] == memory) {
            stacks[i] = stacks[--stack_count];
            break;
        }
    }
    real_free(memory);
}

static SDL_Thread *create_counted_thread(SDL_ThreadFunction function, void *data)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Thread *thread;

    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)function);
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, data);
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, STACK_SIZE);
    thread = SDL_CreateThreadWithProperties(props);
    REQUIRE(thread != NULL);
    SDL_DestroyProperties(props);
    return thread;
}

static int SDLCALL wait_and_finish(void *data)
{
    SDL_WaitSemaphore((SDL_Semaphore *)data);
    ++finished_count;
    return 42;
}

/* Only this thread and the main thread exist when the one that created this has exited */
static int SDLCALL last_in_chain(void *data)
{
    CHECK_INT(stack_count, 1);
    SDL_SignalSemaphore((SDL_Semaphore *)data);
    return 0;
}

static int SDLCALL first_in_chain(void *data)
{
    SDL_DetachThread(create_counted_thread(last_in_chain, data));
    return 0;
}

static void detached_threads(void)
{
    SDL_Semaphore *semaphore;
    SDL_Thread *thread;
    int i, status = 0;

    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(stack_malloc, real_calloc, real_realloc, stack_free));
    semaphore = SDL_CreateSemaphore(0);

    /* More threads than can exist at the same time */
    for (i = 0; i < DOS_MAX_THREADS; ++i) {
        /* Detached before it starts */
        thread = create_counted_thread(wait_and_finish, semaphore);
        SDL_DetachThread(thread);
        DOS_Yield();
        CHECK_INT(stack_count, 1);
        SDL_SignalSemaphore(semaphore);
        DOS_Yield();
        CHECK_INT(stack_count, 0);

        /* Detached while it's waiting */
        thread = create_counted_thread(wait_and_finish, semaphore);
        DOS_Yield();
        SDL_DetachThread(thread);
        CHECK_INT(stack_count, 1);
        SDL_SignalSemaphore(semaphore);
        DOS_Yield();
        CHECK_INT(stack_count, 0);

        /* It finishes while it's being detached */
        thread = create_counted_thread(wait_and_finish, semaphore);
        SDL_SignalSemaphore(semaphore);
        wait_for_object_list = true;
        SDL_DetachThread(thread);
        wait_for_object_list = false;
        CHECK_INT(stack_count, 0);

        /* Detached after it finished */
        thread = create_counted_thread(wait_and_finish, semaphore);
        SDL_SignalSemaphore(semaphore);
        DOS_Yield();
        CHECK_INT(stack_count, 1);
        SDL_DetachThread(thread);
        CHECK_INT(stack_count, 0);

        /* Not detached */
        thread = create_counted_thread(wait_and_finish, semaphore);
        SDL_SignalSemaphore(semaphore);
        SDL_WaitThread(thread, &status);
        CHECK_INT(status, 42);
        CHECK_INT(stack_count, 0);
        CHECK_INT(finished_count, (i + 1) * 5);
    }

    /* The first thread that runs after a detached thread exits is a new one */
    SDL_DetachThread(create_counted_thread(first_in_chain, semaphore));
    SDL_WaitSemaphore(semaphore);
    DOS_Yield();
    CHECK_INT(stack_count, 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "tls_keeps_values", tls_keeps_values },
    { "tls_in_all_threads", tls_in_all_threads },
    { "thread_id", thread_id },
    { "detached_threads", detached_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
