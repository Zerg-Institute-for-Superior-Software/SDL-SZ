/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Timers that are added, finished and removed by several threads at the same time. The
   hooks run in the middle of SDL's functions, as if the thread was interrupted there.
   Also the first use of the time by two threads, and delays that don't end while the test
   runs. */

#include "SDL_internal.h"

#include "timer/SDL_timer_c.h"

typedef void (*Hook)(void);

/* Only this thread runs the hooks. Timer callbacks end up in the same functions. */
static SDL_ThreadID hooked_thread;
static Hook after_signal;
static Hook after_unlock;
static Hook before_frequency;

static void RunHook(Hook *hook)
{
    if (SDL_GetCurrentThreadID() == hooked_thread && *hook) {
        const Hook function = *hook;
        *hook = NULL;
        function();
    }
}

static void SignalSemaphoreAndRunHook(SDL_Semaphore *sem)
{
    SDL_SignalSemaphore(sem);
    RunHook(&after_signal);
}

static void UnlockMutexAndRunHook(SDL_Mutex *mutex) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    SDL_UnlockMutex(mutex);
    RunHook(&after_unlock);
}

static Uint64 RunHookAndGetPerformanceFrequency(void)
{
    RunHook(&before_frequency);
    return SDL_GetPerformanceFrequency();
}

#undef SDL_SignalSemaphore
#define SDL_SignalSemaphore SignalSemaphoreAndRunHook
#undef SDL_UnlockMutex
#define SDL_UnlockMutex UnlockMutexAndRunHook
#undef SDL_GetPerformanceFrequency
#define SDL_GetPerformanceFrequency RunHookAndGetPerformanceFrequency

#include "../../../src/timer/SDL_timer.c"

#include "regression.h"

#define TIMEOUT_MS 10000

/* Memory functions that overwrite freed blocks, so that using them shows up without a sanitizer */

#define HEADER_SIZE 16

static void *SDLCALL overwriting_malloc(size_t size)
{
    char *block = (char *)malloc(HEADER_SIZE + size);
    if (!block) {
        return NULL;
    }
    *(size_t *)block = size;
    return block + HEADER_SIZE;
}

static void *SDLCALL overwriting_calloc(size_t count, size_t size)
{
    void *memory = overwriting_malloc(count * size);
    if (memory) {
        memset(memory, 0, count * size);
    }
    return memory;
}

static void SDLCALL overwriting_free(void *memory)
{
    if (memory) {
        char *block = (char *)memory - HEADER_SIZE;
        memset(memory, 0xDD, *(size_t *)block);
        free(block);
    }
}

static void *SDLCALL overwriting_realloc(void *memory, size_t size)
{
    void *new_memory = overwriting_malloc(size);
    if (new_memory && memory) {
        const size_t old_size = *(size_t *)((char *)memory - HEADER_SIZE);
        memcpy(new_memory, memory, SDL_min(old_size, size));
        overwriting_free(memory);
    }
    return new_memory;
}

/* A timer that is called once */
typedef struct
{
    SDL_Semaphore *called;
    SDL_TimerID id;  /* the one that the callback gets */
    bool remove;
} OneShot;

static OneShot first;
static OneShot second;
static SDL_TimerID second_id;

static Uint32 SDLCALL one_shot_callback(void *userdata, SDL_TimerID id, Uint32 interval)
{
    OneShot *timer = (OneShot *)userdata;
    timer->id = id;
    if (timer->remove) {
        SDL_RemoveTimer(id);
    }
    SDL_SignalSemaphore(timer->called);
    return 0;
}

static void start_test(void)
{
    hooked_thread = SDL_GetCurrentThreadID();
    REQUIRE(SDL_SetMemoryFunctions(overwriting_malloc, overwriting_calloc, overwriting_realloc, overwriting_free));
    SDL_zero(first);
    SDL_zero(second);
    first.called = SDL_CreateSemaphore(0);
    second.called = SDL_CreateSemaphore(0);
    REQUIRE(first.called != NULL && second.called != NULL);
    REQUIRE(SDL_InitTimers());
}

static void end_test(void)
{
    SDL_QuitTimers();
    SDL_DestroySemaphore(first.called);
    SDL_DestroySemaphore(second.called);
    SDL_Quit();
}

/* Waits until the memory of a finished timer is available for a new one */
static void wait_for_free_timer(void)
{
    const Uint64 end = SDL_GetTicks() + TIMEOUT_MS;
    bool available = false;

    while (!available) {
        REQUIRE(SDL_GetTicks() < end);
        SDL_SignalSemaphore(SDL_timer_data.sem);
        SDL_Delay(1);
        SDL_LockSpinlock(&SDL_timer_data.lock);
        available = (SDL_timer_data.freelist != NULL);
        SDL_UnlockSpinlock(&SDL_timer_data.lock);
    }
}

static void wait_for_first(void)
{
    REQUIRE(SDL_WaitSemaphoreTimeout(first.called, TIMEOUT_MS));
}

/* What another thread would do */
static void add_second(void)
{
    wait_for_free_timer();
    second_id = SDL_AddTimer(20, one_shot_callback, &second);
}

static void wait_for_first_and_add_second(void)
{
    wait_for_first();
    add_second();
}

static void id_if_callback_removes_timer(void)
{
    SDL_TimerID id;

    start_test();
    first.remove = true;
    after_signal = wait_for_first;
    id = SDL_AddTimer(0, one_shot_callback, &first);
    CHECK(id != 0);
    CHECK_INT(id, first.id);
    end_test();
}

static void id_if_timer_is_reused(void)
{
    SDL_TimerID id;

    start_test();
    after_signal = wait_for_first_and_add_second;
    id = SDL_AddTimer(0, one_shot_callback, &first);
    CHECK(id != 0);
    CHECK_INT(id, first.id);

    CHECK(SDL_WaitSemaphoreTimeout(second.called, TIMEOUT_MS));
    CHECK_INT(second_id, second.id);
    CHECK(second_id != id);
    end_test();
}

/* The memory of the first timer is reused for the second one while it's being removed */
static void remove_finished_timer(void)
{
    SDL_TimerID id;

    start_test();
    id = SDL_AddTimer(0, one_shot_callback, &first);
    CHECK(id != 0);
    wait_for_first();
    wait_for_free_timer();
    after_unlock = add_second;
    CHECK(!SDL_RemoveTimer(id));
    CHECK(second_id != 0 && second_id != id);
    CHECK(SDL_WaitSemaphoreTimeout(second.called, 5000));
    end_test();
}

static void remove_timer_while_another_is_added(void)
{
    SDL_TimerID id;

    start_test();
    id = SDL_AddTimer(500, one_shot_callback, &first);
    CHECK(id != 0);
    after_unlock = add_second;
    CHECK(SDL_RemoveTimer(id));
    CHECK(second_id != 0 && second_id != id);
    CHECK(SDL_WaitSemaphoreTimeout(second.called, 5000));
    CHECK_INT(first.id, 0);
    end_test();
}

typedef struct
{
    void (SDLCALL *function)(Uint64 ns);
    Uint64 ns;
    SDL_AtomicInt returned;
} Delay;

static int SDLCALL run_delay(void *data)
{
    Delay *delay = (Delay *)data;
    delay->function(delay->ns);
    SDL_SetAtomicInt(&delay->returned, 1);
    return 0;
}

/* The threads are still waiting when the test exits */
static void very_long_delays(void)
{
    static Delay delays[] = {
        { SDL_DelayNS, SDL_MAX_SINT64, { 0 } },
        { SDL_DelayNS, (Uint64)SDL_MAX_SINT64 + 1, { 0 } },
        { SDL_DelayNS, SDL_MAX_UINT64, { 0 } },
        { SDL_DelayPrecise, SDL_MAX_SINT64, { 0 } },
        { SDL_DelayPrecise, (Uint64)SDL_MAX_SINT64 + 1, { 0 } },
        { SDL_DelayPrecise, SDL_MAX_UINT64 - 1, { 0 } },
        { SDL_DelayPrecise, SDL_MAX_UINT64, { 0 } },
    };
    static Delay short_delay = { SDL_DelayPrecise, 1000, { 0 } };
    int i;

    for (i = 0; i < SDL_arraysize(delays); ++i) {
        SDL_Thread *thread = SDL_CreateThread(run_delay, NULL, &delays[i]);
        REQUIRE(thread != NULL);
        SDL_DetachThread(thread);
    }
    run_delay(&short_delay);
    SDL_DelayNS(200 * SDL_NS_PER_MS);

    CHECK_INT(SDL_GetAtomicInt(&short_delay.returned), 1);
    for (i = 0; i < SDL_arraysize(delays); ++i) {
        if (SDL_GetAtomicInt(&delays[i].returned)) {
            printf("%s(%llu) returned\n", (delays[i].function == SDL_DelayNS) ? "SDL_DelayNS" : "SDL_DelayPrecise", (unsigned long long)delays[i].ns);
        }
        CHECK_INT(SDL_GetAtomicInt(&delays[i].returned), 0);
    }
}

/* The first use of the time by two threads */
static struct
{
    SDL_Semaphore *interrupted;
    SDL_Semaphore *other_ready;
    SDL_Semaphore *resumed;
    Uint64 before;
    Uint64 after;
} ticks;

static int SDLCALL use_ticks_while_other_starts(void *data)
{
    REQUIRE(SDL_WaitSemaphoreTimeout(ticks.interrupted, TIMEOUT_MS));
    CHECK(SDL_GetTicksNS() < 10 * SDL_NS_PER_SECOND);
    SDL_DelayNS(20 * SDL_NS_PER_MS);
    ticks.before = SDL_GetTicksNS();
    SDL_SignalSemaphore(ticks.other_ready);

    REQUIRE(SDL_WaitSemaphoreTimeout(ticks.resumed, TIMEOUT_MS));
    ticks.after = SDL_GetTicksNS();
    return 0;
}

static void wait_for_other_thread(void)
{
    SDL_SignalSemaphore(ticks.interrupted);
    REQUIRE(SDL_WaitSemaphoreTimeout(ticks.other_ready, TIMEOUT_MS));
}

static void first_ticks_in_two_threads(void)
{
    SDL_Thread *thread;

    ticks.interrupted = SDL_CreateSemaphore(0);
    ticks.other_ready = SDL_CreateSemaphore(0);
    ticks.resumed = SDL_CreateSemaphore(0);
    thread = SDL_CreateThread(use_ticks_while_other_starts, "ticks", NULL);
    REQUIRE(ticks.interrupted && ticks.other_ready && ticks.resumed && thread);

    /* The time was already started for SDL_CreateThread(), unlike for the threads of other libraries */
    SDL_QuitTicks();

    hooked_thread = SDL_GetCurrentThreadID();
    before_frequency = wait_for_other_thread;
    CHECK(SDL_GetTicksNS() >= 20 * SDL_NS_PER_MS);
    REQUIRE(before_frequency == NULL);
    SDL_SignalSemaphore(ticks.resumed);
    SDL_WaitThread(thread, NULL);

    printf("The other thread read %llu ns, then %llu ns\n", (unsigned long long)ticks.before, (unsigned long long)ticks.after);
    CHECK(ticks.before >= 20 * SDL_NS_PER_MS);
    CHECK(ticks.after >= ticks.before);
    CHECK(SDL_GetTicksNS() >= ticks.after);

    SDL_DestroySemaphore(ticks.interrupted);
    SDL_DestroySemaphore(ticks.other_ready);
    SDL_DestroySemaphore(ticks.resumed);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "id_if_callback_removes_timer", id_if_callback_removes_timer },
    { "id_if_timer_is_reused", id_if_timer_is_reused },
    { "remove_finished_timer", remove_finished_timer },
    { "remove_timer_while_another_is_added", remove_timer_while_another_is_added },
    { "very_long_delays", very_long_delays },
    { "first_ticks_in_two_threads", first_ticks_in_two_threads },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
