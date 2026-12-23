/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The threads of the Vita and the PSP. Everything else, like semaphores and TLS, comes from the host. */

#include "SDL_internal.h"

#include <pthread.h>
#include <time.h>

#undef SDL_THREAD_PTHREAD
#include "../../../src/thread/SDL_thread_c.h"
#include "../../../src/thread/SDL_systhread.h"

static void before_detaching_system_thread(void);

/* Call this at the point where the other thread can end while it's being detached */
#define SDL_SYS_DetachThread(thread) (before_detaching_system_thread(), SDL_SYS_DetachThread(thread))
#include "../../../src/thread/SDL_thread.c"
#undef SDL_SYS_DetachThread

#ifdef SDL_THREAD_PSP
#include "../../../src/thread/psp/SDL_systhread.c"
#else
#include "../../../src/thread/vita/SDL_systhread.c"
#endif

#include "../regression.h"

/* The kernel. A thread that has ended is dormant, and still there until it's deleted. This is only possible
 * for a dormant thread, but a thread can delete itself when it ends. */

#define MAIN_THREAD 1
#define MAX_THREADS 16 /* This is where the memory ends */

typedef struct
{
    bool exists;
    bool dormant;
    bool started;
    SceKernelThreadEntry entry;
    int priority;
    char name[32];
    void *argument; /* The kernel copies the arguments. A pointer has 4 bytes on the console, but not here. */
    pthread_t thread;
} FakeThread;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static FakeThread threads[MAIN_THREAD + 1 + MAX_THREADS];
static __thread SceUID current_thread = MAIN_THREAD;

/* Returns NULL if there is no such thread */
static FakeThread *get_thread(SceUID id)
{
    return (id > MAIN_THREAD && id < SDL_arraysize(threads) && threads[id].exists) ? &threads[id] : NULL;
}

static int count_threads(void)
{
    int count = 0;
    SceUID id;

    pthread_mutex_lock(&lock);
    for (id = 0; id < SDL_arraysize(threads); ++id) {
        count += threads[id].exists ? 1 : 0;
    }
    pthread_mutex_unlock(&lock);
    return count;
}

static void wait_until_dormant(SceUID id)
{
    const FakeThread *thread;
    struct timespec timeout;

    clock_gettime(CLOCK_REALTIME, &timeout);
    timeout.tv_sec += 10;
    pthread_mutex_lock(&lock);
    while ((thread = get_thread(id)) != NULL && !thread->dormant) {
        if (pthread_cond_timedwait(&changed, &lock, &timeout) != 0) {
            printf("deadlock\n");
            fflush(stdout);
            _Exit(1);
        }
    }
    pthread_mutex_unlock(&lock);
}

/* Ends the current thread */
static void end_thread(bool delete_it)
{
    pthread_mutex_lock(&lock);
    threads[current_thread].dormant = true;
    if (delete_it) {
        threads[current_thread].exists = false;
        pthread_detach(pthread_self());
    }
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
}

static void *run_thread(void *data)
{
    FakeThread *thread = (FakeThread *)data;

    current_thread = (SceUID)(thread - threads);
    thread->entry(4, &thread->argument);
    end_thread(false);
    return NULL;
}

#ifdef SDL_THREAD_PSP
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, int stack_size, SceUInt attributes, SceKernelThreadOptParam *option)
#else
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack_size, SceUInt attributes, int cpu_mask, const SceKernelThreadOptParam *option)
#endif
{
    SceUID id, result = -1;

    CHECK(stack_size > 0);
    pthread_mutex_lock(&lock);
    for (id = MAIN_THREAD + 1; id < SDL_arraysize(threads) && result < 0; ++id) {
        if (!threads[id].exists) {
            SDL_zero(threads[id]);
            threads[id].exists = true;
            threads[id].dormant = true;
            threads[id].entry = entry;
            threads[id].priority = priority;
            SDL_strlcpy(threads[id].name, name, sizeof(threads[id].name));
            result = id;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int sceKernelStartThread(SceUID id, SceSize size, void *arguments)
{
    FakeThread *thread;
    int result = -1;

    CHECK_INT(size, 4);
    pthread_mutex_lock(&lock);
    thread = get_thread(id);
    if (thread && thread->dormant) {
        thread->argument = *(void **)arguments;
        thread->dormant = false;
        thread->started = true;
        REQUIRE(pthread_create(&thread->thread, NULL, run_thread, thread) == 0);
        result = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

int sceKernelExitDeleteThread(int status)
{
    end_thread(true);
    pthread_exit(NULL);
    return -1;
}

int sceKernelDeleteThread(SceUID id)
{
    FakeThread *thread;
    int result = -1;

    pthread_mutex_lock(&lock);
    thread = get_thread(id);
    if (thread && thread->dormant) {
        thread->exists = false;
        if (thread->started) {
            pthread_detach(thread->thread);
        }
        result = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

#ifdef SDL_THREAD_PSP
int sceKernelWaitThreadEnd(SceUID id, SceUInt *timeout)
#else
int sceKernelWaitThreadEnd(SceUID id, int *status, SceUInt *timeout)
#endif
{
    CHECK(timeout == NULL);
    wait_until_dormant(id);
    return 0;
}

SceUID sceKernelGetThreadId(void)
{
    return current_thread;
}

int sceKernelChangeThreadPriority(SceUID id, int priority)
{
    return 0;
}

#ifdef SDL_THREAD_PSP
int sceKernelTerminateDeleteThread(SceUID id)
{
    CHECK(!"sceKernelTerminateDeleteThread() was called");
    return -1;
}

int sceKernelReferThreadStatus(SceUID id, SceKernelThreadInfo *info)
#else
int sceKernelGetThreadInfo(SceUID id, SceKernelThreadInfo *info)
#endif
{
    const FakeThread *thread;

    pthread_mutex_lock(&lock);
    thread = get_thread(id);
    info->currentPriority = thread ? thread->priority : 32;
    SDL_strlcpy(info->name, thread ? thread->name : "main", sizeof(info->name));
    pthread_mutex_unlock(&lock);
    return 0;
}

/* The allocations that the threads make, without those that SDL makes once and keeps */

static SDL_malloc_func real_malloc;
static SDL_calloc_func real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func real_free;
static SDL_AtomicInt num_allocations;
static SDL_AtomicInt calloc_failures;

static void *SDLCALL counting_malloc(size_t size)
{
    void *memory = real_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_calloc(size_t count, size_t size)
{
    void *memory;

    if (SDL_GetAtomicInt(&calloc_failures) > 0 && count * size == sizeof(SDL_AtomicInt)) {
        SDL_AddAtomicInt(&calloc_failures, -1);
        return NULL;
    }
    memory = real_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL counting_realloc(void *memory, size_t size)
{
    void *result = real_realloc(memory, size);
    if (result && !memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return result;
}

static void SDLCALL counting_free(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    real_free(memory);
}

static SDL_Semaphore *semaphore;

static int SDLCALL wait_and_finish(void *data)
{
    SDL_WaitSemaphore(semaphore);
    CHECK(SDL_strcmp(SDL_GetCurrentThreadName(), "worker") == 0);
    return 42;
}

static SDL_Thread *create_thread(void)
{
    SDL_Thread *thread = SDL_CreateThread(wait_and_finish, "worker", NULL);

    if (!thread) {
        printf("SDL_CreateThread: %s\n", SDL_GetError());
    }
    REQUIRE(thread != NULL);
    CHECK(SDL_GetThreadID(thread) != SDL_GetCurrentThreadID());
    return thread;
}

static void start_test(void)
{
    SDL_GetMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));
    semaphore = SDL_CreateSemaphore(0);
    REQUIRE(semaphore != NULL);

    SDL_SignalSemaphore(semaphore);
    SDL_WaitThread(create_thread(), NULL);
    CHECK_INT(count_threads(), 0);
}

static void end_test(void)
{
    SDL_DestroySemaphore(semaphore);
    SDL_Quit();
}

static SceUID thread_that_ends = 0;

static void before_detaching_system_thread(void)
{
    if (thread_that_ends) {
        SDL_SignalSemaphore(semaphore);
        wait_until_dormant(thread_that_ends);
    }
}

/* The kernel can only have a limited number of threads, and their stacks need memory. */
static void detached_threads(void)
{
    SDL_Thread *thread;
    SceUID ids[3];
    int i, allocations;

    start_test();
    allocations = SDL_GetAtomicInt(&num_allocations);

    /* These end after they were detached */
    for (i = 0; i < 2 * MAX_THREADS; ++i) {
        thread = create_thread();
        ids[0] = (SceUID)SDL_GetThreadID(thread);
        SDL_DetachThread(thread);
        CHECK_INT(count_threads(), 1);
        SDL_SignalSemaphore(semaphore);
        wait_until_dormant(ids[0]);
        CHECK_INT(count_threads(), 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);

    /* These end while they are being detached */
    for (i = 0; i < 2 * MAX_THREADS; ++i) {
        thread = create_thread();
        thread_that_ends = (SceUID)SDL_GetThreadID(thread);
        SDL_DetachThread(thread);
        thread_that_ends = 0;
        CHECK_INT(count_threads(), 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);

    /* These ended before they are detached */
    for (i = 0; i < 2 * MAX_THREADS; ++i) {
        thread = create_thread();
        SDL_SignalSemaphore(semaphore);
        wait_until_dormant((SceUID)SDL_GetThreadID(thread));
        SDL_DetachThread(thread);
        CHECK_INT(count_threads(), 0);
    }
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);

    /* Several at the same time */
    for (i = 0; i < SDL_arraysize(ids); ++i) {
        thread = create_thread();
        ids[i] = (SceUID)SDL_GetThreadID(thread);
        SDL_DetachThread(thread);
    }
    CHECK_INT(count_threads(), SDL_arraysize(ids));
    for (i = 0; i < SDL_arraysize(ids); ++i) {
        SDL_SignalSemaphore(semaphore);
    }
    for (i = 0; i < SDL_arraysize(ids); ++i) {
        wait_until_dormant(ids[i]);
    }
    CHECK_INT(count_threads(), 0);
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    end_test();
}

static void joined_threads(void)
{
    SDL_Thread *pool[MAX_THREADS];
    int i, allocations, status;

    start_test();
    allocations = SDL_GetAtomicInt(&num_allocations);
    for (i = 0; i < SDL_arraysize(pool); ++i) {
        pool[i] = create_thread();
    }
    CHECK_INT(count_threads(), MAX_THREADS);

    /* No more threads */
    CHECK(SDL_CreateThread(wait_and_finish, "worker", NULL) == NULL);
    CHECK_INT(count_threads(), MAX_THREADS);

    for (i = 0; i < SDL_arraysize(pool); ++i) {
        SDL_SignalSemaphore(semaphore);
    }
    for (i = 0; i < SDL_arraysize(pool); ++i) {
        status = 0;
        SDL_WaitThread(pool[i], &status);
        CHECK_INT(status, 42);
    }
    CHECK_INT(count_threads(), 0);

    /* No memory */
    SDL_SetAtomicInt(&calloc_failures, 1);
    pool[0] = SDL_CreateThread(wait_and_finish, "worker", NULL);
    SDL_SetAtomicInt(&calloc_failures, 0);
    if (pool[0]) {
        SDL_SignalSemaphore(semaphore);
        SDL_WaitThread(pool[0], NULL);
    }
    CHECK_INT(count_threads(), 0);
    CHECK_INT(SDL_GetAtomicInt(&num_allocations), allocations);
    end_test();
}

static const RegressionCase cases[] = {
    { "detached_threads", detached_threads },
    { "joined_threads", joined_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
