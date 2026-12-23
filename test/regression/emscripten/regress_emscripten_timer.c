/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The timers for Emscripten, with a fake of the browser's event loop */

#include "SDL_internal.h"

#define SDL_PLATFORM_EMSCRIPTEN 1

#include "timer/SDL_timer.c"

#include "../regression.h"

typedef struct
{
    int id;
    double time;
    void (*callback)(void *);
    void *userdata;
} Timeout;

static Timeout timeouts[16];
static int num_timeouts;
static double now;

int emscripten_set_timeout(void (*cb)(void *user_data), double msecs, void *user_data)
{
    static int last_id = 0;
    Timeout *timeout;

    REQUIRE(num_timeouts < (int)SDL_arraysize(timeouts));
    timeout = &timeouts[num_timeouts++];
    timeout->id = ++last_id;
    timeout->time = now + msecs;
    timeout->callback = cb;
    timeout->userdata = user_data;
    return timeout->id;
}

static void remove_timeout(int i)
{
    --num_timeouts;
    SDL_memmove(&timeouts[i], &timeouts[i + 1], (num_timeouts - i) * sizeof(timeouts[0]));
}

void emscripten_clear_timeout(int id)
{
    int i;

    for (i = 0; i < num_timeouts; ++i) {
        if (timeouts[i].id == id) {
            remove_timeout(i);
            return;
        }
    }
    /* Like in the browser, it's fine if the timeout has expired or never existed */
}

static void run_event_loop(double msecs)
{
    const double end = now + msecs;

    for (;;) {
        Timeout next;
        int i;
        int first = 0;

        for (i = 1; i < num_timeouts; ++i) {
            if (timeouts[i].time < timeouts[first].time) {
                first = i;
            }
        }
        if (num_timeouts == 0 || timeouts[first].time > end) {
            break;
        }
        next = timeouts[first];
        remove_timeout(first);
        now = next.time;
        next.callback(next.userdata);
    }
    now = end;
}

typedef struct
{
    int calls;
    int remove_at;  /* The call in which the timer removes itself */
    int quit_at;    /* The call in which all timers are shut down */
    bool removed;
} TimerTest;

static Uint64 SDLCALL timer_callback_ns(void *userdata, SDL_TimerID timerID, Uint64 interval)
{
    TimerTest *test = (TimerTest *)userdata;

    ++test->calls;
    if (test->calls == test->remove_at) {
        test->removed = SDL_RemoveTimer(timerID);
    }
    if (test->calls == test->quit_at) {
        SDL_QuitTimers();
    }
    return interval;
}

static Uint32 SDLCALL timer_callback(void *userdata, SDL_TimerID timerID, Uint32 interval)
{
    return (Uint32)timer_callback_ns(userdata, timerID, interval);
}

static Uint32 SDLCALL slower_callback(void *userdata, SDL_TimerID timerID, Uint32 interval)
{
    CHECK_INT(interval, 10 << *(int *)userdata);
    ++*(int *)userdata;
    return interval * 2;
}

static void remove_from_callback(void)
{
    TimerTest removed_outside = { 0, 0, 0, false };
    TimerTest removes_itself = { 0, 3, 0, false };
    TimerTest removes_itself_ns = { 0, 2, 0, false };
    TimerTest quits = { 0, 0, 2, false };
    int slower_calls = 0;
    SDL_TimerID timer;

    timer = SDL_AddTimer(10, timer_callback, &removed_outside);
    REQUIRE(timer != 0);
    run_event_loop(45);
    CHECK_INT(removed_outside.calls, 4);
    CHECK_INT(num_timeouts, 1);
    CHECK(SDL_RemoveTimer(timer));
    CHECK_INT(num_timeouts, 0);

    /* The callback can change the interval: this one runs after 10, 30, 70 and 150 ms */
    timer = SDL_AddTimer(10, slower_callback, &slower_calls);
    REQUIRE(timer != 0);
    run_event_loop(149);
    CHECK_INT(slower_calls, 3);
    run_event_loop(1);
    CHECK_INT(slower_calls, 4);
    CHECK(SDL_RemoveTimer(timer));

    REQUIRE(SDL_AddTimer(10, timer_callback, &removes_itself) != 0);
    run_event_loop(35);
    CHECK_INT(removes_itself.calls, 3);
    CHECK(removes_itself.removed);
    CHECK_INT(num_timeouts, 0);
    num_timeouts = 0;

    REQUIRE(SDL_AddTimerNS(SDL_MS_TO_NS(10), timer_callback_ns, &removes_itself_ns) != 0);
    run_event_loop(25);
    CHECK_INT(removes_itself_ns.calls, 2);
    CHECK(removes_itself_ns.removed);
    CHECK_INT(num_timeouts, 0);
    num_timeouts = 0;

    REQUIRE(SDL_AddTimer(10, timer_callback, &quits) != 0);
    run_event_loop(25);
    CHECK_INT(quits.calls, 2);
    CHECK_INT(num_timeouts, 0);
    num_timeouts = 0;

    SDL_QuitTimers();
}

static int num_allocations;

static void *SDLCALL counting_malloc(size_t size)
{
    void *mem = malloc(size);
    num_allocations += (mem != NULL);
    return mem;
}

static void *SDLCALL counting_calloc(size_t nmemb, size_t size)
{
    void *mem = calloc(nmemb, size);
    num_allocations += (mem != NULL);
    return mem;
}

static void *SDLCALL counting_realloc(void *mem, size_t size)
{
    void *new_mem = realloc(mem, size);
    num_allocations += (!mem && new_mem);
    return new_mem;
}

static void SDLCALL counting_free(void *mem)
{
    num_allocations -= (mem != NULL);
    free(mem);
}

static Uint32 SDLCALL one_shot_callback(void *userdata, SDL_TimerID timerID, Uint32 interval)
{
    ++*(int *)userdata;
    return 0;
}

static void finished_timer(void)
{
    TimerTest periodic = { 0, 0, 0, false };
    SDL_TimerID periodic_timer;
    SDL_TimerID timer;
    int calls = 0;
    int before;
    int i;

    REQUIRE(SDL_SetMemoryFunctions(counting_malloc, counting_calloc, counting_realloc, counting_free));

    periodic_timer = SDL_AddTimer(10, timer_callback, &periodic);
    timer = SDL_AddTimer(5, one_shot_callback, &calls);
    REQUIRE(periodic_timer != 0 && timer != 0);
    run_event_loop(25);
    CHECK_INT(calls, 1);
    CHECK_INT(periodic.calls, 2);
    CHECK(!SDL_RemoveTimer(timer));

    before = num_allocations;
    for (i = 0; i < 100; ++i) {
        REQUIRE(SDL_AddTimer(5, one_shot_callback, &calls) != 0);
        run_event_loop(5);
    }
    CHECK_INT(calls, 101);
    CHECK_INT(num_allocations - before, 0);

    /* The other timer isn't affected */
    CHECK_INT(periodic.calls, 52);
    CHECK(SDL_RemoveTimer(periodic_timer));
    CHECK_INT(num_timeouts, 0);

    SDL_QuitTimers();
}

static const RegressionCase cases[] = {
    { "remove_from_callback", remove_from_callback },
    { "finished_timer", finished_timer },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
