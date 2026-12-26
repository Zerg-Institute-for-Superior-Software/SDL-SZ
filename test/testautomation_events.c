/**
 * Events test suite
 */
#include <stddef.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_test.h>
#include "testautomation_suites.h"

/* ================= Test Case Implementation ================== */

/* Fixture */

static void SDLCALL eventsSetUp(void **arg)
{
    bool ret = SDL_InitSubSystem(SDL_INIT_EVENTS);

    (void)arg;
    SDLTest_AssertPass("Call to SDL_InitSubSystem(SDL_INIT_EVENTS)");
    SDLTest_AssertCheck(ret == true, "Check result from SDL_InitSubSystem(SDL_INIT_EVENTS) (%s)", ret ? "" : SDL_GetError());
    if (!ret) {
        SDLTest_LogError("%s", SDL_GetError());
    }
}

static void SDLCALL eventsTearDown(void *arg)
{
    (void)arg;
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDLTest_AssertPass("Call to SDL_QuitSubSystem(SDL_INIT_EVENTS)");
}

/* Test case functions */

/* Flag indicating if the userdata should be checked */
static int g_userdataCheck = 0;

/* Userdata value to check */
static int g_userdataValue = 0;

/* Flag indicating that the filter was called */
static int g_eventFilterCalled = 0;

/* Userdata values for event */
static int g_userdataValue1 = 1;
static int g_userdataValue2 = 2;

#define MAX_ITERATIONS 100

/* Event filter that sets some flags and optionally checks userdata */
static bool SDLCALL events_sampleNullEventFilter(void *userdata, SDL_Event *event)
{
    g_eventFilterCalled = 1;

    if (g_userdataCheck != 0) {
        SDLTest_AssertCheck(userdata != NULL, "Check userdata pointer, expected: non-NULL, got: %s", (userdata != NULL) ? "non-NULL" : "NULL");
        if (userdata != NULL) {
            SDLTest_AssertCheck(*(int *)userdata == g_userdataValue, "Check userdata value, expected: %i, got: %i", g_userdataValue, *(int *)userdata);
        }
    }

    return true;
}

/**
 * Test pumping and peeking events.
 *
 * \sa SDL_PumpEvents
 * \sa SDL_PollEvent
 */
static int SDLCALL events_pushPumpAndPollUserevent(void *arg)
{
    SDL_Event event_in;
    SDL_Event event_out;
    int result;
    int i;
    Sint32 ref_code = SDLTest_RandomSint32();
    SDL_Window *event_window;

    /* Flush all events */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDLTest_AssertCheck(!SDL_HasEvents(SDL_EVENT_USER, SDL_EVENT_USER), "Check SDL_HasEvents returns false");

    /* Create user event */
    event_in.type = SDL_EVENT_USER;
    event_in.user.windowID = 0;
    event_in.common.timestamp = 0;
    event_in.user.code = ref_code;
    event_in.user.data1 = (void *)&g_userdataValue1;
    event_in.user.data2 = (void *)&g_userdataValue2;

    /* Push a user event onto the queue and force queue update */
    SDL_PushEvent(&event_in);
    SDLTest_AssertPass("Call to SDL_PushEvent()");
    SDL_PumpEvents();
    SDLTest_AssertPass("Call to SDL_PumpEvents()");

    SDLTest_AssertCheck(SDL_HasEvents(SDL_EVENT_USER, SDL_EVENT_USER), "Check SDL_HasEvents returns true");

    /* Poll until we get a user event. */
    for (i = 0; i < MAX_ITERATIONS; i++) {
        result = SDL_PollEvent(&event_out);
        SDLTest_AssertPass("Call to SDL_PollEvent()");
        SDLTest_AssertCheck(result == 1, "Check result from SDL_PollEvent, expected: 1, got: %d", result);
        if (!result) {
            break;
        }
        if (event_out.type == SDL_EVENT_USER) {
            break;
        }
    }
    SDLTest_AssertCheck(i < MAX_ITERATIONS, "Check the user event is seen in less then %d polls, got %d poll", MAX_ITERATIONS, i + 1);

    SDLTest_AssertCheck(SDL_EVENT_USER == event_out.type, "Check event type is SDL_EVENT_USER, expected: 0x%x, got: 0x%" SDL_PRIx32, (unsigned int)SDL_EVENT_USER, event_out.type);
    SDLTest_AssertCheck(ref_code == event_out.user.code, "Check SDL_Event.user.code, expected: 0x%" SDL_PRIx32 ", got: 0x%" SDL_PRIx32 , (Uint32)ref_code, (Uint32)event_out.user.code);
    SDLTest_AssertCheck(0 == event_out.user.windowID, "Check SDL_Event.user.windowID, expected: NULL , got: %" SDL_PRIu32, event_out.user.windowID);
    SDLTest_AssertCheck((void *)&g_userdataValue1 == event_out.user.data1, "Check SDL_Event.user.data1, expected: %p, got: %p", &g_userdataValue1, event_out.user.data1);
    SDLTest_AssertCheck((void *)&g_userdataValue2 == event_out.user.data2, "Check SDL_Event.user.data2, expected: %p, got: %p", &g_userdataValue2, event_out.user.data2);
    event_window = SDL_GetWindowFromEvent(&event_out);
    SDLTest_AssertCheck(NULL == SDL_GetWindowFromEvent(&event_out), "Check SDL_GetWindowFromEvent returns the window id from a user event, expected: NULL, got: %p", event_window);

    /* Need to finish getting all events and sentinel, otherwise other tests that rely on event are in bad state */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/**
 * Adds and deletes an event watch function with NULL userdata
 *
 * \sa SDL_AddEventWatch
 * \sa SDL_RemoveEventWatch
 *
 */
static int SDLCALL events_addDelEventWatch(void *arg)
{
    SDL_Event event;

    /* Create user event */
    event.type = SDL_EVENT_USER;
    event.common.timestamp = 0;
    event.user.code = SDLTest_RandomSint32();
    event.user.data1 = (void *)&g_userdataValue1;
    event.user.data2 = (void *)&g_userdataValue2;

    /* Disable userdata check */
    g_userdataCheck = 0;

    /* Reset event filter call tracker */
    g_eventFilterCalled = 0;

    /* Add watch */
    SDL_AddEventWatch(events_sampleNullEventFilter, NULL);
    SDLTest_AssertPass("Call to SDL_AddEventWatch()");

    /* Push a user event onto the queue and force queue update */
    SDL_PushEvent(&event);
    SDLTest_AssertPass("Call to SDL_PushEvent()");
    SDL_PumpEvents();
    SDLTest_AssertPass("Call to SDL_PumpEvents()");
    SDLTest_AssertCheck(g_eventFilterCalled == 1, "Check that event filter was called");

    /* Delete watch */
    SDL_RemoveEventWatch(events_sampleNullEventFilter, NULL);
    SDLTest_AssertPass("Call to SDL_RemoveEventWatch()");

    /* Push a user event onto the queue and force queue update */
    g_eventFilterCalled = 0;
    SDL_PushEvent(&event);
    SDLTest_AssertPass("Call to SDL_PushEvent()");
    SDL_PumpEvents();
    SDLTest_AssertPass("Call to SDL_PumpEvents()");
    SDLTest_AssertCheck(g_eventFilterCalled == 0, "Check that event filter was NOT called");

    return TEST_COMPLETED;
}

/**
 * Adds and deletes an event watch function with userdata
 *
 * \sa SDL_AddEventWatch
 * \sa SDL_RemoveEventWatch
 *
 */
static int SDLCALL events_addDelEventWatchWithUserdata(void *arg)
{
    SDL_Event event;

    /* Create user event */
    event.type = SDL_EVENT_USER;
    event.common.timestamp = 0;
    event.user.code = SDLTest_RandomSint32();
    event.user.data1 = (void *)&g_userdataValue1;
    event.user.data2 = (void *)&g_userdataValue2;

    /* Enable userdata check and set a value to check */
    g_userdataCheck = 1;
    g_userdataValue = SDLTest_RandomIntegerInRange(-1024, 1024);

    /* Reset event filter call tracker */
    g_eventFilterCalled = 0;

    /* Add watch */
    SDL_AddEventWatch(events_sampleNullEventFilter, (void *)&g_userdataValue);
    SDLTest_AssertPass("Call to SDL_AddEventWatch()");

    /* Push a user event onto the queue and force queue update */
    SDL_PushEvent(&event);
    SDLTest_AssertPass("Call to SDL_PushEvent()");
    SDL_PumpEvents();
    SDLTest_AssertPass("Call to SDL_PumpEvents()");
    SDLTest_AssertCheck(g_eventFilterCalled == 1, "Check that event filter was called");

    /* Delete watch */
    SDL_RemoveEventWatch(events_sampleNullEventFilter, (void *)&g_userdataValue);
    SDLTest_AssertPass("Call to SDL_RemoveEventWatch()");

    /* Push a user event onto the queue and force queue update */
    g_eventFilterCalled = 0;
    SDL_PushEvent(&event);
    SDLTest_AssertPass("Call to SDL_PushEvent()");
    SDL_PumpEvents();
    SDLTest_AssertPass("Call to SDL_PumpEvents()");
    SDLTest_AssertCheck(g_eventFilterCalled == 0, "Check that event filter was NOT called");

    return TEST_COMPLETED;
}

/* Codes of the user events for the tests that change event watches while an event is dispatched */
#define WATCH_TEST_EVENT 1
#define WATCH_TEST_NESTED_EVENT 2

typedef struct WatchCounter
{
    int events;
    int nested_events;
} WatchCounter;

static bool SDLCALL events_countingWatch(void *userdata, SDL_Event *event)
{
    WatchCounter *counter = (WatchCounter *)userdata;

    if (event->type == SDL_EVENT_USER) {
        if (event->user.code == WATCH_TEST_EVENT) {
            ++counter->events;
        } else if (event->user.code == WATCH_TEST_NESTED_EVENT) {
            ++counter->nested_events;
        }
    }
    return true;
}

static void events_pushWatchTestEvent(Sint32 code)
{
    SDL_Event event;

    SDL_zero(event);
    event.type = SDL_EVENT_USER;
    event.user.code = code;
    SDL_PushEvent(&event);
}

/* Pushes another event, and then removes the other event watches */
static bool SDLCALL events_pushAndRemoveOthers(void *userdata, SDL_Event *event)
{
    WatchCounter *counters = (WatchCounter *)userdata;
    int i;

    if (event->type == SDL_EVENT_USER && event->user.code == WATCH_TEST_EVENT) {
        events_pushWatchTestEvent(WATCH_TEST_NESTED_EVENT);
        for (i = 0; i < 3; ++i) {
            SDL_RemoveEventWatch(events_countingWatch, &counters[i]);
        }
    }
    return true;
}

/* Removes itself, and then pushes another event */
static bool SDLCALL events_removeSelfAndPush(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER && event->user.code == WATCH_TEST_EVENT) {
        SDL_RemoveEventWatch(events_removeSelfAndPush, userdata);
        events_pushWatchTestEvent(WATCH_TEST_NESTED_EVENT);
    }
    return true;
}

/**
 * Removes event watches in an event watch that also pushes an event
 *
 * \sa SDL_AddEventWatch
 * \sa SDL_RemoveEventWatch
 *
 */
static int SDLCALL events_removeEventWatchNested(void *arg)
{
    WatchCounter counters[3];
    int i;

    /* The other watches are removed after the nested event was dispatched */
    SDL_zeroa(counters);
    SDL_AddEventWatch(events_pushAndRemoveOthers, counters);
    for (i = 0; i < 3; ++i) {
        SDL_AddEventWatch(events_countingWatch, &counters[i]);
    }
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    SDL_RemoveEventWatch(events_pushAndRemoveOthers, counters);
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    for (i = 0; i < 3; ++i) {
        SDLTest_AssertCheck(counters[i].nested_events == 1, "Check calls of watch %d before it was removed, expected: 1, got: %d", i, counters[i].nested_events);
        SDLTest_AssertCheck(counters[i].events == 0, "Check calls of watch %d after it was removed, expected: 0, got: %d", i, counters[i].events);
    }

    /* A watch is removed before the nested event is dispatched, the others have to see both events */
    SDL_zeroa(counters);
    SDL_AddEventWatch(events_removeSelfAndPush, NULL);
    for (i = 0; i < 3; ++i) {
        SDL_AddEventWatch(events_countingWatch, &counters[i]);
    }
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    for (i = 0; i < 3; ++i) {
        SDL_RemoveEventWatch(events_countingWatch, &counters[i]);
        SDLTest_AssertCheck(counters[i].events == 1, "Check calls of watch %d for the event, expected: 1, got: %d", i, counters[i].events);
        SDLTest_AssertCheck(counters[i].nested_events == 1, "Check calls of watch %d for the nested event, expected: 1, got: %d", i, counters[i].nested_events);
    }

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/**
 * Runs callbacks on the main thread.
 *
 * \sa SDL_IsMainThread
 * \sa SDL_RunOnMainThread
 *
 */

typedef struct IncrementCounterData_t
{
    Uint32 delay;
    int counter;
} IncrementCounterData_t;

static void SDLCALL IncrementCounter(void *userdata)
{
    IncrementCounterData_t *data = (IncrementCounterData_t *)userdata;
    ++data->counter;
}

#ifndef SDL_PLATFORM_EMSCRIPTEN /* Emscripten doesn't have threads */
static int SDLCALL IncrementCounterThread(void *userdata)
{
    IncrementCounterData_t *data = (IncrementCounterData_t *)userdata;
    SDL_Event event;

    SDL_assert(!SDL_IsMainThread());
    SDL_zero(event);

    if (data->delay > 0) {
        SDL_Delay(data->delay);
    }

    if (!SDL_RunOnMainThread(IncrementCounter, userdata, false)) {
        SDLTest_LogError("Couldn't run IncrementCounter asynchronously on main thread: %s", SDL_GetError());
    }
    if (!SDL_RunOnMainThread(IncrementCounter, userdata, true)) {
        SDLTest_LogError("Couldn't run IncrementCounter synchronously on main thread: %s", SDL_GetError());
    }

    /* Send an event to unblock the main thread, which is waiting in SDL_WaitEvent() */
    event.type = SDL_EVENT_USER;
    SDL_PushEvent(&event);

    return 0;
}
#endif /* !SDL_PLATFORM_EMSCRIPTEN */

static int SDLCALL events_mainThreadCallbacks(void *arg)
{
    IncrementCounterData_t data = { 0, 0 };

    /* Make sure we're on the main thread */
    SDLTest_AssertCheck(SDL_IsMainThread(), "Verify we're on the main thread");

    SDL_RunOnMainThread(IncrementCounter, &data, true);
    SDLTest_AssertCheck(data.counter == 1, "Incremented counter on main thread, expected 1, got %d", data.counter);

#ifndef SDL_PLATFORM_EMSCRIPTEN /* Emscripten doesn't have threads */
    {
        SDL_Window *window;
        SDL_Thread *thread;
        SDL_Event event;

        window = SDL_CreateWindow("test", 0, 0, SDL_WINDOW_HIDDEN);
        SDLTest_AssertCheck(window != NULL, "Create window, expected non-NULL, got %p", window);

        /* Flush any pending events */
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        /* Increment the counter on a thread, waiting for both calls to be queued */
        thread = SDL_CreateThread(IncrementCounterThread, NULL, &data);
        SDLTest_AssertCheck(thread != NULL, "Create counter thread");

        /* Wait for both increment calls to be queued up */
        SDL_Delay(100);

        /* Run the main callbacks */
        SDL_WaitEvent(&event);
        SDLTest_AssertCheck(event.type == SDL_EVENT_USER, "Expected user event (0x%.4x), got 0x%.4x", (unsigned int)SDL_EVENT_USER, (unsigned int)event.type);
        SDL_WaitThread(thread, NULL);
        SDLTest_AssertCheck(data.counter == 3, "Incremented counter on main thread, expected 3, got %d", data.counter);

        /* Flush events again, as the previous SDL_WaitEvent() call may have pumped OS events and added them to the queue */
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        /* Try again, but this time delay the calls until we've started waiting for events */
        data.delay = 100;
        thread = SDL_CreateThread(IncrementCounterThread, NULL, &data);
        SDLTest_AssertCheck(thread != NULL, "Create counter thread");

        /* Run the main callbacks */
        SDL_WaitEvent(&event);
        SDLTest_AssertCheck(event.type == SDL_EVENT_USER, "Expected user event (0x%.4x), got 0x%.4x", (unsigned int)SDL_EVENT_USER, (unsigned int)event.type);
        SDL_WaitThread(thread, NULL);
        SDLTest_AssertCheck(data.counter == 5, "Incremented counter on main thread, expected 5, got %d", data.counter);

        SDL_DestroyWindow(window);
    }
#endif /* !SDL_PLATFORM_EMSCRIPTEN */

    return TEST_COMPLETED;
}

/* Removes the first and the last of three event watches */
static bool SDLCALL events_removeWatchesFilter(void *userdata, SDL_Event *event)
{
    WatchCounter *counters = (WatchCounter *)userdata;

    if (event->type == SDL_EVENT_USER && event->user.code == WATCH_TEST_EVENT) {
        SDL_RemoveEventWatch(events_countingWatch, &counters[0]);
        SDL_RemoveEventWatch(events_countingWatch, &counters[2]);
    }
    return true;
}

/**
 * Removes event watches in the event filter
 *
 * \sa SDL_SetEventFilter
 * \sa SDL_RemoveEventWatch
 *
 */
static int SDLCALL events_removeEventWatchInFilter(void *arg)
{
    WatchCounter counters[3];
    SDL_EventFilter old_filter;
    void *old_userdata;
    int i;

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_zeroa(counters);
    for (i = 0; i < 3; ++i) {
        SDL_AddEventWatch(events_countingWatch, &counters[i]);
    }
    SDL_GetEventFilter(&old_filter, &old_userdata);
    SDL_SetEventFilter(events_removeWatchesFilter, counters);
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    SDL_SetEventFilter(old_filter, old_userdata);

    SDLTest_AssertCheck(counters[0].events == 0, "Check calls of the first watch after it was removed, expected: 0, got: %d", counters[0].events);
    SDLTest_AssertCheck(counters[1].events == 1, "Check calls of the watch that was not removed, expected: 1, got: %d", counters[1].events);
    SDLTest_AssertCheck(counters[2].events == 0, "Check calls of the last watch after it was removed, expected: 0, got: %d", counters[2].events);

    SDL_RemoveEventWatch(events_countingWatch, &counters[1]);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/* Removes an event watch, adds it again and removes it for good */
static bool SDLCALL events_readdWatch(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER && event->user.code == WATCH_TEST_EVENT) {
        SDL_RemoveEventWatch(events_countingWatch, userdata);
        SDL_AddEventWatch(events_countingWatch, userdata);
        SDL_RemoveEventWatch(events_countingWatch, userdata);
    }
    return true;
}

/**
 * Removes an event watch in another one after it was removed and added again
 *
 * \sa SDL_AddEventWatch
 * \sa SDL_RemoveEventWatch
 *
 */
static int SDLCALL events_readdEventWatchInWatch(void *arg)
{
    WatchCounter counter;

    SDL_zero(counter);
    SDL_AddEventWatch(events_readdWatch, &counter);
    SDL_AddEventWatch(events_countingWatch, &counter);
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    SDL_RemoveEventWatch(events_readdWatch, &counter);

    /* Only the last removal counts, for the event that was being dispatched and for later ones */
    events_pushWatchTestEvent(WATCH_TEST_EVENT);
    SDLTest_AssertCheck(counter.events == 0, "Check calls of the watch after it was removed, expected: 0, got: %d", counter.events);

    /* This does nothing, unless the watch is still there */
    SDL_RemoveEventWatch(events_countingWatch, &counter);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/**
 * Checks that the end of a poll cycle does not count as an event
 *
 * \sa SDL_HasEvent
 * \sa SDL_HasEvents
 *
 */
static int SDLCALL events_hasEventsAfterWait(void *arg)
{
    SDL_Event event;
    int count;
    bool result;

    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_zero(event);
    event.type = SDL_EVENT_USER;
    SDL_PushEvent(&event);
    result = SDL_WaitEvent(&event);
    SDLTest_AssertCheck(result && event.type == SDL_EVENT_USER, "Check that SDL_WaitEvent() returns the user event");

    /* SDL_WaitEvent() may have got other events, but leave what SDL uses internally in the queue */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_POLL_SENTINEL - 1);
    SDL_FlushEvents(SDL_EVENT_POLL_SENTINEL + 1, SDL_EVENT_LAST);

    count = SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDLTest_AssertCheck(count == 0, "Check number of events in the queue, expected: 0, got: %d", count);
    result = SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDLTest_AssertCheck(!result, "Check SDL_HasEvents() for an empty queue, expected: false, got: %s", result ? "true" : "false");

    event.type = SDL_EVENT_USER;
    SDL_PushEvent(&event);
    result = SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDLTest_AssertCheck(result, "Check SDL_HasEvents() for a queue with a user event, expected: true, got: %s", result ? "true" : "false");
    result = SDL_HasEvent(SDL_EVENT_USER);
    SDLTest_AssertCheck(result, "Check SDL_HasEvent(SDL_EVENT_USER), expected: true, got: %s", result ? "true" : "false");

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/**
 * Registers more user events than there are left. This must not use up the ones that are left.
 *
 * \sa SDL_RegisterEvents
 *
 */
static int SDLCALL events_registerTooManyEvents(void *arg)
{
    const Uint32 first = SDL_RegisterEvents(1);
    Uint32 result;
    int too_many[3];
    int i;

    SDLTest_AssertCheck(first >= SDL_EVENT_USER && first < SDL_EVENT_LAST, "Check result of SDL_RegisterEvents(1), expected: a user event, got: 0x%" SDL_PRIx32, first);
    if (first < SDL_EVENT_USER || first >= SDL_EVENT_LAST) {
        return TEST_ABORTED;
    }

    too_many[0] = (int)(SDL_EVENT_LAST - first) + 1;
    too_many[1] = SDL_EVENT_LAST - SDL_EVENT_USER + 2;
    too_many[2] = SDL_MAX_SINT32;
    for (i = 0; i < SDL_arraysize(too_many); ++i) {
        result = SDL_RegisterEvents(too_many[i]);
        SDLTest_AssertCheck(result == 0, "Check result of SDL_RegisterEvents(%d), expected: 0, got: 0x%" SDL_PRIx32, too_many[i], result);
    }

    result = SDL_RegisterEvents(1);
    SDLTest_AssertCheck(result == first + 1, "Check result of SDL_RegisterEvents(1) after that, expected: 0x%" SDL_PRIx32 ", got: 0x%" SDL_PRIx32, first + 1, result);

    return TEST_COMPLETED;
}

#ifndef SDL_PLATFORM_EMSCRIPTEN /* Emscripten doesn't have threads */

typedef struct EventToggler
{
    SDL_AtomicInt *num_ready;
    Uint32 type;
    int mistakes;
} EventToggler;

/* Changes the state of an event type that no other thread changes */
static int SDLCALL events_toggleEventThread(void *userdata)
{
    EventToggler *toggler = (EventToggler *)userdata;
    int i;

    SDL_AddAtomicInt(toggler->num_ready, 1);
    while (SDL_GetAtomicInt(toggler->num_ready) < 2) {
        SDL_CPUPauseInstruction();
    }

    for (i = 0; i < 300000; ++i) {
        const bool enabled = (i & 1) != 0;
        SDL_SetEventEnabled(toggler->type, enabled);
        if (SDL_EventEnabled(toggler->type) != enabled) {
            ++toggler->mistakes;
        }
    }
    return 0;
}

#endif /* !SDL_PLATFORM_EMSCRIPTEN */

/**
 * Enables and disables different events in two threads
 *
 * \sa SDL_SetEventEnabled
 * \sa SDL_EventEnabled
 *
 */
static int SDLCALL events_setEventEnabledThreads(void *arg)
{
#ifdef SDL_PLATFORM_EMSCRIPTEN
    return TEST_SKIPPED;
#else
    const Uint32 first = SDL_RegisterEvents(2);
    SDL_AtomicInt num_ready;
    EventToggler togglers[2];
    SDL_Thread *thread;
    int i;

    SDLTest_AssertCheck(first != 0, "Check result of SDL_RegisterEvents(2), expected: a user event, got: 0x%" SDL_PRIx32, first);
    if (!first) {
        return TEST_ABORTED;
    }

    SDL_SetAtomicInt(&num_ready, 0);
    for (i = 0; i < 2; ++i) {
        togglers[i].num_ready = &num_ready;
        togglers[i].type = first + i;
        togglers[i].mistakes = 0;
    }
    thread = SDL_CreateThread(events_toggleEventThread, "toggler", &togglers[0]);
    SDLTest_AssertCheck(thread != NULL, "Create thread, expected non-NULL, got %p", (void *)thread);
    if (!thread) {
        return TEST_ABORTED;
    }
    events_toggleEventThread(&togglers[1]);
    SDL_WaitThread(thread, NULL);

    for (i = 0; i < 2; ++i) {
        SDLTest_AssertCheck(togglers[i].mistakes == 0, "Check how often event 0x%" SDL_PRIx32 " did not have the state that was set, expected: 0, got: %d", togglers[i].type, togglers[i].mistakes);
        SDLTest_AssertCheck(SDL_EventEnabled(togglers[i].type), "Check that event 0x%" SDL_PRIx32 " is enabled at the end", togglers[i].type);
    }

    return TEST_COMPLETED;
#endif
}

/* Gets the description of an event with a large buffer, and checks that the result is right for smaller ones */
static void events_describe(const SDL_Event *event, char *description, int size)
{
    char *part = (char *)SDL_malloc(size);
    int needed;
    int result;
    int length;
    int i;

    SDL_memset(description, 'x', size);
    needed = SDL_GetEventDescription(event, description, size);
    length = (int)SDL_strnlen(description, size);
    SDLTest_AssertCheck(needed == length, "Check result of SDL_GetEventDescription(), expected: %d, got: %d", length, needed);

    result = SDL_GetEventDescription(event, NULL, 0);
    SDLTest_AssertCheck(result == length, "Check result without a buffer, expected: %d, got: %d", length, result);

    SDLTest_AssertCheck(part != NULL, "Check allocation, expected non-NULL, got %p", (void *)part);
    if (part && needed == length) {
        for (i = 1; i <= length + 1; ++i) {
            SDL_memset(part, 'x', size);
            result = SDL_GetEventDescription(event, part, i);
            if (result != length || (int)SDL_strnlen(part, size) != i - 1 || SDL_strncmp(part, description, i - 1) != 0 || part[i] != 'x') {
                break;
            }
        }
        SDLTest_AssertCheck(i == length + 2, "Check that the description is right for all smaller buffers, expected: %d, got: %d", length + 1, i - 1);
    }
    SDL_free(part);
}

/**
 * Describes events in buffers of all sizes
 *
 * \sa SDL_GetEventDescription
 *
 */
static int SDLCALL events_getEventDescription(void *arg)
{
    char description[1024];
    char path[300];
    char value[16];
    SDL_Event event;
    size_t length;
    int i;

    /* Every value of a sensor has to be there */
    SDL_zero(event);
    event.type = SDL_EVENT_SENSOR_UPDATE;
    event.sensor.timestamp = SDL_MAX_UINT64;
    event.sensor.which = 1;
    for (i = 0; i < SDL_arraysize(event.sensor.data); ++i) {
        event.sensor.data[i] = 1001.5f + (float)i;
    }
    events_describe(&event, description, sizeof(description));
    for (i = 0; i < SDL_arraysize(event.sensor.data); ++i) {
        SDL_snprintf(value, sizeof(value), "%d.5", 1001 + i);
        SDLTest_AssertCheck(SDL_strstr(description, value) != NULL, "Check for value %s in '%s'", value, description);
    }
    length = SDL_strlen(description);
    SDLTest_AssertCheck(length > 0 && description[length - 1] == ')', "Check for ')' at the end of '%s'", description);

    /* A long file name, and what comes after it */
    SDL_memset(path, 'a', sizeof(path) - 1);
    path[sizeof(path) - 2] = 'z';
    path[sizeof(path) - 1] = '\0';
    SDL_zero(event);
    event.type = SDL_EVENT_DROP_FILE;
    event.drop.timestamp = 1;
    event.drop.x = 1234.5f;
    event.drop.data = path;
    events_describe(&event, description, sizeof(description));
    SDLTest_AssertCheck(SDL_strstr(description, path) != NULL, "Check for the file name in '%s'", description);
    SDLTest_AssertCheck(SDL_strstr(description, "1234.5") != NULL, "Check for the position in '%s'", description);
    length = SDL_strlen(description);
    SDLTest_AssertCheck(length > 0 && description[length - 1] == ')', "Check for ')' at the end of '%s'", description);

    /* A user event, an event without details and one without a name */
    SDL_zero(event);
    event.type = SDL_EVENT_USER + 12;
    event.user.code = 4321;
    events_describe(&event, description, sizeof(description));
    SDLTest_AssertCheck(SDL_strncmp(description, "SDL_EVENT_USER+12 ", 18) == 0, "Check for the name in '%s'", description);
    SDLTest_AssertCheck(SDL_strstr(description, "4321") != NULL, "Check for the code in '%s'", description);

    SDL_zero(event);
    event.type = SDL_EVENT_LOW_MEMORY;
    events_describe(&event, description, sizeof(description));
    SDLTest_AssertCheck(SDL_strcmp(description, "SDL_EVENT_LOW_MEMORY") == 0, "Check description, expected: 'SDL_EVENT_LOW_MEMORY', got: '%s'", description);

    event.type = SDL_EVENT_POLL_SENTINEL;
    events_describe(&event, description, sizeof(description));
    SDLTest_AssertCheck(description[0] == '\0', "Check description of an internal event, expected: '', got: '%s'", description);

    /* The buffer may be NULL, whatever the size is */
    event.type = SDL_EVENT_QUIT;
    i = SDL_GetEventDescription(&event, NULL, sizeof(description));
    SDLTest_AssertCheck(i == SDL_GetEventDescription(&event, NULL, 0), "Check result for no buffer with a size, got: %d", i);

    return TEST_COMPLETED;
}

#define EVENT_WITH_WINDOW(type, structure) { type, #type, offsetof(structure, windowID) }

/**
 * Gets the window of every kind of event that has one
 *
 * \sa SDL_GetWindowFromEvent
 *
 */
static int SDLCALL events_getWindowFromEvent(void *arg)
{
    static const struct
    {
        Uint32 type;
        const char *name;
        size_t offset;
    } types[] = {
        EVENT_WITH_WINDOW(SDL_EVENT_WINDOW_SHOWN, SDL_WindowEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_KEY_DOWN, SDL_KeyboardEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_KEY_UP, SDL_KeyboardEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_TEXT_EDITING, SDL_TextEditingEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_TEXT_EDITING_CANDIDATES, SDL_TextEditingCandidatesEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_TEXT_INPUT, SDL_TextInputEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_MOUSE_MOTION, SDL_MouseMotionEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_MouseButtonEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_MOUSE_BUTTON_UP, SDL_MouseButtonEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_MOUSE_WHEEL, SDL_MouseWheelEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_RENDER_TARGETS_RESET, SDL_RenderEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_RENDER_DEVICE_RESET, SDL_RenderEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_RENDER_DEVICE_LOST, SDL_RenderEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_FINGER_DOWN, SDL_TouchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_FINGER_UP, SDL_TouchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_FINGER_MOTION, SDL_TouchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_FINGER_CANCELED, SDL_TouchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PINCH_BEGIN, SDL_PinchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PINCH_UPDATE, SDL_PinchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PINCH_END, SDL_PinchFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_HOLD_BEGIN, SDL_HoldFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_HOLD_END, SDL_HoldFingerEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_PROXIMITY_IN, SDL_PenProximityEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_PROXIMITY_OUT, SDL_PenProximityEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_MOTION, SDL_PenMotionEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_DOWN, SDL_PenTouchEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_UP, SDL_PenTouchEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_BUTTON_DOWN, SDL_PenButtonEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_BUTTON_UP, SDL_PenButtonEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_PEN_AXIS, SDL_PenAxisEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_BEGIN, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_FILE, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_TEXT, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_COMPLETE, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_POSITION, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_DROP_WINDOW, SDL_DropEvent),
        EVENT_WITH_WINDOW(SDL_EVENT_USER, SDL_UserEvent)
    };
    SDL_Window *window;
    SDL_Window *result;
    SDL_WindowID windowID;
    SDL_Event event;
    int i;

    window = SDL_CreateWindow("events_getWindowFromEvent", 64, 64, SDL_WINDOW_HIDDEN);
    SDLTest_AssertCheck(window != NULL, "Create window, expected non-NULL, got %p", (void *)window);
    if (!window) {
        return TEST_ABORTED;
    }
    windowID = SDL_GetWindowID(window);

    for (i = 0; i < SDL_arraysize(types); ++i) {
        SDL_WindowID resultID;
        SDL_zero(event);
        event.type = types[i].type;
        SDL_memcpy((Uint8 *)&event + types[i].offset, &windowID, sizeof(windowID));
        resultID = SDL_GetWindowIDFromEvent(&event);
        SDLTest_AssertCheck(resultID == windowID, "Check window ID of %s, expected: %u, got: %u", types[i].name, (unsigned)windowID, (unsigned)resultID);
        result = SDL_GetWindowFromEvent(&event);
        SDLTest_AssertCheck(result == window, "Check window of %s, expected: %p, got: %p", types[i].name, (void *)window, (void *)result);
    }

    SDL_zero(event);
    event.type = SDL_EVENT_QUIT;
    SDLTest_AssertCheck(SDL_GetWindowIDFromEvent(&event) == 0, "Check window ID of SDL_EVENT_QUIT, expected: 0");
    result = SDL_GetWindowFromEvent(&event);
    SDLTest_AssertCheck(result == NULL, "Check window of SDL_EVENT_QUIT, expected: NULL, got: %p", (void *)result);

    /* Non-existent window ID still returns the numeric ID in O(1), while SDL_GetWindowFromEvent returns NULL */
    SDL_zero(event);
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.windowID = 0x12345678u;
    SDLTest_AssertCheck(SDL_GetWindowIDFromEvent(&event) == 0x12345678u, "Check synthetic window ID returned directly");
    SDLTest_AssertCheck(SDL_GetWindowFromEvent(&event) == NULL, "Check synthetic window ID resolves to NULL window");

    SDLTest_AssertCheck(SDL_GetWindowIDFromEvent(NULL) == 0, "Check SDL_GetWindowIDFromEvent(NULL) returns 0");
    SDLTest_AssertCheck(SDL_GetWindowFromEvent(NULL) == NULL, "Check SDL_GetWindowFromEvent(NULL) returns NULL");

    SDL_DestroyWindow(window);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    return TEST_COMPLETED;
}

/* ================= Test References ================== */

/* Events test cases */
static const SDLTest_TestCaseReference eventsTest_pushPumpAndPollUserevent = {
    events_pushPumpAndPollUserevent, "events_pushPumpAndPollUserevent", "Pushes, pumps and polls a user event", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_addDelEventWatch = {
    events_addDelEventWatch, "events_addDelEventWatch", "Adds and deletes an event watch function with NULL userdata", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_addDelEventWatchWithUserdata = {
    events_addDelEventWatchWithUserdata, "events_addDelEventWatchWithUserdata", "Adds and deletes an event watch function with userdata", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_removeEventWatchNested = {
    events_removeEventWatchNested, "events_removeEventWatchNested", "Removes event watches in an event watch that also pushes an event", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_removeEventWatchInFilter = {
    events_removeEventWatchInFilter, "events_removeEventWatchInFilter", "Removes event watches in the event filter", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_readdEventWatchInWatch = {
    events_readdEventWatchInWatch, "events_readdEventWatchInWatch", "Removes an event watch in another one after it was removed and added again", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_getWindowFromEvent = {
    events_getWindowFromEvent, "events_getWindowFromEvent", "Gets the window of every kind of event that has one", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_hasEventsAfterWait = {
    events_hasEventsAfterWait, "events_hasEventsAfterWait", "Checks that the end of a poll cycle does not count as an event", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_getEventDescription = {
    events_getEventDescription, "events_getEventDescription", "Describes events in buffers of all sizes", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_registerTooManyEvents = {
    events_registerTooManyEvents, "events_registerTooManyEvents", "Registers more user events than there are left", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_setEventEnabledThreads = {
    events_setEventEnabledThreads, "events_setEventEnabledThreads", "Enables and disables different events in two threads", TEST_ENABLED
};

static const SDLTest_TestCaseReference eventsTest_mainThreadCallbacks = {
    events_mainThreadCallbacks, "events_mainThreadCallbacks", "Run callbacks on the main thread", TEST_ENABLED
};

/* Sequence of Events test cases */
static const SDLTest_TestCaseReference *eventsTests[] = {
    &eventsTest_pushPumpAndPollUserevent,
    &eventsTest_addDelEventWatch,
    &eventsTest_addDelEventWatchWithUserdata,
    &eventsTest_removeEventWatchNested,
    &eventsTest_removeEventWatchInFilter,
    &eventsTest_readdEventWatchInWatch,
    &eventsTest_getWindowFromEvent,
    &eventsTest_hasEventsAfterWait,
    &eventsTest_getEventDescription,
    &eventsTest_registerTooManyEvents,
    &eventsTest_setEventEnabledThreads,
    &eventsTest_mainThreadCallbacks,
    NULL
};

/* Events test suite (global) */
SDLTest_TestSuiteReference eventsTestSuite = {
    "Events",
    eventsSetUp,
    eventsTests,
    eventsTearDown
};
