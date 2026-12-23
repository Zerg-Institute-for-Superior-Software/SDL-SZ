/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The job thread of the Wayland backend. The test controls when its threads go on after they release a lock. */

#include "SDL_internal.h"

static void after_unlock(SDL_Mutex *mutex);
static bool before_wait(SDL_Mutex *mutex);

static void unlock_mutex(SDL_Mutex *mutex)
{
    SDL_UnlockMutex(mutex);
    after_unlock(mutex);
}

static void wait_condition(SDL_Condition *cond, SDL_Mutex *mutex)
{
    if (before_wait(mutex)) {
        SDL_WaitCondition(cond, mutex);
    }
}

#undef SDL_UnlockMutex
#define SDL_UnlockMutex unlock_mutex
#undef SDL_WaitCondition
#define SDL_WaitCondition wait_condition

#include "../../../src/video/wayland/SDL_waylandeventthread.c"

#include <unistd.h>

#include "regression.h"

static Wayland_JobThreadContext *context;
static SDL_ThreadID test_thread;
static SDL_Semaphore *job_taken;     /* The job thread has taken a job out of the queue, and waits for job_may_start */
static SDL_Semaphore *job_may_start;
static bool stop_after_taking_job;
static bool wake_up_early;

static void after_unlock(SDL_Mutex *mutex)
{
    if (stop_after_taking_job && mutex == context->queue_lock && SDL_GetCurrentThreadID() != test_thread) {
        stop_after_taking_job = false;
        SDL_SignalSemaphore(job_taken);
        SDL_WaitSemaphore(job_may_start);
    }
}

static bool before_wait(SDL_Mutex *mutex)
{
    /* The job thread only waits for jobs. It can do that before the test has got the context. */
    if (SDL_GetCurrentThreadID() == test_thread && mutex == context->completion_lock) {
        if (wake_up_early) {
            wake_up_early = false;
            return false;
        }
        SDL_SignalSemaphore(job_may_start);
    }
    return true;
}

static void SDLCALL count_run(void *userdata)
{
    SDL_AddAtomicInt((SDL_AtomicInt *)userdata, 1);
}

static void SDLCALL block(void *userdata)
{
    SDL_WaitSemaphore((SDL_Semaphore *)userdata);
}

static void SDLCALL count_run_later(void *userdata)
{
    SDL_SignalSemaphore(job_taken);
    SDL_WaitSemaphore(job_may_start);
    count_run(userdata);
}

static void start_jobs(void)
{
    alarm(10); /* Ends the test if there is a deadlock */
    REQUIRE(Wayland_LoadSymbols());
    test_thread = SDL_GetCurrentThreadID();
    job_taken = SDL_CreateSemaphore(0);
    job_may_start = SDL_CreateSemaphore(0);
    context = Wayland_CreateJobThread();
    REQUIRE(context != NULL);
}

static void stop_jobs(void)
{
    Wayland_DestroyJobThread(context);
    SDL_DestroySemaphore(job_taken);
    SDL_DestroySemaphore(job_may_start);
    Wayland_UnloadSymbols();
    SDL_Quit();
    alarm(0);
}

/* SDL cancels a job in the moment when the thread has decided to run it. That's too late to cancel it,
 * so Wayland_CancelJob() has to wait until the job is done. */
static void cancel_starting_job(void)
{
    SDL_Semaphore *blocker = SDL_CreateSemaphore(0);
    SDL_AtomicInt runs = { 0 };
    Wayland_JobID id;

    start_jobs();

    SDL_LockMutex(context->queue_lock);
    stop_after_taking_job = true;
    SDL_UnlockMutex(context->queue_lock);
    CHECK(Wayland_AddJob(context, count_run, &runs, &id));
    SDL_WaitSemaphore(job_taken);
    Wayland_CancelJob(context, id);
    CHECK_INT(SDL_GetAtomicInt(&runs), 1);

    /* A job that is still in the queue is dropped, the others are run. */
    CHECK(Wayland_AddJob(context, block, blocker, NULL));
    CHECK(Wayland_AddJob(context, count_run, &runs, &id));
    CHECK(Wayland_AddJob(context, count_run, &runs, NULL));
    Wayland_CancelJob(context, id);
    SDL_SignalSemaphore(blocker);

    stop_jobs();
    CHECK_INT(SDL_GetAtomicInt(&runs), 2);
    SDL_DestroySemaphore(blocker);
}

/* The system may wake up a thread that waits for a condition variable without a reason. */
static void early_wakeup(void)
{
    SDL_AtomicInt runs = { 0 };
    Wayland_JobID id;

    start_jobs();
    CHECK(Wayland_AddJob(context, count_run_later, &runs, &id));
    SDL_WaitSemaphore(job_taken);
    wake_up_early = true;
    Wayland_CancelJob(context, id);
    CHECK(!wake_up_early);
    CHECK_INT(SDL_GetAtomicInt(&runs), 1);
    SDL_SignalSemaphore(job_may_start);
    stop_jobs();
}

static const RegressionCase cases[] = {
    { "cancel_starting_job", cancel_starting_job },
    { "early_wakeup", early_wakeup },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
