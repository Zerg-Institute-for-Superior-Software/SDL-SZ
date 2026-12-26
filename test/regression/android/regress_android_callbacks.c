/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Host-compiled white-box regression tests for Android ALooper + AChoreographer
 * SDLMain callback pacing (#96 / PR #188). */

#include "SDL_internal.h"
#include "../regression.h"

#undef SDL_PLATFORM_LINUX
#define SDL_PLATFORM_ANDROID 1
#define SDL_VIDEO_DISABLED 1
#define SDL_AUDIO_DISABLED 1

/* Rename symbols colliding with SDL3-static's generic callback implementation. */
#undef SDL_EnterAppMainCallbacks
#undef SDL_MainCallbacksSawEventTerminating
#define SDL_EnterAppMainCallbacks            AndroidTest_EnterAppMainCallbacks
#define SDL_MainCallbacksSawEventTerminating AndroidTest_MainCallbacksSawEventTerminating

/* Intercept dynamic Choreographer resolution for deterministic host testing. */
static void *TestResolveChoreographerSym(void *handle, const char *name);
#define SDL_ANDROID_CHOREOGRAPHER_NO_DLOPEN 1
#define SDL_ANDROID_CHOREOGRAPHER_RESOLVER(handle, name) TestResolveChoreographerSym((handle), (name))

/* Minimal fake Android_SetMainCallbackWakeup hook. */
static void (*g_registered_wakeup)(void) = NULL;
void Android_SetMainCallbackWakeup(void (*callback)(void))
{
    g_registered_wakeup = callback;
}

#include "../../../src/main/android/SDL_sysmain_callbacks.c"

/* Fake ALooper + AChoreographer harness */
struct ALooper
{
    int refcount;
    int wake_count;
    int poll_count;
    int last_timeout_ms;
    bool fail_next_poll;
};

static struct ALooper g_fake_looper;
static bool g_prepare_fails = false;
static int g_fake_choreographer_dummy = 0;

static bool g_have_get_instance = false;
static bool g_have_post64 = false;
static bool g_have_post32 = false;
static bool g_get_instance_returns_null = false;

static int g_post64_calls = 0;
static int g_post32_calls = 0;
static SDL_AChoreographer_frameCallback64 g_pending_cb64 = NULL;
static SDL_AChoreographer_frameCallback g_pending_cb32 = NULL;
static void *g_pending_cb_data = NULL;

static void (*g_on_poll_hook)(int timeoutMillis) = NULL;

static void ResetHarness(void)
{
    SDL_zero(g_fake_looper);
    g_prepare_fails = false;
    g_have_get_instance = false;
    g_have_post64 = false;
    g_have_post32 = false;
    g_get_instance_returns_null = false;
    g_post64_calls = 0;
    g_post32_calls = 0;
    g_pending_cb64 = NULL;
    g_pending_cb32 = NULL;
    g_pending_cb_data = NULL;
    g_on_poll_hook = NULL;
    g_registered_wakeup = NULL;
}

ALooper *ALooper_prepare(int opts)
{
    CHECK_INT(opts, ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (g_prepare_fails) {
        return NULL;
    }
    return &g_fake_looper;
}

void ALooper_acquire(ALooper *looper)
{
    REQUIRE(looper == &g_fake_looper);
    looper->refcount++;
}

void ALooper_release(ALooper *looper)
{
    REQUIRE(looper == &g_fake_looper);
    CHECK(looper->refcount > 0);
    looper->refcount--;
}

void ALooper_wake(ALooper *looper)
{
    REQUIRE(looper == &g_fake_looper);
    CHECK(looper->refcount > 0);
    looper->wake_count++;
}

static bool g_skip_choreo_delivery = false;
static bool g_quit_on_background_event = false;

int ALooper_pollOnce(int timeoutMillis, int *outFd, int *outEvents, void **outData)
{
    (void)outFd;
    (void)outEvents;
    (void)outData;

    g_fake_looper.poll_count++;
    g_fake_looper.last_timeout_ms = timeoutMillis;

    if (g_fake_looper.fail_next_poll) {
        g_fake_looper.fail_next_poll = false;
        return ALOOPER_POLL_ERROR;
    }

    if (g_on_poll_hook) {
        g_on_poll_hook(timeoutMillis);
    }

    if (!g_skip_choreo_delivery && g_pending_cb64) {
        SDL_AChoreographer_frameCallback64 cb = g_pending_cb64;
        void *data = g_pending_cb_data;
        g_pending_cb64 = NULL;
        g_pending_cb_data = NULL;
        cb(16666666, data);
        return ALOOPER_POLL_CALLBACK;
    }

    if (!g_skip_choreo_delivery && g_pending_cb32) {
        SDL_AChoreographer_frameCallback cb = g_pending_cb32;
        void *data = g_pending_cb_data;
        g_pending_cb32 = NULL;
        g_pending_cb_data = NULL;
        cb(16666666L, data);
        return ALOOPER_POLL_CALLBACK;
    }

    /* Prevent infinite spin if a bug ignores early quit in VSync mode */
    if (g_skip_choreo_delivery && g_fake_looper.poll_count >= 3) {
        return ALOOPER_POLL_ERROR;
    }

    return (timeoutMillis < 0) ? ALOOPER_POLL_WAKE : ALOOPER_POLL_TIMEOUT;
}

static SDL_AChoreographer *Fake_AChoreographer_getInstance(void)
{
    if (g_get_instance_returns_null) {
        return NULL;
    }
    return (SDL_AChoreographer *)&g_fake_choreographer_dummy;
}

static void Fake_AChoreographer_postFrameCallback64(SDL_AChoreographer *choreographer, SDL_AChoreographer_frameCallback64 cb, void *data)
{
    REQUIRE(choreographer == (SDL_AChoreographer *)&g_fake_choreographer_dummy);
    g_post64_calls++;
    g_pending_cb64 = cb;
    g_pending_cb_data = data;
}

static void Fake_AChoreographer_postFrameCallback32(SDL_AChoreographer *choreographer, SDL_AChoreographer_frameCallback cb, void *data)
{
    REQUIRE(choreographer == (SDL_AChoreographer *)&g_fake_choreographer_dummy);
    g_post32_calls++;
    g_pending_cb32 = cb;
    g_pending_cb_data = data;
}

static void *TestResolveChoreographerSym(void *handle, const char *name)
{
    (void)handle;
    if (SDL_strcmp(name, "AChoreographer_getInstance") == 0 && g_have_get_instance) {
        union { PFN_AChoreographer_getInstance fn; void *ptr; } u;
        u.fn = Fake_AChoreographer_getInstance;
        return u.ptr;
    }
    if (SDL_strcmp(name, "AChoreographer_postFrameCallback64") == 0 && g_have_post64) {
        union { PFN_AChoreographer_postFrameCallback64 fn; void *ptr; } u;
        u.fn = Fake_AChoreographer_postFrameCallback64;
        return u.ptr;
    }
    if (SDL_strcmp(name, "AChoreographer_postFrameCallback") == 0 && g_have_post32) {
        union { PFN_AChoreographer_postFrameCallback fn; void *ptr; } u;
        u.fn = Fake_AChoreographer_postFrameCallback32;
        return u.ptr;
    }
    return NULL;
}

typedef struct TestAppState
{
    int target_iters;
    int iters;
    int events;
    bool quit_called;
    SDL_AppResult quit_result;
    void (*on_iter)(struct TestAppState *st);
} TestAppState;

static TestAppState g_app_state;

static SDL_AppResult SDLCALL TestAppInit(void **appstate, int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    *appstate = &g_app_state;
    return SDL_APP_CONTINUE;
}

static SDL_AppResult SDLCALL TestAppIterate(void *appstate)
{
    TestAppState *st = (TestAppState *)appstate;
    st->iters++;
    if (st->on_iter) {
        st->on_iter(st);
    }
    if (st->iters >= st->target_iters) {
        return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
}

static SDL_AppResult SDLCALL TestAppEvent(void *appstate, SDL_Event *event)
{
    TestAppState *st = (TestAppState *)appstate;
    (void)event;
    st->events++;
    return SDL_APP_CONTINUE;
}

static void SDLCALL TestAppQuit(void *appstate, SDL_AppResult result)
{
    TestAppState *st = (TestAppState *)appstate;
    st->quit_called = true;
    st->quit_result = result;
}

static void choreographer64_vsync_pacing(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 4;
    g_have_get_instance = true;
    g_have_post64 = true;
    g_have_post32 = true;

    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "");
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, "0");

    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 4);
    CHECK(g_app_state.quit_called);
    CHECK_INT(g_app_state.quit_result, SDL_APP_SUCCESS);
    // First iteration runs immediately, then 3 VSync frames via postFrameCallback64.
    CHECK_INT(g_post64_calls, 3);
    CHECK_INT(g_post32_calls, 0);
    CHECK_INT(g_fake_looper.poll_count, 3);
    CHECK_INT(g_fake_looper.last_timeout_ms, -1);
    // In-looper AChoreographer callbacks must NOT call ALooper_wake on the looper thread
    // (only the initial MainCallbackRateHintChanged registration wakes once).
    CHECK_INT(g_fake_looper.wake_count, 1);
    CHECK_INT(g_fake_looper.refcount, 0);
    CHECK(g_registered_wakeup == NULL);

    // Late/stale Choreographer callback after teardown must be a safe no-op (no UAF/crash).
    Android_ChoreographerFrameCallback64(99999999, (void *)(uintptr_t)1);
    CHECK_INT(g_fake_looper.refcount, 0);
    SDL_ResetHints();
}

static void choreographer32_fallback_pacing(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 3;
    g_have_get_instance = true;
    g_have_post64 = false;
    g_have_post32 = true;

    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "vsync");

    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 3);
    CHECK_INT(g_post64_calls, 0);
    CHECK_INT(g_post32_calls, 2);
    CHECK_INT(g_fake_looper.refcount, 0);
    SDL_ResetHints();
}

static void legacy_fallback_without_choreographer(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 3;
    g_have_get_instance = false;
    g_have_post64 = false;
    g_have_post32 = false;

    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 3);
    CHECK_INT(g_post64_calls, 0);
    CHECK_INT(g_post32_calls, 0);
    // Legacy fallback polls ALooper non-blockingly (timeout=0) between iterations.
    CHECK_INT(g_fake_looper.poll_count, 2);
    CHECK_INT(g_fake_looper.last_timeout_ms, 0);
    CHECK_INT(g_fake_looper.refcount, 0);
    SDL_ResetHints();
}

static void OnIterSwitchRates(TestAppState *st)
{
    if (st->iters == 1) {
        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent:25");
    } else if (st->iters == 2) {
        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent");
    } else if (st->iters == 3) {
        // Test extreme edge values: NaN, negative, tiny Hz (overflow clamp), and fast Hz
        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "NaN");
        SDL_LockSpinlock(&g_rate_lock);
        CHECK_INT(g_rate_mode, ANDROID_CALLBACK_MODE_VSYNC);
        SDL_UnlockSpinlock(&g_rate_lock);

        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "-50");
        SDL_LockSpinlock(&g_rate_lock);
        CHECK_INT(g_rate_mode, ANDROID_CALLBACK_MODE_VSYNC);
        SDL_UnlockSpinlock(&g_rate_lock);

        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "1e-12");
        SDL_LockSpinlock(&g_rate_lock);
        CHECK_INT(g_rate_mode, ANDROID_CALLBACK_MODE_FIXED_RATE);
        CHECK(g_callback_rate_increment_ns == SDL_MS_TO_NS((Uint64)SDL_MAX_SINT32));
        SDL_UnlockSpinlock(&g_rate_lock);

        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "10000");
        SDL_LockSpinlock(&g_rate_lock);
        CHECK_INT(g_rate_mode, ANDROID_CALLBACK_MODE_FIXED_RATE);
        CHECK(g_callback_rate_increment_ns > 0);
        SDL_UnlockSpinlock(&g_rate_lock);
    }
}

static void hint_rate_waitevent_and_numeric_clamping(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 5;
    g_app_state.on_iter = OnIterSwitchRates;
    g_have_get_instance = true;
    g_have_post64 = true;

    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent:10");
    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 5);
    CHECK_INT(g_fake_looper.refcount, 0);
    SDL_ResetHints();
}

static void OnIterFailNextPoll(TestAppState *st)
{
    // Verify Android_Wake_SDLThread is safe and acquires/releases cleanly during execution.
    Android_Wake_SDLThread();
    CHECK(g_fake_looper.wake_count > 0);
    CHECK_INT(g_fake_looper.refcount, 1);

    if (st->iters == 1) {
        g_fake_looper.fail_next_poll = true;
    }
}

static void external_wake_and_looper_error(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    // Safe before enter
    Android_Wake_SDLThread();
    CHECK_INT(g_fake_looper.wake_count, 0);

    SDL_zero(g_app_state);
    g_app_state.target_iters = 5;
    g_app_state.on_iter = OnIterFailNextPoll;
    g_have_get_instance = true;
    g_have_post64 = true;

    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 1);
    CHECK_INT(g_app_state.iters, 1);
    CHECK(g_app_state.quit_called);
    CHECK_INT(g_app_state.quit_result, SDL_APP_FAILURE);
    CHECK_INT(g_fake_looper.refcount, 0);

    // Safe after teardown (must not touch released ALooper)
    const int wakes_after = g_fake_looper.wake_count;
    Android_Wake_SDLThread();
    CHECK_INT(g_fake_looper.wake_count, wakes_after);
    SDL_ResetHints();
}

static void external_runloop_hint(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 2;
    g_have_get_instance = true;
    g_have_post64 = true;

    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, "1");
    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEvent, TestAppQuit);
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 0);
    CHECK_INT(g_fake_looper.poll_count, 0);
    CHECK(!g_app_state.quit_called);

    // Host drives callbacks explicitly and tears down cleanly.
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_CONTINUE);
    CHECK_INT(SDL_IterateMainCallbacks(true), SDL_APP_SUCCESS);
    SDL_QuitMainCallbacks(SDL_APP_SUCCESS);
    CHECK(g_app_state.quit_called);
    CHECK_INT(g_app_state.iters, 2);
    SDL_ResetHints();
}

static void OnPollEarlyBackgroundWake(int timeoutMillis)
{
    (void)timeoutMillis;
    if (g_fake_looper.poll_count == 1) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
        SDL_PushEvent(&ev);
    }
}

static SDL_AppResult SDLCALL TestAppEventCheckQuit(void *appstate, SDL_Event *event)
{
    TestAppState *st = (TestAppState *)appstate;
    st->events++;
    if (g_quit_on_background_event && event && event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
}

static void early_wakeup_event_quit(void)
{
    char *argv[] = { "test", NULL };

    ResetHarness();
    SDL_zero(g_app_state);
    g_app_state.target_iters = 5;
    g_have_get_instance = true;
    g_have_post64 = true;
    g_skip_choreo_delivery = true;
    g_quit_on_background_event = true;
    g_on_poll_hook = OnPollEarlyBackgroundWake;

    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "vsync");
    const int exit_code = AndroidTest_EnterAppMainCallbacks(1, argv, TestAppInit, TestAppIterate, TestAppEventCheckQuit, TestAppQuit);
    g_skip_choreo_delivery = false;
    g_quit_on_background_event = false;
    CHECK_INT(exit_code, 0);
    CHECK_INT(g_app_state.iters, 1);
    CHECK_INT(g_fake_looper.poll_count, 1);
    CHECK(g_app_state.quit_called);
    CHECK_INT(g_app_state.quit_result, SDL_APP_SUCCESS);
    CHECK_INT(g_fake_looper.refcount, 0);
    SDL_ResetHints();
}

static const RegressionCase cases[] = {
    { "choreographer64_vsync_pacing", choreographer64_vsync_pacing },
    { "choreographer32_fallback_pacing", choreographer32_fallback_pacing },
    { "legacy_fallback_without_choreographer", legacy_fallback_without_choreographer },
    { "hint_rate_waitevent_and_numeric_clamping", hint_rate_waitevent_and_numeric_clamping },
    { "external_wake_and_looper_error", external_wake_and_looper_error },
    { "external_runloop_hint", external_runloop_hint },
    { "early_wakeup_event_quit", early_wakeup_event_quit },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
