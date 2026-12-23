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

/* Counts the allocated stacks, which are recognized by their size */
#define STACK_SIZE 12345

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static void *stacks[8];
static int stack_count;
static SDL_SpinLock stack_lock;
static bool no_memory_for_stacks = false;

static void *SDLCALL stack_malloc(size_t size)
{
    void *memory;

    if (size != STACK_SIZE) {
        return real_malloc(size);
    }
    if (no_memory_for_stacks) {
        return NULL;
    }
    memory = real_malloc(size);
    SDL_LockSpinlock(&stack_lock);
    REQUIRE(memory != NULL && stack_count < (int)SDL_arraysize(stacks));
    stacks[stack_count++] = memory;
    SDL_UnlockSpinlock(&stack_lock);
    return memory;
}

static void SDLCALL stack_free(void *memory)
{
    int i;

    SDL_LockSpinlock(&stack_lock);
    for (i = 0; memory && i < stack_count; ++i) {
        if (stacks[i] == memory) {
            stacks[i] = stacks[--stack_count];
            break;
        }
    }
    SDL_UnlockSpinlock(&stack_lock);
    real_free(memory);
}

static void count_stacks(void)
{
    if (!real_malloc) {
        SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
        REQUIRE(SDL_SetMemoryFunctions(stack_malloc, real_calloc, real_realloc, stack_free));
    }
}

static void failed_threads(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);
    SDL_Thread *thread;
    ee_thread_t info;
    ee_sema_t sema;
    int ids[100];
    int count, status;

    count_stacks();

    /* No memory for the stack */
    no_memory_for_stacks = true;
    CHECK(SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore) == NULL);
    no_memory_for_stacks = false;
    CHECK_INT(FakePS2_CountThreads(), 0);
    CHECK_INT(FakePS2_CountSemaphores(), 0);

    /* No more threads */
    SDL_zero(info);
    for (count = 0; count < (int)SDL_arraysize(ids) && (ids[count] = CreateThread(&info)) >= 0; ++count) {
    }
    CHECK(count > 0 && count < (int)SDL_arraysize(ids));
    CHECK(SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore) == NULL);
    CHECK_INT(stack_count, 0);
    CHECK_INT(FakePS2_CountThreads(), count);
    CHECK_INT(FakePS2_CountSemaphores(), 0);
    while (count > 0) {
        DeleteThread(ids[--count]);
    }

    /* No more semaphores */
    SDL_zero(sema);
    for (count = 0; count < (int)SDL_arraysize(ids) && (ids[count] = CreateSema(&sema)) >= 0; ++count) {
    }
    CHECK(count > 0 && count < (int)SDL_arraysize(ids));
    CHECK(SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore) == NULL);
    CHECK_INT(stack_count, 0);
    CHECK_INT(FakePS2_CountThreads(), 0);
    CHECK_INT(FakePS2_CountSemaphores(), count);
    while (count > 0) {
        DeleteSema(ids[--count]);
    }

    fake_ps2_cant_start_threads = true;
    CHECK(SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore) == NULL);
    fake_ps2_cant_start_threads = false;
    CHECK_INT(stack_count, 0);
    CHECK_INT(FakePS2_CountThreads(), 0);
    CHECK_INT(FakePS2_CountSemaphores(), 0);

    thread = SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore);
    REQUIRE(thread != NULL);
    CHECK_INT(stack_count, 1);
    SDL_SignalSemaphore(semaphore);
    status = 0;
    SDL_WaitThread(thread, &status);
    CHECK_INT(status, 42);
    CHECK_INT(stack_count, 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

/* What a detached thread used is freed when another thread is created */
static void detached_threads_are_freed(void)
{
    SDL_Semaphore *semaphore = SDL_CreateSemaphore(0);
    SDL_Thread *thread;
    int ids[3];
    int i;

    count_stacks();
    destructor_calls = 0;

    /* More threads than can exist at the same time */
    for (i = 0; i < 100; ++i) {
        thread = SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore);
        REQUIRE(thread != NULL);
        CHECK_INT(stack_count, 1);
        CHECK_INT(FakePS2_CountThreads(), 1);
        CHECK_INT(FakePS2_CountSemaphores(), 1);
        ids[0] = (int)SDL_GetThreadID(thread);
        if (i & 1) {
            SDL_SignalSemaphore(semaphore); /* It ends before, while or after it's detached */
        }
        SDL_DetachThread(thread);
        if (!(i & 1)) {
            SDL_SignalSemaphore(semaphore);
        }
        FakePS2_WaitUntilDormant(ids[0]);
        CHECK_INT(destructor_calls, i + 1);
    }

    /* But not while it's still running */
    for (i = 0; i < (int)SDL_arraysize(ids); ++i) {
        thread = SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore);
        REQUIRE(thread != NULL);
        CHECK_INT(stack_count, i + 1);
        CHECK_INT(FakePS2_CountThreads(), i + 1);
        CHECK_INT(FakePS2_CountSemaphores(), i + 1);
        ids[i] = (int)SDL_GetThreadID(thread);
        SDL_DetachThread(thread);
    }
    for (i = 0; i < (int)SDL_arraysize(ids); ++i) {
        SDL_SignalSemaphore(semaphore);
    }
    for (i = 0; i < (int)SDL_arraysize(ids); ++i) {
        FakePS2_WaitUntilDormant(ids[i]);
    }

    thread = SDL_CreateThreadWithStackSize(wait_and_finish, "worker", STACK_SIZE, semaphore);
    REQUIRE(thread != NULL);
    CHECK_INT(stack_count, 1);
    CHECK_INT(FakePS2_CountThreads(), 1);
    CHECK_INT(FakePS2_CountSemaphores(), 1);
    SDL_SignalSemaphore(semaphore);
    SDL_WaitThread(thread, NULL);
    CHECK_INT(stack_count, 0);
    CHECK_INT(FakePS2_CountThreads(), 0);
    CHECK_INT(FakePS2_CountSemaphores(), 0);

    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "joined_threads", joined_threads },
    { "failed_threads", failed_threads },
    { "detached_threads", detached_threads_are_freed },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
