/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Tests for the event queue that need the internal functions with which the drivers send events,
   or a video driver that does what the test wants. */

#include "SDL_internal.h"
#include "events/SDL_events_c.h"
#include "events/SDL_notificationevents_c.h"

#include "regression.h"

/* Tells whether a block of memory was freed. */
static SDL_free_func original_free;
static const void *watched_memory;
static bool watched_memory_freed;

static void SDLCALL WatchingFree(void *mem)
{
    if (mem && mem == watched_memory) {
        watched_memory_freed = true;
    }
    original_free(mem);
}

static void WatchFrees(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, WatchingFree));
}

static void notification_action_id(void)
{
    SDL_Event event;

    WatchFrees();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    REQUIRE(SDL_SendNotificationAction(7, "snooze"));
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_PEEKEVENT, SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SDL_EVENT_NOTIFICATION_ACTION_INVOKED) == 1);
    watched_memory = event.notification.action_id;

    /* The app doesn't get to its event queue for a while */
    SDL_PumpEvents();
    SDL_PumpEvents();
    REQUIRE(!watched_memory_freed);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_NOTIFICATION_ACTION_INVOKED, SDL_EVENT_NOTIFICATION_ACTION_INVOKED) == 1);
    CHECK_INT(event.notification.which, 7);
    CHECK(event.notification.action_id == watched_memory);
    CHECK(SDL_strcmp(event.notification.action_id, "snooze") == 0);
    CHECK(!watched_memory_freed);

    /* The event was handled when the app pumps the next ones */
    SDL_PumpEvents();
    CHECK(watched_memory_freed);

    SDL_Quit();
}

/* This isn't in testautomation, because it leaves no user events for other tests. */
static void register_all_events(void)
{
    const int num_events = SDL_EVENT_LAST - SDL_EVENT_USER + 1;

    CHECK_INT(SDL_RegisterEvents(num_events - 1), SDL_EVENT_USER);
    CHECK_INT(SDL_RegisterEvents(2), 0);
    CHECK_INT(SDL_RegisterEvents(1), SDL_EVENT_LAST);
    CHECK_INT(SDL_RegisterEvents(1), 0);
}

static void RunThread(SDL_ThreadFunction function, void *userdata)
{
    SDL_Thread *thread = SDL_CreateThread(function, "event_loop", userdata);
    REQUIRE(thread != NULL);
    SDL_WaitThread(thread, NULL);
}

static int SDLCALL DisableEvent(void *userdata)
{
    SDL_SetEventEnabled(*(const Uint32 *)userdata, false);
    return 0;
}

/* Verify concurrent two-thread SDL_SetEventEnabled performs zero heap allocations (static BSS table). */
static SDL_calloc_func original_calloc;
static SDL_AtomicInt disable_calloc_count;
static Uint32 other_event = SDL_EVENT_USER + 40;

static void *SDLCALL CountingDisableCalloc(size_t nmemb, size_t size)
{
    SDL_AddAtomicInt(&disable_calloc_count, 1);
    return original_calloc(nmemb, size);
}

static void disable_first_events_in_two_threads(void)
{
    SDL_malloc_func malloc_func;
    SDL_realloc_func realloc_func;
    SDL_Thread *thread;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetAtomicInt(&disable_calloc_count, 0);
    SDL_GetMemoryFunctions(&malloc_func, &original_calloc, &realloc_func, &original_free);

    thread = SDL_CreateThread(DisableEvent, "event_loop", &other_event);
    REQUIRE(thread != NULL);

    REQUIRE(SDL_SetMemoryFunctions(malloc_func, CountingDisableCalloc, realloc_func, original_free));
    SDL_SetEventEnabled(SDL_EVENT_USER, false);
    SDL_WaitThread(thread, NULL);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, original_calloc, realloc_func, original_free));

    CHECK_INT(SDL_GetAtomicInt(&disable_calloc_count), 0);
    CHECK(!SDL_EventEnabled(SDL_EVENT_USER));
    CHECK(!SDL_EventEnabled(other_event));
    CHECK(SDL_EventEnabled(SDL_EVENT_USER + 1));

    /* SDL_Quit resets the static disabled-event table cleanly */
    SDL_Quit();
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    CHECK(SDL_EventEnabled(SDL_EVENT_USER));
    CHECK(SDL_EventEnabled(other_event));
    SDL_Quit();
}

/* A thread that sends an event while the main thread quits the event subsystem, like a timer callback may do. */
static SDL_Thread *late_thread;
static SDL_AtomicInt late_thread_started;
static SDL_AtomicInt late_thread_done;

static int SDLCALL PushLateEvent(void *userdata)
{
    SDL_Event event;

    SDL_SetAtomicInt(&late_thread_started, 1);
    SDL_zero(event);
    event.type = SDL_EVENT_USER;
    SDL_PushEvent(&event);
    SDL_SetAtomicInt(&late_thread_done, 1);
    return 0;
}

static void StartLateThread(void)
{
    late_thread = SDL_CreateThread(PushLateEvent, "late_thread", NULL);
    REQUIRE(late_thread != NULL);
    while (!SDL_GetAtomicInt(&late_thread_started)) {
        SDL_Delay(1);
    }
}

static void CheckLateThread(void)
{
    for (int i = 0; i < 500 && !SDL_GetAtomicInt(&late_thread_done); ++i) {
        SDL_Delay(10);
    }
    CHECK(SDL_GetAtomicInt(&late_thread_done));
    if (SDL_GetAtomicInt(&late_thread_done)) {
        SDL_WaitThread(late_thread, NULL);
        SDL_Quit();
    }
}

/* Finds the memory of the first event in the queue. */
static SDL_malloc_func original_malloc;

static void *SDLCALL WatchingMalloc(size_t size)
{
    void *mem = original_malloc(size);

    if (!watched_memory) {
        watched_memory = mem;
    }
    return mem;
}

static void SDLCALL StartLateThreadFree(void *mem)
{
    if (mem && mem == watched_memory && !late_thread) {
        /* The queue is being emptied, so it's locked. Give the thread the time to wait for it. */
        StartLateThread();
        SDL_Delay(50);
    }
    original_free(mem);
}

static void events_quit_during_push(void)
{
    SDL_Event event;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(WatchingMalloc, calloc_func, realloc_func, StartLateThreadFree));
    SDL_zero(event);
    event.type = SDL_EVENT_USER;
    REQUIRE(SDL_PushEvent(&event));

    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    REQUIRE(late_thread != NULL);
    CheckLateThread();
}

/* The dummy video driver can't wait for events. This adds a wait that calls on_wait() instead of
   blocking, where a test does what happens in the meantime. */
static SDL_VideoDevice *video;
static void (*on_wait)(int count);
static int num_waits;
static SDL_Window *woken_window;

static int WaitEventTimeoutHook(SDL_VideoDevice *_this, Sint64 timeoutNS)
{
    CHECK(_this == video);
    on_wait(++num_waits);
    return 1;
}

static void SendWakeupEventHook(SDL_VideoDevice *_this, SDL_Window *window)
{
    CHECK(_this == video);
    woken_window = window;
}

static void InitWaitingVideo(void (*hook)(int count))
{
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        SKIP("no dummy video driver");
    }
    video = SDL_GetVideoDevice();
    video->WaitEventTimeout = WaitEventTimeoutHook;
    video->SendWakeupEvent = SendWakeupEventHook;
    on_wait = hook;
    num_waits = 0;
}

static SDL_Window *CreateHiddenWindow(void)
{
    SDL_Window *window = SDL_CreateWindow("event_loop", 64, 64, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);
    return window;
}

static int SDLCALL PushUserEvent(void *userdata)
{
    SDL_Event event;

    SDL_zero(event);
    event.type = SDL_EVENT_USER;
    CHECK(SDL_PushEvent(&event));
    return 0;
}

static SDL_Window *windows[2];

static void SDLCALL DestroyWindows(void *userdata)
{
    const int count = *(int *)userdata;

    for (int i = 0; i < count; ++i) {
        SDL_DestroyWindow(windows[i]);
    }
    SDL_FlushEvents(SDL_EVENT_WINDOW_FIRST, SDL_EVENT_WINDOW_LAST);
}

static int SDLCALL DestroyWindowsOnMainThread(void *userdata)
{
    CHECK(SDL_RunOnMainThread(DestroyWindows, userdata, false));
    return 0;
}

static int num_windows_to_destroy;

static void DestroyWindowsThenPush(int count)
{
    if (count == 1) {
        RunThread(DestroyWindowsOnMainThread, &num_windows_to_destroy);
    } else {
        woken_window = NULL;
        RunThread(PushUserEvent, NULL);
    }
}

static void wait_window_destroyed_by_callback(void)
{
    SDL_Window *main_window;
    SDL_Event event;

    InitWaitingVideo(DestroyWindowsThenPush);

    /* The wait goes on with the window that is left */
    main_window = CreateHiddenWindow();
    windows[0] = CreateHiddenWindow();
    windows[1] = main_window;
    num_windows_to_destroy = 1;
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(SDL_WaitEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_USER);
    CHECK_INT(num_waits, 2);
    CHECK(woken_window == main_window);

    /* Without any window nothing can end the wait, so it has to poll */
    windows[0] = CreateHiddenWindow();
    num_windows_to_destroy = 2;
    num_waits = 0;
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(!SDL_WaitEventTimeout(&event, 50));
    CHECK_INT(num_waits, 1);

    SDL_Quit();
}

/* Freed memory can have any content. This keeps the memory of the video device and fills in
   what makes SDL call one of the hooks if it still uses the device, or shows if it writes to it. */
static void (*original_free_device)(SDL_VideoDevice *device);
static bool device_freed;

static void FreeDeviceHook(SDL_VideoDevice *device)
{
    static SDL_Window garbage;

    CHECK(device == video);
    device->windows = &garbage;
    device->wakeup_window = &garbage;
    device_freed = true;
}

static void SDLCALL QuitVideo(void *userdata)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static int SDLCALL QuitVideoOnMainThread(void *userdata)
{
    CHECK(SDL_RunOnMainThread(QuitVideo, NULL, false));
    return 0;
}

static void QuitVideoThenPush(int count)
{
    CHECK(!device_freed);
    RunThread((count == 1) ? QuitVideoOnMainThread : PushUserEvent, NULL);
}

/* Some drivers dispatch native events while they wait. An event watch or a hook of the app may react like this. */
static void QuitVideoInWait(int count)
{
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static void CheckWaitThatQuitsVideo(void (*hook)(int count))
{
    SDL_Event event;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    InitWaitingVideo(hook);
    original_free_device = video->free;
    video->free = FreeDeviceHook;
    CreateHiddenWindow();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    CHECK(!SDL_WaitEventTimeout(&event, 50));
    CHECK(device_freed);
    CHECK_INT(num_waits, 1);
    CHECK(video->wakeup_window == video->windows);

    original_free_device(video);
    SDL_Quit();
}

static void wait_video_quit_by_callback(void)
{
    CheckWaitThatQuitsVideo(QuitVideoThenPush);
}

static void wait_video_quit_in_wait(void)
{
    CheckWaitThatQuitsVideo(QuitVideoInWait);
}

/* The thread that pushes an event is slow to send the wakeup, and the main thread is quick to destroy the window. */
static SDL_Semaphore *wakeup_started;
static SDL_Semaphore *window_destroyed;
static SDL_AtomicInt destroyed_too_early;
static SDL_Thread *pushing_thread;

static void SlowSendWakeupEventHook(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_SignalSemaphore(wakeup_started);
    if (SDL_WaitSemaphoreTimeout(window_destroyed, 200)) {
        SDL_SetAtomicInt(&destroyed_too_early, 1);
    }
}

static void DestroyWindowHook(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_SignalSemaphore(window_destroyed);
}

static void PushInSlowThread(int count)
{
    REQUIRE(count == 1);
    pushing_thread = SDL_CreateThread(PushUserEvent, "pushing", NULL);
    REQUIRE(pushing_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(wakeup_started, 10000));
}

static void PushInSlowThreadAndDestroyWindow(int count)
{
    PushInSlowThread(count);
    SDL_DestroyWindow(windows[0]);
    windows[0] = NULL;
}

static void PushInSlowThreadAndRecreateWindow(int count)
{
    PushInSlowThread(count);
    CHECK(SDL_RecreateWindow(windows[0], SDL_GetWindowFlags(windows[0])));
}

static void InitSlowWakeup(void (*hook)(int count))
{
    InitWaitingVideo(hook);
    video->SendWakeupEvent = SlowSendWakeupEventHook;
    video->DestroyWindow = DestroyWindowHook;
    wakeup_started = SDL_CreateSemaphore(0);
    window_destroyed = SDL_CreateSemaphore(0);
    REQUIRE(wakeup_started && window_destroyed);
    windows[0] = CreateHiddenWindow();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void QuitSlowWakeup(void)
{
    SDL_WaitThread(pushing_thread, NULL);
    CHECK_INT(SDL_GetAtomicInt(&destroyed_too_early), 0);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_DestroySemaphore(wakeup_started);
    SDL_DestroySemaphore(window_destroyed);
    SDL_Quit();
}

static void window_destroyed_during_wakeup(void)
{
    SDL_Event event;

    InitSlowWakeup(PushInSlowThread);
    CHECK(SDL_WaitEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_USER);
    /* This also destroys the driver's window, and it's what SDL_CreateRenderer() may do */
    CHECK(SDL_RecreateWindow(windows[0], SDL_GetWindowFlags(windows[0])));
    QuitSlowWakeup();
}

static void window_destroyed_in_wait_during_wakeup(void)
{
    SDL_Event event;

    InitSlowWakeup(PushInSlowThreadAndDestroyWindow);
    /* Without this, the main thread also sends a wakeup when it destroys the window */
    SDL_SetEventEnabled(SDL_EVENT_WINDOW_DESTROYED, false);
    CHECK(SDL_WaitEvent(&event));
    QuitSlowWakeup();
}

static void window_recreated_in_wait_during_wakeup(void)
{
    SDL_Event event;

    InitSlowWakeup(PushInSlowThreadAndRecreateWindow);
    CHECK(SDL_WaitEvent(&event));
    CHECK_INT(event.type, SDL_EVENT_USER);
    QuitSlowWakeup();
}

static void FreeDeviceAndPushHook(SDL_VideoDevice *device)
{
    FreeDeviceHook(device);
    RunThread(PushUserEvent, NULL);
}

static void WaitWithoutEvent(int count)
{
    SDL_Delay(5);
}

static void push_event_while_video_quits(void)
{
    SDL_Event event;

    REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
    InitWaitingVideo(WaitWithoutEvent);
    original_free_device = video->free;
    video->free = FreeDeviceAndPushHook;

    /* Nothing is left of an earlier wait */
    CreateHiddenWindow();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(!SDL_WaitEventTimeout(&event, 20));
    CHECK(num_waits > 0);

    woken_window = NULL;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    CHECK(device_freed);
    CHECK(woken_window == NULL);
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_USER, SDL_EVENT_USER), 1);

    original_free_device(video);
    SDL_Quit();
}

/* Finds the memory of the list of event watches. */
static SDL_realloc_func original_realloc;
static SDL_AtomicInt in_event_watch;
static bool freed_in_event_watch;

static void *SDLCALL WatchingRealloc(void *mem, size_t size)
{
    mem = original_realloc(mem, size);
    watched_memory = mem;
    return mem;
}

static void SDLCALL CheckEventWatchFree(void *mem)
{
    if (mem && mem == watched_memory && SDL_GetAtomicInt(&in_event_watch)) {
        freed_in_event_watch = true;
    }
    original_free(mem);
}

static SDL_AtomicInt callback_queued;

static void CallbackQueuedHook(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_SetAtomicInt(&callback_queued, 1);
}

static void SDLCALL DoNothing(void *userdata)
{
}

/* Runs in late_thread and waits for the main thread, which quits instead and has to cancel the callback. */
static bool SDLCALL SlowEventWatch(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER) {
        SDL_SetAtomicInt(&in_event_watch, 1);
        CHECK(!SDL_RunOnMainThread(DoNothing, NULL, true));
        SDL_Delay(50);
        SDL_SetAtomicInt(&in_event_watch, 0);
    }
    return true;
}

/* SDL_QuitSubSystem() would keep the events for the video subsystem, which is only here to tell when the callback is queued. */
static void QuitDuringEventWatch(int count)
{
    StartLateThread();
    while (!SDL_GetAtomicInt(&callback_queued)) {
        SDL_Delay(1);
    }
    SDL_QuitEvents();
}

static void events_quit_during_event_watch(void)
{
    SDL_Event event;
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;

    InitWaitingVideo(QuitDuringEventWatch);
    video->SendWakeupEvent = CallbackQueuedHook;
    CreateHiddenWindow();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, WatchingRealloc, CheckEventWatchFree));
    REQUIRE(SDL_AddEventWatch(SlowEventWatch, NULL));
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, original_realloc, CheckEventWatchFree));

    CHECK(!SDL_WaitEvent(&event));
    CHECK_INT(num_waits, 1);
    CHECK(!freed_in_event_watch);
    CheckLateThread();
}

/* Calls from other threads that reach SDL_RunOnMainThread() after SDL_QuitEvents() has canceled the callbacks in the queue. */
static SDL_Semaphore *main_waiting;
static SDL_Semaphore *callback_waiting;
static SDL_Semaphore *callbacks_canceled;
static SDL_AtomicInt callbacks_run;

static void SDLCALL CountCallback(void *userdata)
{
    SDL_AddAtomicInt(&callbacks_run, 1);
}

static void SDLCALL CallbackCanceledFree(void *mem)
{
    const bool canceled = (mem && mem == watched_memory);

    original_free(mem);
    if (canceled) {
        SDL_SignalSemaphore(callbacks_canceled);
    }
}

/* An event watch or filter. The main thread quits as soon as the first callback is in the queue. */
static bool SDLCALL QueueCanceledCallbacks(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER) {
        const bool wait_complete = *(const bool *)userdata;

        /* Nothing else allocates or frees memory now */
        CHECK(SDL_WaitSemaphoreTimeout(main_waiting, 10000));
        watched_memory = NULL;
        CHECK(SDL_RunOnMainThread(CountCallback, NULL, false));
        SDL_SignalSemaphore(callback_waiting);
        CHECK(SDL_WaitSemaphoreTimeout(callbacks_canceled, 10000));

        CHECK(!SDL_RunOnMainThread(CountCallback, NULL, wait_complete));
        CHECK(SDL_strcmp(SDL_GetError(), "Callback canceled") == 0);
    }
    return false;
}

static void InitCanceledCallbacks(void)
{
    main_waiting = SDL_CreateSemaphore(0);
    callback_waiting = SDL_CreateSemaphore(0);
    callbacks_canceled = SDL_CreateSemaphore(0);
    REQUIRE(main_waiting && callback_waiting && callbacks_canceled);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
}

static void WaitForLateThread(void)
{
    for (int i = 0; i < 1000 && !SDL_GetAtomicInt(&late_thread_done); ++i) {
        SDL_Delay(5);
        SDL_PumpEvents();
    }
    REQUIRE(SDL_GetAtomicInt(&late_thread_done));
    SDL_WaitThread(late_thread, NULL);
}

static int SDLCALL RunCallback(void *userdata)
{
    CHECK(SDL_RunOnMainThread(CountCallback, NULL, true));
    SDL_SetAtomicInt(&late_thread_done, 1);
    return 0;
}

static int SDLCALL QueueCallback(void *userdata)
{
    CHECK(SDL_RunOnMainThread(CountCallback, NULL, false));
    return 0;
}

/* Queues a callback in the first allocation after the events count as initialized. */
static void *SDLCALL QueueCallbackMalloc(size_t size)
{
    static bool queued;

    if (!queued && SDL_WasInit(SDL_INIT_EVENTS)) {
        queued = true;
        RunThread(QueueCallback, NULL);
    }
    return original_malloc(size);
}

/* Other threads can still use SDL_RunOnMainThread() after SDL_QuitEvents(), during the next SDL_InitEvents() and after it. */
static void CheckNextCallbacks(void)
{
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_free_func free_func;

    /* The events aren't initialized, so this runs in the other thread */
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 0);
    RunThread(RunCallback, NULL);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 1);

    /* The new callback is the only one, none of the old ones is left */
    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &free_func);
    REQUIRE(SDL_SetMemoryFunctions(QueueCallbackMalloc, calloc_func, realloc_func, free_func));
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, free_func));
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 1);
    SDL_PumpEvents();
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 2);

    SDL_SetAtomicInt(&late_thread_done, 0);
    late_thread = SDL_CreateThread(RunCallback, "run_callback", NULL);
    REQUIRE(late_thread != NULL);
    WaitForLateThread();
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 3);

    SDL_Quit();
    SDL_DestroySemaphore(main_waiting);
    SDL_DestroySemaphore(callback_waiting);
    SDL_DestroySemaphore(callbacks_canceled);
}

static void WatchCanceledCallback(void)
{
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    /* Ignore all memory until the first callback is created */
    watched_memory = &watched_memory;
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(WatchingMalloc, calloc_func, realloc_func, CallbackCanceledFree));
}

static void QuitDuringEventWatchCallbacks(bool wait_complete)
{
    InitCanceledCallbacks();
    WatchCanceledCallback();
    REQUIRE(SDL_AddEventWatch(QueueCanceledCallbacks, &wait_complete));
    StartLateThread();
    SDL_SignalSemaphore(main_waiting);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));

    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_WaitThread(late_thread, NULL);
    CheckNextCallbacks();
}

static void event_watch_waits_for_late_callback(void)
{
    QuitDuringEventWatchCallbacks(true);
}

static void event_watch_queues_late_callback(void)
{
    QuitDuringEventWatchCallbacks(false);
}

static void event_filter_waits_for_late_callback(void)
{
    bool wait_complete = true;

    InitCanceledCallbacks();
    WatchCanceledCallback();
    SDL_SetEventFilter(QueueCanceledCallbacks, &wait_complete);
    StartLateThread();
    SDL_DetachThread(late_thread); /* SDL_Quit() forgets all threads */
    SDL_SignalSemaphore(main_waiting);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));

    /* The thread doesn't get to the event queue, which is destroyed here, because the filter drops the event */
    SDL_Quit();
    SDL_Quit();
    for (int i = 0; i < 1000 && !SDL_GetAtomicInt(&late_thread_done); ++i) {
        SDL_Delay(5);
    }
    REQUIRE(SDL_GetAtomicInt(&late_thread_done));
    CheckNextCallbacks();
}

static int SDLCALL FilterQueuedEvents(void *userdata)
{
    SDL_FilterEvents(QueueCanceledCallbacks, userdata);
    return 0;
}

/* The filter runs while the queue is locked, and emptying the queue needs the lock too. */
static void filter_events_waits_for_callback(void)
{
    bool wait_complete = true;

    InitCanceledCallbacks();
    PushUserEvent(NULL);
    WatchCanceledCallback();
    late_thread = SDL_CreateThread(FilterQueuedEvents, "filter_events", &wait_complete);
    REQUIRE(late_thread != NULL);
    SDL_SignalSemaphore(main_waiting);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));

    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_WaitThread(late_thread, NULL);
    CheckNextCallbacks();
}

/* The callbacks that were called, in this order. The one with the name 'n' pumps events. */
static char called[16];

static void SDLCALL RecordCallback(void *userdata);

static int SDLCALL QueueNamedCallbacks(void *userdata)
{
    const char *name;

    for (name = (const char *)userdata; *name; ++name) {
        CHECK(SDL_RunOnMainThread(RecordCallback, (void *)name, false));
    }
    return 0;
}

static void SDLCALL RecordCallback(void *userdata)
{
    const char name[2] = { *(const char *)userdata, '\0' };

    SDL_strlcat(called, name, sizeof(called));
    if (*name == 'n') {
        RunThread(QueueNamedCallbacks, "xy");
        SDL_PumpEvents();
    } else if (*name == 'q') {
        SDL_QuitSubSystem(SDL_INIT_EVENTS);
    }
}

/* The callback is canceled if userdata is NULL. */
static bool SDLCALL WaitAfterQuitCallback(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER) {
        QueueNamedCallbacks("aqb");
        SDL_SignalSemaphore(callback_waiting);
        if (userdata) {
            CHECK(SDL_RunOnMainThread(CountCallback, NULL, true));
        } else {
            CHECK(!SDL_RunOnMainThread(CountCallback, NULL, true));
            CHECK(SDL_strcmp(SDL_GetError(), "Callback canceled") == 0);
        }
    }
    return true;
}

static void event_watch_waits_for_callback_after_quit(void)
{
    InitCanceledCallbacks();

    /* A callback that pumps events also runs new callbacks, but the ones that were queued before still come after it */
    RunThread(QueueNamedCallbacks, "anbc");
    CHECK(*called == '\0');
    SDL_PumpEvents();
    CHECK(SDL_strcmp(called, "anxybc") == 0);

    REQUIRE(SDL_AddEventWatch(WaitAfterQuitCallback, called));
    StartLateThread();
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));
    SDL_Delay(100); /* Give the thread the time to queue the callback that it waits for */
    *called = '\0';
    SDL_PumpEvents();
    CHECK(SDL_strcmp(called, "aqb") == 0);
    SDL_WaitThread(late_thread, NULL);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 1);

    /* A thread that isn't in an event watch gets its result, even if another callback quits the events first */
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_SetAtomicInt(&late_thread_done, 0);
    RunThread(QueueNamedCallbacks, "q");
    late_thread = SDL_CreateThread(RunCallback, "run_callback", NULL);
    REQUIRE(late_thread != NULL);
    SDL_Delay(100);
    SDL_PumpEvents();
    SDL_WaitThread(late_thread, NULL);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 2);

    SDL_Quit();
    SDL_DestroySemaphore(main_waiting);
    SDL_DestroySemaphore(callback_waiting);
    SDL_DestroySemaphore(callbacks_canceled);
}

/* SDL_RunOnMainThread() allocates memory after it has checked that the events are initialized. */
static SDL_ThreadID slow_malloc_thread;

static void *SDLCALL SlowMalloc(size_t size)
{
    if (slow_malloc_thread && SDL_GetCurrentThreadID() == slow_malloc_thread) {
        slow_malloc_thread = 0;
        SDL_SignalSemaphore(callback_waiting);
        CHECK(SDL_WaitSemaphoreTimeout(callbacks_canceled, 10000));
    }
    return original_malloc(size);
}

static int SDLCALL RunCallbackSlowly(void *userdata)
{
    slow_malloc_thread = SDL_GetCurrentThreadID();
    CHECK(!SDL_RunOnMainThread(CountCallback, NULL, true));
    CHECK(SDL_strcmp(SDL_GetError(), "Callback canceled") == 0);
    SDL_SetAtomicInt(&late_thread_done, 1);
    return 0;
}

static void callback_queued_after_events_quit(void)
{
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;

    InitCanceledCallbacks();
    SDL_GetMemoryFunctions(&original_malloc, &calloc_func, &realloc_func, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(SlowMalloc, calloc_func, realloc_func, original_free));
    late_thread = SDL_CreateThread(RunCallbackSlowly, "run_callback", NULL);
    REQUIRE(late_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));

    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_SignalSemaphore(callbacks_canceled);
    for (int i = 0; i < 1000 && !SDL_GetAtomicInt(&late_thread_done); ++i) {
        SDL_Delay(5);
    }
    REQUIRE(SDL_GetAtomicInt(&late_thread_done));
    SDL_WaitThread(late_thread, NULL);
    CheckNextCallbacks();
}

/* These call WaitAfterQuitCallback() while the event queue is locked. */
static int SDLCALL FilterLateEvents(void *userdata)
{
    SDL_FilterEvents(WaitAfterQuitCallback, NULL);
    return 0;
}

static int SDLCALL SetLateEventFilter(void *userdata)
{
    SDL_SetEventFilter(WaitAfterQuitCallback, NULL);
    return 0;
}

static SDL_AtomicInt log_waits;

static void SDLCALL WaitAfterQuitLog(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    if (SDL_CompareAndSwapAtomicInt(&log_waits, 1, 0)) {
        SDL_Event event;
        event.type = SDL_EVENT_USER;
        WaitAfterQuitCallback(NULL, &event);
    }
}

static void CheckCallbackAfterQuit(SDL_ThreadFunction function)
{
    late_thread = SDL_CreateThread(function, "late_thread", NULL);
    REQUIRE(late_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));
    SDL_Delay(100); /* Give the thread the time to queue the callback that it waits for */
    *called = '\0';
    SDL_PumpEvents();
    CHECK(SDL_strcmp(called, "aqb") == 0);
    SDL_WaitThread(late_thread, NULL);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 0);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
}

/* Keeps the event queue locked for a while without waiting for the main thread. */
static void *SDLCALL SlowEventMalloc(size_t size)
{
    if (slow_malloc_thread && SDL_GetCurrentThreadID() == slow_malloc_thread) {
        slow_malloc_thread = 0;
        SDL_SignalSemaphore(callback_waiting);
        SDL_Delay(200);
    }
    return original_malloc(size);
}

static int SDLCALL PushSlowEvent(void *userdata)
{
    slow_malloc_thread = SDL_GetCurrentThreadID();
    return PushUserEvent(NULL);
}

static void filter_events_waits_for_callback_after_quit(void)
{
    SDL_LogOutputFunction log_function;
    void *log_userdata;
    SDL_malloc_func malloc_func;
    SDL_calloc_func calloc_func;
    SDL_realloc_func realloc_func;
    SDL_Thread *push_thread;

    InitCanceledCallbacks();
    PushUserEvent(NULL);
    CheckCallbackAfterQuit(FilterLateEvents);
    PushUserEvent(NULL);
    CheckCallbackAfterQuit(SetLateEventFilter);

    /* The event queue is also locked while an event is logged */
    SDL_GetLogOutputFunction(&log_function, &log_userdata);
    SDL_SetLogOutputFunction(WaitAfterQuitLog, NULL);
    SDL_SetHint(SDL_HINT_EVENT_LOGGING, "1");
    SDL_SetAtomicInt(&log_waits, 1);
    CheckCallbackAfterQuit(PushUserEvent);
    SDL_ResetHint(SDL_HINT_EVENT_LOGGING);
    SDL_SetLogOutputFunction(log_function, log_userdata);

    /* A callback isn't canceled if the thread that uses the queue will be done with it anyway */
    SDL_SetAtomicInt(&late_thread_done, 0);
    RunThread(QueueNamedCallbacks, "q");
    late_thread = SDL_CreateThread(RunCallback, "run_callback", NULL);
    REQUIRE(late_thread != NULL);
    SDL_Delay(100);
    SDL_GetMemoryFunctions(&malloc_func, &calloc_func, &realloc_func, &original_free);
    original_malloc = malloc_func;
    REQUIRE(SDL_SetMemoryFunctions(SlowEventMalloc, calloc_func, realloc_func, original_free));
    push_thread = SDL_CreateThread(PushSlowEvent, "push_event", NULL);
    REQUIRE(push_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));
    SDL_PumpEvents();
    SDL_WaitThread(push_thread, NULL);
    SDL_WaitThread(late_thread, NULL);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 1);
    REQUIRE(SDL_SetMemoryFunctions(malloc_func, calloc_func, realloc_func, original_free));

    SDL_Quit();
    SDL_DestroySemaphore(main_waiting);
    SDL_DestroySemaphore(callback_waiting);
    SDL_DestroySemaphore(callbacks_canceled);
}

/* Pumps events while another thread waits for a callback that gets canceled */
static void SDLCALL PumpCanceledCallback(void *userdata)
{
    SDL_strlcat(called, "(", sizeof(called));
    late_thread = SDL_CreateThread(FilterLateEvents, "late_thread", NULL);
    REQUIRE(late_thread != NULL);
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));
    SDL_Delay(100);
    SDL_PumpEvents();
    SDL_strlcat(called, ")", sizeof(called));
}

static int SDLCALL QueuePumpCanceledCallback(void *userdata)
{
    CHECK(SDL_RunOnMainThread(PumpCanceledCallback, NULL, false));
    return QueueNamedCallbacks("cd");
}

/* The callbacks that were queued before the pump in a callback still come after it. */
static void callbacks_after_cancel(void)
{
    InitCanceledCallbacks();
    PushUserEvent(NULL);
    RunThread(QueuePumpCanceledCallback, NULL);
    SDL_PumpEvents();
    SDL_WaitThread(late_thread, NULL);
    CHECK(SDL_strcmp(called, "(aqb)cd") == 0);
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 0);

    SDL_Quit();
    SDL_DestroySemaphore(main_waiting);
    SDL_DestroySemaphore(callback_waiting);
    SDL_DestroySemaphore(callbacks_canceled);
}

static int watched_events;

static bool SDLCALL CountEvents(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER) {
        ++watched_events;
    }
    return true;
}

static void SDLCALL QuitEventsCallback(void *userdata)
{
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

static void SDLCALL QuitEverythingCallback(void *userdata)
{
    SDL_Quit();
}

static void SDLCALL QuitEventsAndSignalCallback(void *userdata)
{
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_SignalSemaphore(main_waiting);
}

static void SDLCALL RestartEventsCallback(void *userdata)
{
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    CHECK(SDL_Init(SDL_INIT_EVENTS));
}

/* An event watch or filter that waits for the callback in userdata, which quits the events. */
static bool SDLCALL WaitForQuitCallback(void *userdata, SDL_Event *event)
{
    const SDL_MainThreadCallback callback = *(const SDL_MainThreadCallback *)userdata;

    if (event->type == SDL_EVENT_USER) {
        SDL_SignalSemaphore(callback_waiting);
        if (callback == QuitEventsAndSignalCallback) {
            CHECK(SDL_RunOnMainThread(callback, NULL, false));
            CHECK(SDL_WaitSemaphoreTimeout(main_waiting, 10000));
        } else {
            CHECK(SDL_RunOnMainThread(callback, NULL, true));
        }
        if (callback == RestartEventsCallback) {
            /* This belongs to the new events */
            CHECK(SDL_AddEventWatch(CountEvents, NULL));
            CHECK(SDL_RunOnMainThread(CountCallback, NULL, true));
        }
    }
    return true;
}

static void PumpWhileThreadWaitsForQuit(void)
{
    SDL_SetAtomicInt(&late_thread_started, 0);
    SDL_SetAtomicInt(&late_thread_done, 0);
    StartLateThread();
    SDL_DetachThread(late_thread); /* SDL_Quit() forgets all threads */
    REQUIRE(SDL_WaitSemaphoreTimeout(callback_waiting, 10000));
    SDL_Delay(50); /* Give the thread the time to queue the callback */
    SDL_PumpEvents();
}

/* The old event watches and the filter are gone, and new ones work. */
static void CheckNewEventWatches(void)
{
    SDL_EventFilter filter;

    CHECK(!SDL_GetEventFilter(&filter, NULL));
    CHECK(filter == NULL);
    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    watched_events = 0;
    PushUserEvent(NULL);
    CHECK_INT(watched_events, 0);
    REQUIRE(SDL_AddEventWatch(CountEvents, NULL));
    PushUserEvent(NULL);
    CHECK_INT(watched_events, 1);
    SDL_RemoveEventWatch(CountEvents, NULL);
    PushUserEvent(NULL);
    CHECK_INT(watched_events, 1);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void event_watch_waits_for_quitting_callback(void)
{
    static SDL_MainThreadCallback callbacks[] = { QuitEventsCallback, QuitEventsAndSignalCallback, QuitEverythingCallback };
    static SDL_MainThreadCallback restart = RestartEventsCallback;

    InitCanceledCallbacks();
    for (int i = 0; i < SDL_arraysize(callbacks); ++i) {
        for (int filter = 0; filter < 2; ++filter) {
            if (filter) {
                SDL_SetEventFilter(WaitForQuitCallback, &callbacks[i]);
            } else {
                REQUIRE(SDL_AddEventWatch(WaitForQuitCallback, &callbacks[i]));
            }
            REQUIRE(SDL_AddEventWatch(CountEvents, NULL));
            PumpWhileThreadWaitsForQuit();
            CHECK(!SDL_WasInit(SDL_INIT_EVENTS));
            for (int j = 0; j < 1000 && !SDL_GetAtomicInt(&late_thread_done); ++j) {
                SDL_Delay(5);
            }
            REQUIRE(SDL_GetAtomicInt(&late_thread_done));
            CheckNewEventWatches();
        }
    }

    /* The events are initialized again while the event watch is still running, and it adds another one */
    REQUIRE(SDL_AddEventWatch(WaitForQuitCallback, &restart));
    REQUIRE(SDL_AddEventWatch(CountEvents, NULL));
    PumpWhileThreadWaitsForQuit();
    for (int i = 0; i < 1000 && !SDL_GetAtomicInt(&late_thread_done); ++i) {
        SDL_Delay(5);
        SDL_PumpEvents();
    }
    REQUIRE(SDL_GetAtomicInt(&late_thread_done));
    CHECK_INT(SDL_GetAtomicInt(&callbacks_run), 1);
    watched_events = 0;
    PushUserEvent(NULL);
    CHECK_INT(watched_events, 1);

    SDL_Quit();
    SDL_DestroySemaphore(main_waiting);
    SDL_DestroySemaphore(callback_waiting);
    SDL_DestroySemaphore(callbacks_canceled);
}

static bool SDLCALL RejectEventType(void *userdata, SDL_Event *event)
{
    return event->type != *(const Uint32 *)userdata;
}

static void DropFile(SDL_Window *window)
{
    SDL_SendDropPosition(window, 30, 40, NULL);
    SDL_SendDropFile(window, NULL, "file");
    SDL_SendDropComplete(window);
}

/* Removes the events of one type from the queue and returns their number. */
static int TakeEvents(Uint32 type, SDL_Event *last)
{
    SDL_Event event;
    int count = 0;

    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) == 1) {
        if (last) {
            *last = event;
        }
        ++count;
    }
    return count;
}

static void CheckDropWithUnwantedEvents(SDL_Window *window)
{
    Uint32 unwanted;
    SDL_Event event;
    SDL_zero(event);

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    DropFile(window);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_POSITION, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_COMPLETE, NULL), 1);

    /* The other events still arrive if the first one is rejected */
    unwanted = SDL_EVENT_DROP_BEGIN;
    SDL_SetEventFilter(RejectEventType, &unwanted);
    DropFile(window);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 0);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_POSITION, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_COMPLETE, NULL), 1);

    /* A drop ends even if the app doesn't get the event */
    unwanted = SDL_EVENT_DROP_COMPLETE;
    DropFile(window);
    DropFile(window);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 2);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 2);
    SDL_SetEventFilter(NULL, NULL);
    SDL_SetEventEnabled(SDL_EVENT_DROP_COMPLETE, false);
    DropFile(window);
    DropFile(window);
    SDL_SetEventEnabled(SDL_EVENT_DROP_COMPLETE, true);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 2);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 2);

    /* The position of the previous drop isn't used again */
    CHECK(SDL_SendDropText(window, "text"));
    CHECK(SDL_SendDropComplete(window));
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_TEXT, &event), 1);
    CHECK_INT(event.drop.x, 0);
    CHECK_INT(event.drop.y, 0);

    /* The file has a position without the events for it */
    SDL_SetEventEnabled(SDL_EVENT_DROP_POSITION, false);
    DropFile(window);
    SDL_SetEventEnabled(SDL_EVENT_DROP_POSITION, true);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, &event), 1);
    CHECK_INT(event.drop.x, 30);
    CHECK_INT(event.drop.y, 40);
}

static void drop_with_unwanted_events(void)
{
    InitWaitingVideo(NULL);
    CheckDropWithUnwantedEvents(NULL);
    CheckDropWithUnwantedEvents(CreateHiddenWindow());
    SDL_Quit();
}

static bool SDLCALL CountDropBegin(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_DROP_BEGIN) {
        ++*(int *)userdata;
    }
    return true;
}

static void drop_begin_disabled(void)
{
    int filtered = 0;

    InitWaitingVideo(NULL);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_SetEventFilter(CountDropBegin, &filtered);

    SDL_SetEventEnabled(SDL_EVENT_DROP_BEGIN, false);
    DropFile(NULL);
    CHECK_INT(filtered, 0);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 0);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_COMPLETE, NULL), 1);

    SDL_SetEventEnabled(SDL_EVENT_DROP_BEGIN, true);
    DropFile(NULL);
    CHECK_INT(filtered, 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, NULL), 1);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_FILE, NULL), 1);

    SDL_Quit();
}

/* Adds more events than the queue had before, so that it uses all of its free entries and allocates others. */
static bool QueueWorks(void)
{
    SDL_Event event;
    int i;

    for (i = 0; i < 20; ++i) {
        SDL_zero(event);
        event.type = SDL_EVENT_USER;
        event.user.code = i;
        if (SDL_PeepEvents(&event, 1, SDL_ADDEVENT, 0, 0) != 1) {
            return false;
        }
    }
    for (i = 0; i < 20; ++i) {
        if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_USER, SDL_EVENT_USER) != 1 || event.user.code != i) {
            return false;
        }
    }
    return !SDL_HasEvent(SDL_EVENT_USER);
}

/* What a filter does with the queue before it returns. The events in the test have the types SDL_EVENT_USER, SDL_EVENT_USER + 1 etc. */
typedef enum FilterAction
{
    ACTION_KEEP,
    ACTION_REJECT,
    ACTION_TAKE_AND_KEEP,
    ACTION_TAKE_AND_REJECT,
    ACTION_TAKE_WITH_NEXT,
    ACTION_TAKE_NEXT_AND_REJECT,
    ACTION_TAKE_FIRST,
    ACTION_FLUSH,
    ACTION_REPLACE,
    ACTION_MOVE_TO_END,
    ACTION_FILTER_IN_FILTER,
    NUM_ACTIONS
} FilterAction;

#define FILTERED_EVENTS 4

typedef struct FilterTest
{
    FilterAction actions[FILTERED_EVENTS];

    /* What the queue should contain now */
    Uint32 types[16];
    int num_types;
    int calls;
    bool failed;
} FilterTest;

static int FindType(const FilterTest *test, Uint32 type)
{
    for (int i = 0; i < test->num_types; ++i) {
        if (test->types[i] == type) {
            return i;
        }
    }
    return -1;
}

static void ExpectRemoval(FilterTest *test, Uint32 type)
{
    const int index = FindType(test, type);

    if (index >= 0) {
        --test->num_types;
        SDL_memmove(&test->types[index], &test->types[index + 1], (test->num_types - index) * sizeof(test->types[0]));
    }
}

static void TakeType(FilterTest *test, Uint32 type)
{
    SDL_Event event;

    if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, type, type) != ((FindType(test, type) >= 0) ? 1 : 0)) {
        test->failed = true;
    }
    ExpectRemoval(test, type);
}

static void AddType(FilterTest *test, Uint32 type)
{
    SDL_Event event;

    /* SDL_PushEvent() would call the event filter */
    SDL_zero(event);
    event.type = type;
    REQUIRE(SDL_PeepEvents(&event, 1, SDL_ADDEVENT, 0, 0) == 1);
    test->types[test->num_types++] = type;
}

static bool SDLCALL RejectOddTypes(void *userdata, SDL_Event *event)
{
    if (event->type & 1) {
        ExpectRemoval((FilterTest *)userdata, event->type);
        return false;
    }
    return true;
}

static bool SDLCALL ChangeQueue(void *userdata, SDL_Event *event)
{
    FilterTest *test = (FilterTest *)userdata;
    const Uint32 type = event->type;
    const int index = (int)(type - SDL_EVENT_USER);
    const FilterAction action = (index >= 0 && index < FILTERED_EVENTS) ? test->actions[index] : ACTION_KEEP;
    bool result = true;

    /* Each event that was in the queue at the start is passed once and in order, unless it was taken out before */
    if (index < test->calls || index >= FILTERED_EVENTS || FindType(test, type) < 0) {
        /* This could go on forever */
        printf("the filter was called for event %d after %d with the actions %d, %d, %d, %d\n", index, test->calls - 1,
               test->actions[0], test->actions[1], test->actions[2], test->actions[3]);
        exit(1);
    }
    for (int i = test->calls; i < index; ++i) {
        if (FindType(test, SDL_EVENT_USER + i) >= 0) {
            test->failed = true;
        }
    }
    test->calls = index + 1;

    switch (action) {
    case ACTION_REJECT:
        result = false;
        break;
    case ACTION_TAKE_AND_KEEP:
        TakeType(test, type);
        break;
    case ACTION_TAKE_AND_REJECT:
        TakeType(test, type);
        result = false;
        break;
    case ACTION_TAKE_WITH_NEXT:
        TakeType(test, type);
        TakeType(test, type + 1);
        result = false;
        break;
    case ACTION_TAKE_NEXT_AND_REJECT:
        TakeType(test, type + 1);
        result = false;
        break;
    case ACTION_TAKE_FIRST:
        TakeType(test, test->types[0]);
        break;
    case ACTION_FLUSH:
        SDL_FlushEvents(SDL_EVENT_USER, SDL_EVENT_LAST);
        test->num_types = 0;
        result = false;
        break;
    case ACTION_REPLACE:
        AddType(test, SDL_EVENT_USER + 100 + index);
        result = false;
        break;
    case ACTION_MOVE_TO_END:
        /* The new events aren't the one that is rejected */
        TakeType(test, type);
        AddType(test, SDL_EVENT_USER + 200 + index);
        AddType(test, SDL_EVENT_USER + 300 + index);
        result = false;
        break;
    case ACTION_FILTER_IN_FILTER:
        SDL_FilterEvents(RejectOddTypes, test);
        break;
    default:
        break;
    }
    if (!result) {
        ExpectRemoval(test, type);
    }
    return result;
}

static void CheckFilterActions(int combination, bool event_filter)
{
    FilterTest test;
    SDL_Event events[SDL_arraysize(test.types) + 1];
    int i, count, rest = combination;

    SDL_zero(test);
    for (i = 0; i < FILTERED_EVENTS; ++i) {
        test.actions[i] = (FilterAction)(rest % NUM_ACTIONS);
        rest /= NUM_ACTIONS;
        AddType(&test, SDL_EVENT_USER + i);
    }

    if (event_filter) {
        SDL_SetEventFilter(ChangeQueue, &test);
        SDL_SetEventFilter(NULL, NULL);
    } else {
        SDL_FilterEvents(ChangeQueue, &test);
    }

    for (i = test.calls; i < FILTERED_EVENTS; ++i) {
        if (FindType(&test, SDL_EVENT_USER + i) >= 0) {
            test.failed = true;
        }
    }
    count = SDL_PeepEvents(events, SDL_arraysize(events), SDL_GETEVENT, SDL_EVENT_USER, SDL_EVENT_LAST);
    if (count != test.num_types) {
        test.failed = true;
    } else {
        for (i = 0; i < count; ++i) {
            if (events[i].type != test.types[i]) {
                test.failed = true;
            }
        }
    }
    if (test.failed) {
        printf("%s with a filter that does %d, %d, %d, %d: %d events are left, expected %d\n",
               event_filter ? "SDL_SetEventFilter()" : "SDL_FilterEvents()",
               test.actions[0], test.actions[1], test.actions[2], test.actions[3], count, test.num_types);
    }
    REQUIRE(!test.failed);
    REQUIRE(QueueWorks());
}

/* An event that the filter had taken out of the queue was removed a second time, and the ones after it were lost. */
static void filter_changes_queue(void)
{
    int combination, num_combinations = 1;

    REQUIRE(SDL_Init(SDL_INIT_EVENTS));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    for (int i = 0; i < FILTERED_EVENTS; ++i) {
        num_combinations *= NUM_ACTIONS;
    }
    for (combination = 0; combination < num_combinations; ++combination) {
        CheckFilterActions(combination, false);
        CheckFilterActions(combination, true);
    }
    SDL_Quit();
}

static bool SDLCALL PollInFilter(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_USER) {
        SDL_Event polled;

        ++*(int *)userdata;
        CHECK(SDL_PollEvent(&polled));
        CHECK_INT(polled.type, SDL_EVENT_USER);
        return false;
    }
    return true;
}

static void filter_polls_events(void)
{
    for (int i = 0; i < 2; ++i) {
        int calls = 0;

        REQUIRE(SDL_Init(SDL_INIT_EVENTS));
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

        PushUserEvent(NULL);
        if (i == 0) {
            SDL_FilterEvents(PollInFilter, &calls);
        } else {
            SDL_SetEventFilter(PollInFilter, &calls);
            SDL_SetEventFilter(NULL, NULL);
        }
        CHECK_INT(calls, 1);
        CHECK(!SDL_HasEvent(SDL_EVENT_USER));

        CHECK(QueueWorks());

        /* This frees the entries of the queue */
        SDL_Quit();
    }
}

typedef struct QuitInFilterTest
{
    bool restart;
    bool result;
    int calls;
} QuitInFilterTest;

static bool SDLCALL QuitInFilter(void *userdata, SDL_Event *event)
{
    QuitInFilterTest *test = (QuitInFilterTest *)userdata;

    if (test->calls++ == 0) {
        SDL_QuitSubSystem(SDL_INIT_EVENTS);
        if (test->restart) {
            REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
            PushUserEvent(NULL);
        }
        return test->result;
    }
    return true;
}

/* The entries of the queue were used after they had been freed. */
static void filter_quits_events(void)
{
    for (int i = 0; i < 8; ++i) {
        QuitInFilterTest test;

        SDL_zero(test);
        test.restart = (i & 1) != 0;
        test.result = (i & 2) != 0;

        REQUIRE(SDL_Init(SDL_INIT_EVENTS));
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        for (int j = 0; j < 3; ++j) {
            PushUserEvent(NULL);
        }
        if (i & 4) {
            SDL_SetEventFilter(QuitInFilter, &test);
            SDL_SetEventFilter(NULL, NULL);
        } else {
            SDL_FilterEvents(QuitInFilter, &test);
        }
        CHECK_INT(test.calls, 1);

        if (test.restart) {
            /* Only the event that was pushed after the restart is in the queue */
            CHECK_INT(TakeEvents(SDL_EVENT_USER, NULL), 1);
        } else {
            CHECK(!SDL_WasInit(SDL_INIT_EVENTS));
            REQUIRE(SDL_InitSubSystem(SDL_INIT_EVENTS));
            CHECK_INT(TakeEvents(SDL_EVENT_USER, NULL), 0);
        }
        PushUserEvent(NULL);
        CHECK_INT(TakeEvents(SDL_EVENT_USER, NULL), 1);
        SDL_Quit();
    }
}

static void drop_window_events(void)
{
    SDL_PropertiesID props;
    SDL_Window *target;
    SDL_Window *dragged;
    SDL_Renderer *renderer;
    SDL_Event event;
    char desc[256];

    InitWaitingVideo(NULL);

    target = SDL_CreateWindow("target", 200, 200, 0);
    REQUIRE(target != NULL);

    props = SDL_CreateProperties();
    REQUIRE(props != 0);
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "dragged");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 100);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, 100);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_DOCKABLE_BOOLEAN, true);
    dragged = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    REQUIRE(dragged != NULL);
    CHECK(dragged->dockable);
    CHECK(!target->dockable);

    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(SDL_SendDropPosition(target, 12.5f, 34.5f, dragged));
    CHECK(SDL_SendDropWindow(target, dragged));
    CHECK(SDL_SendDropComplete(target));

    SDL_zero(event);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_BEGIN, &event), 1);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(target));
    CHECK_INT(event.drop.dropWindowID, 0);

    SDL_zero(event);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_POSITION, &event), 1);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(target));
    CHECK_INT(event.drop.dropWindowID, SDL_GetWindowID(dragged));
    CHECK(event.drop.x == 12.5f);
    CHECK(event.drop.y == 34.5f);

    SDL_zero(event);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_WINDOW, &event), 1);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(target));
    CHECK_INT(event.drop.dropWindowID, SDL_GetWindowID(dragged));
    CHECK(event.drop.x == 12.5f);
    CHECK(event.drop.y == 34.5f);
    CHECK_INT(SDL_GetWindowIDFromEvent(&event), SDL_GetWindowID(target));
    CHECK(SDL_GetWindowFromEvent(&event) == target);
    CHECK(SDL_GetEventDescription(&event, desc, sizeof(desc)) > 0);

    renderer = SDL_CreateRenderer(target, "software");
    if (renderer) {
        CHECK(SDL_SetRenderLogicalPresentation(renderer, 100, 100, SDL_LOGICAL_PRESENTATION_STRETCH));
        CHECK(SDL_ConvertEventToRenderCoordinates(renderer, &event));
        CHECK(event.drop.x == 6.25f);
        CHECK(event.drop.y == 17.25f);
        SDL_DestroyRenderer(renderer);
    }

    SDL_zero(event);
    CHECK_INT(TakeEvents(SDL_EVENT_DROP_COMPLETE, &event), 1);
    CHECK_INT(event.drop.windowID, SDL_GetWindowID(target));
    CHECK_INT(event.drop.dropWindowID, 0);

    SDL_DestroyWindow(dragged);
    SDL_DestroyWindow(target);
    SDL_Quit();
}

/* Releasing the same key on two keyboards must deliver both SDL_EVENT_KEY_UP events (libsdl-org/SDL#12920) */
static bool SDLCALL RemoveKeyboardOnKeyUp(void *userdata, SDL_Event *event)
{
    if (event->type == SDL_EVENT_KEY_UP && event->key.which == *(SDL_KeyboardID *)userdata) {
        SDL_RemoveKeyboard(event->key.which);
    }
    return true;
}

static void multi_keyboard_simultaneous_release(void)
{
    const SDL_KeyboardID kbd1 = 0x0001004fu;
    const SDL_KeyboardID kbd2 = 0x01b509c1u;
    SDL_Window *window;
    SDL_Event event;
    const bool *state;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("multi_kbd", 100, 100, 0);
    REQUIRE(window != NULL);
    SDL_SetKeyboardFocus(window);

    SDL_AddKeyboard(kbd1, "Keyboard 1");
    SDL_AddKeyboard(kbd2, "Keyboard 2");
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* Press W on kbd1, then W on kbd2 */
    CHECK(SDL_SendKeyboardKey(1, kbd1, 0x11, SDL_SCANCODE_W, true));
    CHECK(SDL_SendKeyboardKey(2, kbd2, 0x11, SDL_SCANCODE_W, true));
    /* Repeat on kbd1 should still be marked as repeat */
    CHECK(SDL_SendKeyboardKey(3, kbd1, 0x11, SDL_SCANCODE_W, true));

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1);
    CHECK_INT(event.type, SDL_EVENT_KEY_DOWN);
    CHECK_INT((int)event.key.which, (int)kbd1);
    CHECK(!event.key.repeat);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1);
    CHECK_INT(event.type, SDL_EVENT_KEY_DOWN);
    CHECK_INT((int)event.key.which, (int)kbd2);
    CHECK(!event.key.repeat);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1);
    CHECK_INT(event.type, SDL_EVENT_KEY_DOWN);
    CHECK_INT((int)event.key.which, (int)kbd1);
    CHECK(event.key.repeat);

    /* Release W on kbd2: kbd2 gets KEY_UP, global keystate stays pressed while kbd1 holds W */
    CHECK(SDL_SendKeyboardKey(4, kbd2, 0x11, SDL_SCANCODE_W, false));
    state = SDL_GetKeyboardState(NULL);
    CHECK(state[SDL_SCANCODE_W]);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1);
    CHECK_INT(event.type, SDL_EVENT_KEY_UP);
    CHECK_INT((int)event.key.which, (int)kbd2);

    /* Release W on kbd1: kbd1 must ALSO get KEY_UP and global keystate clears */
    CHECK(SDL_SendKeyboardKey(5, kbd1, 0x11, SDL_SCANCODE_W, false));
    CHECK(!state[SDL_SCANCODE_W]);

    REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP) == 1);
    CHECK_INT(event.type, SDL_EVENT_KEY_UP);
    CHECK_INT((int)event.key.which, (int)kbd1);

    /* Duplicate release must still be ignored */
    CHECK(!SDL_SendKeyboardKey(6, kbd1, 0x11, SDL_SCANCODE_W, false));
    CHECK_INT(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP), 0);

    /* Modifiers stay active while the other keyboard still holds the modifier key */
    CHECK(SDL_SendKeyboardKey(7, kbd1, 0x2a, SDL_SCANCODE_LSHIFT, true));
    CHECK(SDL_SendKeyboardKey(8, kbd2, 0x2a, SDL_SCANCODE_LSHIFT, true));
    CHECK((SDL_GetModState() & SDL_KMOD_LSHIFT) != 0);
    CHECK(SDL_SendKeyboardKey(9, kbd2, 0x2a, SDL_SCANCODE_LSHIFT, false));
    CHECK((SDL_GetModState() & SDL_KMOD_LSHIFT) != 0);
    CHECK(SDL_SendKeyboardKey(10, kbd1, 0x2a, SDL_SCANCODE_LSHIFT, false));
    CHECK((SDL_GetModState() & SDL_KMOD_LSHIFT) == 0);

    /* Losing focus must release the key on each keyboard that pressed it,
       including devices beyond the inline slots. */
    {
        bool released[10] = { false };
        for (int i = 0; i < 10; ++i) {
            CHECK(SDL_SendKeyboardKey(11, (SDL_KeyboardID)(100 + i), 0x11, SDL_SCANCODE_W, true));
        }
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        REQUIRE(SDL_SetKeyboardFocus(NULL));
        CHECK(!state[SDL_SCANCODE_W]);
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_UP, SDL_EVENT_KEY_UP) == 1) {
            REQUIRE(event.key.which >= 100 && event.key.which < 110);
            CHECK(!released[event.key.which - 100]);
            CHECK_INT(event.key.scancode, SDL_SCANCODE_W);
            released[event.key.which - 100] = true;
        }
        for (int i = 0; i < 10; ++i) {
            CHECK(released[i]);
        }
        REQUIRE(SDL_SetKeyboardFocus(window));
    }

    /* Removing a keyboard while it holds a key releases the key cleanly */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    CHECK(SDL_SendKeyboardKey(11, kbd1, 0x1e, SDL_SCANCODE_A, true));
    CHECK(state[SDL_SCANCODE_A]);
    {
        SDL_KeyboardID removed = kbd1;
        REQUIRE(SDL_AddEventWatch(RemoveKeyboardOnKeyUp, &removed));
        SDL_RemoveKeyboard(kbd1);
        SDL_RemoveEventWatch(RemoveKeyboardOnKeyUp, &removed);
        REQUIRE(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEYBOARD_REMOVED, SDL_EVENT_KEYBOARD_REMOVED) == 1);
        CHECK_INT(event.kdevice.which, kbd1);
        CHECK_INT(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEYBOARD_REMOVED, SDL_EVENT_KEYBOARD_REMOVED), 0);
    }
    CHECK(!state[SDL_SCANCODE_A]);
    SDL_RemoveKeyboard(kbd2);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "notification_action_id", notification_action_id },
    { "register_all_events", register_all_events },
    { "disable_first_events_in_two_threads", disable_first_events_in_two_threads },
    { "events_quit_during_push", events_quit_during_push },
    { "wait_window_destroyed_by_callback", wait_window_destroyed_by_callback },
    { "wait_video_quit_by_callback", wait_video_quit_by_callback },
    { "wait_video_quit_in_wait", wait_video_quit_in_wait },
    { "window_destroyed_during_wakeup", window_destroyed_during_wakeup },
    { "window_destroyed_in_wait_during_wakeup", window_destroyed_in_wait_during_wakeup },
    { "window_recreated_in_wait_during_wakeup", window_recreated_in_wait_during_wakeup },
    { "push_event_while_video_quits", push_event_while_video_quits },
    { "events_quit_during_event_watch", events_quit_during_event_watch },
    { "event_watch_waits_for_late_callback", event_watch_waits_for_late_callback },
    { "event_watch_queues_late_callback", event_watch_queues_late_callback },
    { "event_filter_waits_for_late_callback", event_filter_waits_for_late_callback },
    { "filter_events_waits_for_callback", filter_events_waits_for_callback },
    { "event_watch_waits_for_callback_after_quit", event_watch_waits_for_callback_after_quit },
    { "callback_queued_after_events_quit", callback_queued_after_events_quit },
    { "filter_events_waits_for_callback_after_quit", filter_events_waits_for_callback_after_quit },
    { "callbacks_after_cancel", callbacks_after_cancel },
    { "event_watch_waits_for_quitting_callback", event_watch_waits_for_quitting_callback },
    { "drop_with_unwanted_events", drop_with_unwanted_events },
    { "drop_begin_disabled", drop_begin_disabled },
    { "drop_window_events", drop_window_events },
    { "filter_changes_queue", filter_changes_queue },
    { "filter_polls_events", filter_polls_events },
    { "filter_quits_events", filter_quits_events },
    { "multi_keyboard_simultaneous_release", multi_keyboard_simultaneous_release },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
