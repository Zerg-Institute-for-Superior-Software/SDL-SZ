/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The threads and semaphores of the PS2 kernel, on top of POSIX threads */

#include "SDL_internal.h"

#include "kernel.h"
#include "kernel_util.h"

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define MAIN_THREAD 1
#define MAX_IDS     64

typedef struct
{
    bool exists;
    bool started;
    int state;
    ee_thread_t info;
    void *args;
    pthread_t thread;
} Thread;

typedef struct
{
    bool exists;
    int count;
    int max_count;
} Semaphore;

void *_gp;
bool fake_ps2_cant_start_threads = false;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static Thread threads[MAX_IDS];
static Semaphore semaphores[MAX_IDS];
static __thread int current_thread = MAIN_THREAD;

/* Returns NULL if there is no such thread */
static Thread *GetThread(int id)
{
    return (id > MAIN_THREAD && id < MAX_IDS && threads[id].exists) ? &threads[id] : NULL;
}

static Semaphore *GetSemaphore(int id)
{
    return (id > 0 && id < MAX_IDS && semaphores[id].exists) ? &semaphores[id] : NULL;
}

/* Waits until another thread changed something */
static void WaitForChange(void)
{
    struct timespec timeout;

    clock_gettime(CLOCK_REALTIME, &timeout);
    timeout.tv_sec += 10;
    if (pthread_cond_timedwait(&changed, &lock, &timeout) != 0) {
        printf("deadlock\n");
        fflush(stdout);
        _Exit(1);
    }
}

static void *ThreadMain(void *arg)
{
    Thread *thread = (Thread *)arg;
    int (*func)(void *) = (int (*)(void *))thread->info.func;

    current_thread = (int)(thread - threads);
    func(thread->args);

    pthread_mutex_lock(&lock);
    thread->state = THS_DORMANT;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return NULL;
}

int CreateThread(ee_thread_t *info)
{
    int result = -1;
    int id;

    pthread_mutex_lock(&lock);
    for (id = MAIN_THREAD + 1; id < MAX_IDS && result < 0; ++id) {
        Thread *thread = &threads[id];
        if (!thread->exists) {
            SDL_zerop(thread);
            thread->exists = true;
            thread->state = THS_DORMANT;
            thread->info = *info;
            thread->info.current_priority = info->initial_priority;
            result = id;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int StartThread(int thread_id, void *args)
{
    Thread *thread;
    int result = -1;

    pthread_mutex_lock(&lock);
    thread = GetThread(thread_id);
    if (thread && !thread->started && !fake_ps2_cant_start_threads) {
        thread->args = args;
        thread->state = THS_READY;
        if (pthread_create(&thread->thread, NULL, ThreadMain, thread) == 0) {
            thread->started = true;
            result = thread_id;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int TerminateThread(int thread_id)
{
    Thread *thread;
    int result = -1;

    pthread_mutex_lock(&lock);
    thread = GetThread(thread_id);
    if (thread && thread->state != THS_DORMANT && thread_id != current_thread) {
        /* It can't be stopped here, so it has to end */
        while (thread->state != THS_DORMANT) {
            WaitForChange();
        }
        result = thread_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int DeleteThread(int thread_id)
{
    Thread *thread;
    int result = -1;

    pthread_mutex_lock(&lock);
    thread = GetThread(thread_id);
    if (thread && thread->state == THS_DORMANT) {
        thread->exists = false;
        result = thread_id;
    }
    if (result >= 0 && thread->started) {
        pthread_t ended = thread->thread;
        pthread_mutex_unlock(&lock);
        pthread_join(ended, NULL);
    } else {
        pthread_mutex_unlock(&lock);
    }
    return result;
}

int ReleaseWaitThread(int thread_id)
{
    /* Nothing waits when SDL calls this */
    return -1;
}

int GetThreadId(void)
{
    return current_thread;
}

int ReferThreadStatus(int thread_id, ee_thread_status_t *info)
{
    int result = -1;

    pthread_mutex_lock(&lock);
    if (thread_id == MAIN_THREAD) {
        SDL_zerop(info);
        info->current_priority = 64;
        result = THS_RUN;
    } else {
        const Thread *thread = GetThread(thread_id);
        if (thread) {
            *info = thread->info;
            result = thread->state;
        }
    }
    if (result >= 0) {
        info->status = result;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int ChangeThreadPriority(int thread_id, int priority)
{
    Thread *thread;
    int result = -1;

    pthread_mutex_lock(&lock);
    thread = GetThread(thread_id);
    if (thread) {
        result = thread->info.current_priority;
        thread->info.current_priority = priority;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int CreateSema(ee_sema_t *sema)
{
    int result = -1;
    int id;

    pthread_mutex_lock(&lock);
    for (id = 1; id < MAX_IDS && result < 0; ++id) {
        if (!semaphores[id].exists) {
            semaphores[id].exists = true;
            semaphores[id].count = sema->init_count;
            semaphores[id].max_count = sema->max_count;
            result = id;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int DeleteSema(int sema_id)
{
    Semaphore *semaphore;
    int result = -1;

    pthread_mutex_lock(&lock);
    semaphore = GetSemaphore(sema_id);
    if (semaphore) {
        semaphore->exists = false;
        pthread_cond_broadcast(&changed);
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int SignalSema(int sema_id)
{
    Semaphore *semaphore;
    int result = -1;

    pthread_mutex_lock(&lock);
    semaphore = GetSemaphore(sema_id);
    if (semaphore && semaphore->count < semaphore->max_count) {
        ++semaphore->count;
        pthread_cond_broadcast(&changed);
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int iSignalSema(int sema_id)
{
    return SignalSema(sema_id);
}

int WaitSema(int sema_id)
{
    Semaphore *semaphore;
    int result = -1;

    pthread_mutex_lock(&lock);
    while ((semaphore = GetSemaphore(sema_id)) != NULL && semaphore->count == 0) {
        WaitForChange();
    }
    if (semaphore) {
        --semaphore->count;
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int PollSema(int sema_id)
{
    Semaphore *semaphore;
    int result = -1;

    pthread_mutex_lock(&lock);
    semaphore = GetSemaphore(sema_id);
    if (semaphore && semaphore->count > 0) {
        --semaphore->count;
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int WaitSemaEx(int sema_id, int signal, u64 *timeout)
{
    struct timespec end;
    Semaphore *semaphore;
    int result = -1;
    int error = 0;

    if (!timeout) {
        SDL_assert(signal == 1);
        return WaitSema(sema_id);
    }

    clock_gettime(CLOCK_REALTIME, &end);
    end.tv_sec += (time_t)(*timeout / SDL_US_PER_SECOND);
    end.tv_nsec += (long)(*timeout % SDL_US_PER_SECOND) * SDL_NS_PER_US;
    if (end.tv_nsec >= SDL_NS_PER_SECOND) {
        end.tv_nsec -= SDL_NS_PER_SECOND;
        ++end.tv_sec;
    }

    pthread_mutex_lock(&lock);
    while ((semaphore = GetSemaphore(sema_id)) != NULL && semaphore->count < signal && error != ETIMEDOUT) {
        error = pthread_cond_timedwait(&changed, &lock, &end);
    }
    if (semaphore && semaphore->count >= signal) {
        semaphore->count -= signal;
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int ReferSemaStatus(int sema_id, ee_sema_t *info)
{
    const Semaphore *semaphore;
    int result = -1;

    pthread_mutex_lock(&lock);
    semaphore = GetSemaphore(sema_id);
    if (semaphore) {
        SDL_zerop(info);
        info->count = semaphore->count;
        info->max_count = semaphore->max_count;
        result = sema_id;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int FakePS2_CountThreads(void)
{
    int count = 0;
    int id;

    pthread_mutex_lock(&lock);
    for (id = 0; id < MAX_IDS; ++id) {
        count += threads[id].exists ? 1 : 0;
    }
    pthread_mutex_unlock(&lock);
    return count;
}

int FakePS2_CountSemaphores(void)
{
    int count = 0;
    int id;

    pthread_mutex_lock(&lock);
    for (id = 0; id < MAX_IDS; ++id) {
        count += semaphores[id].exists ? 1 : 0;
    }
    pthread_mutex_unlock(&lock);
    return count;
}

void FakePS2_WaitUntilDormant(int thread_id)
{
    const Thread *thread;

    pthread_mutex_lock(&lock);
    while ((thread = GetThread(thread_id)) != NULL && thread->state != THS_DORMANT) {
        WaitForChange();
    }
    pthread_mutex_unlock(&lock);
}
