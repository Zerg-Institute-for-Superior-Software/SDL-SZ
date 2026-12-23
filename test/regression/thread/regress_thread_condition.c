/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The generic condition variables, for platforms that have none of their own. The hooks
   stop a waiting thread at the worst moment, as if it got no processor time there. */

#include "SDL_internal.h"

#ifndef SDL_THREAD_GENERIC_COND_SUFFIX
#define SDL_THREAD_GENERIC_COND_SUFFIX 1
#endif

typedef struct
{
    SDL_Thread *handle;
    SDL_Semaphore *progress;  /* signaled when the thread is about to block or has finished */
    SDL_Semaphore *finished;
    SDL_Semaphore *resume;    /* if this isn't NULL, the thread stops where it waits for the condition */
    bool stop_after_wait;     /* stop when this wait has ended instead of before it */
    Sint64 timeout;
    bool result;
} TestThread;

static SDL_TLSID current_thread;
static SDL_Condition *condition;
static SDL_Mutex *condition_mutex;

static bool IsConditionSemaphore(SDL_Semaphore *sem);

static void StopThread(TestThread *thread)
{
    SDL_SignalSemaphore(thread->progress);
    SDL_WaitSemaphore(thread->resume);
}

static bool HookedWaitSemaphoreTimeoutNS(SDL_Semaphore *sem, Sint64 timeoutNS)
{
    TestThread *thread = (TestThread *)SDL_GetTLS(&current_thread);
    bool result;

    if (!thread) {
        return SDL_WaitSemaphoreTimeoutNS(sem, timeoutNS);
    }

    if (!thread->resume || timeoutNS == 0 || !IsConditionSemaphore(sem)) {
        if (SDL_WaitSemaphoreTimeoutNS(sem, 0)) {
            return true;
        } else if (timeoutNS == 0) {
            return false;
        }
        SDL_SignalSemaphore(thread->progress);
        return SDL_WaitSemaphoreTimeoutNS(sem, timeoutNS);
    }

    if (!thread->stop_after_wait) {
        StopThread(thread);
    }
    result = SDL_WaitSemaphoreTimeoutNS(sem, timeoutNS);
    if (thread->stop_after_wait) {
        StopThread(thread);
    }
    return result;
}

static void HookedWaitSemaphore(SDL_Semaphore *sem)
{
    HookedWaitSemaphoreTimeoutNS(sem, -1);
}

static bool HookedTryWaitSemaphore(SDL_Semaphore *sem)
{
    return HookedWaitSemaphoreTimeoutNS(sem, 0);
}

#undef SDL_WaitSemaphoreTimeoutNS
#undef SDL_WaitSemaphore
#undef SDL_TryWaitSemaphore
#define SDL_WaitSemaphoreTimeoutNS HookedWaitSemaphoreTimeoutNS
#define SDL_WaitSemaphore          HookedWaitSemaphore
#define SDL_TryWaitSemaphore       HookedTryWaitSemaphore

#include "../../../src/thread/generic/SDL_syscond.c"

#include "../regression.h"

#define TIMEOUT_MS 10000

static bool IsConditionSemaphore(SDL_Semaphore *sem)
{
    return sem == ((SDL_cond_generic *)condition)->sem;
}

static void init_thread(TestThread *thread, Sint64 timeout, bool stops)
{
    SDL_zerop(thread);
    thread->progress = SDL_CreateSemaphore(0);
    thread->finished = SDL_CreateSemaphore(0);
    thread->resume = stops ? SDL_CreateSemaphore(0) : NULL;
    thread->timeout = timeout;
    REQUIRE(thread->progress != NULL && thread->finished != NULL && (thread->resume != NULL) == stops);
}

static void start_thread(TestThread *thread, SDL_ThreadFunction function)
{
    thread->handle = SDL_CreateThread(function, NULL, thread);
    REQUIRE(thread->handle != NULL);

    /* Go on when it can't do anything */
    REQUIRE(SDL_WaitSemaphoreTimeout(thread->progress, TIMEOUT_MS));
}

static void finish_thread(TestThread *thread)
{
    SDL_SignalSemaphore(thread->finished);
    SDL_SignalSemaphore(thread->progress);
}

static void cleanup_thread(TestThread *thread)
{
    SDL_WaitThread(thread->handle, NULL);
    SDL_DestroySemaphore(thread->progress);
    SDL_DestroySemaphore(thread->finished);
    SDL_DestroySemaphore(thread->resume);
}

static int SDLCALL wait_for_condition(void *data)
{
    TestThread *thread = (TestThread *)data;

    SDL_SetTLS(&current_thread, thread, NULL);
    SDL_LockMutex(condition_mutex);
    thread->result = SDL_WaitConditionTimeoutNS_generic(condition, condition_mutex, thread->timeout);
    SDL_UnlockMutex(condition_mutex);
    SDL_SetTLS(&current_thread, NULL, NULL);
    finish_thread(thread);
    return 0;
}

static int SDLCALL signal_condition(void *data)
{
    TestThread *thread = (TestThread *)data;

    SDL_SetTLS(&current_thread, thread, NULL);
    SDL_SignalCondition_generic(condition);
    SDL_SetTLS(&current_thread, NULL, NULL);
    finish_thread(thread);
    return 0;
}

static int SDLCALL broadcast_condition(void *data)
{
    TestThread *thread = (TestThread *)data;

    SDL_SetTLS(&current_thread, thread, NULL);
    SDL_BroadcastCondition_generic(condition);
    SDL_SetTLS(&current_thread, NULL, NULL);
    finish_thread(thread);
    return 0;
}

static void start_test(void)
{
    /* Windows versions without condition variables have no other semaphores than these */
    SDL_SetHint(SDL_HINT_WINDOWS_FORCE_SEMAPHORE_KERNEL, "1");

    condition_mutex = SDL_CreateMutex();
    condition = SDL_CreateCondition_generic();
    REQUIRE(condition_mutex != NULL && condition != NULL);
}

static void end_test(void)
{
    SDL_DestroyCondition_generic(condition);
    SDL_DestroyMutex(condition_mutex);
    SDL_Quit();
}

/* The first thread waits when the condition is signaled, the second one starts to wait after that */
static void check_late_waiter(SDL_ThreadFunction wake)
{
    TestThread first, second, waker;

    start_test();
    init_thread(&first, -1, true);
    init_thread(&second, SDL_MS_TO_NS(50), false);
    init_thread(&waker, 0, false);

    start_thread(&first, wait_for_condition);
    start_thread(&waker, wake);
    start_thread(&second, wait_for_condition);
    SDL_SignalSemaphore(first.resume);

    REQUIRE(SDL_WaitSemaphoreTimeout(first.finished, 5000));
    CHECK(first.result);
    REQUIRE(SDL_WaitSemaphoreTimeout(waker.finished, TIMEOUT_MS));
    REQUIRE(SDL_WaitSemaphoreTimeout(second.finished, TIMEOUT_MS));
    CHECK(!second.result);

    cleanup_thread(&first);
    cleanup_thread(&second);
    cleanup_thread(&waker);
    end_test();
}

static void signal_before_late_waiter(void)
{
    check_late_waiter(signal_condition);
}

static void broadcast_before_late_waiter(void)
{
    check_late_waiter(broadcast_condition);
}

/* The time of the first thread is up, but it didn't notice before the condition was signaled */
static void signal_after_timeout(void)
{
    TestThread first, second, waker;

    start_test();
    init_thread(&first, SDL_MS_TO_NS(10), true);
    first.stop_after_wait = true;
    init_thread(&second, SDL_MS_TO_NS(50), false);
    init_thread(&waker, 0, false);

    start_thread(&first, wait_for_condition);
    start_thread(&waker, signal_condition);
    SDL_SignalSemaphore(first.resume);
    REQUIRE(SDL_WaitSemaphoreTimeout(first.finished, TIMEOUT_MS));
    REQUIRE(SDL_WaitSemaphoreTimeout(waker.finished, TIMEOUT_MS));

    /* Nothing is left of the signal for the next thread */
    start_thread(&second, wait_for_condition);
    REQUIRE(SDL_WaitSemaphoreTimeout(second.finished, TIMEOUT_MS));
    CHECK(!second.result);

    cleanup_thread(&first);
    cleanup_thread(&second);
    cleanup_thread(&waker);
    end_test();
}

#define NUM_ITEMS 1000

static bool item_available;
static bool stop_consumer;
static SDL_Semaphore *item_consumed;

static int SDLCALL consume_items(void *data)
{
    SDL_LockMutex(condition_mutex);
    for (;;) {
        while (!item_available && !stop_consumer) {
            SDL_WaitConditionTimeoutNS_generic(condition, condition_mutex, -1);
        }
        if (!item_available) {
            break;
        }
        item_available = false;
        SDL_SignalSemaphore(item_consumed);
    }
    SDL_UnlockMutex(condition_mutex);
    return 0;
}

static SDL_AtomicInt stop_polling;

static int SDLCALL poll_condition(void *data)
{
    while (!SDL_GetAtomicInt(&stop_polling)) {
        SDL_LockMutex(condition_mutex);
        SDL_WaitConditionTimeoutNS_generic(condition, condition_mutex, SDL_US_TO_NS(20));
        SDL_UnlockMutex(condition_mutex);
    }
    return 0;
}

/* Without hooks: one thread waits for items while others use the same condition with a short timeout */
static void broadcast_with_polling_threads(void)
{
    SDL_Thread *consumer;
    SDL_Thread *pollers[3];
    int i;

    start_test();
    item_consumed = SDL_CreateSemaphore(0);
    REQUIRE(item_consumed != NULL);
    consumer = SDL_CreateThread(consume_items, NULL, NULL);
    REQUIRE(consumer != NULL);
    for (i = 0; i < SDL_arraysize(pollers); ++i) {
        pollers[i] = SDL_CreateThread(poll_condition, NULL, NULL);
        REQUIRE(pollers[i] != NULL);
    }

    for (i = 0; i < NUM_ITEMS; ++i) {
        SDL_LockMutex(condition_mutex);
        item_available = true;
        SDL_UnlockMutex(condition_mutex);
        SDL_BroadcastCondition_generic(condition);
        REQUIRE(SDL_WaitSemaphoreTimeout(item_consumed, TIMEOUT_MS));
    }

    SDL_LockMutex(condition_mutex);
    stop_consumer = true;
    SDL_BroadcastCondition_generic(condition);
    SDL_UnlockMutex(condition_mutex);
    SDL_WaitThread(consumer, NULL);
    SDL_SetAtomicInt(&stop_polling, 1);
    for (i = 0; i < SDL_arraysize(pollers); ++i) {
        SDL_WaitThread(pollers[i], NULL);
    }
    SDL_DestroySemaphore(item_consumed);
    end_test();
}

static const RegressionCase cases[] = {
    { "signal_before_late_waiter", signal_before_late_waiter },
    { "broadcast_before_late_waiter", broadcast_before_late_waiter },
    { "signal_after_timeout", signal_after_timeout },
    { "broadcast_with_polling_threads", broadcast_with_polling_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
