/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     be misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#include "SDL_internal.h"
#include "SDL_sysmain_callbacks.h"
#include "../SDL_main_callbacks.h"
#include "../../core/android/SDL_android.h"

#include <android/looper.h>
#include <dlfcn.h>

typedef struct SDL_AChoreographer SDL_AChoreographer;
typedef void (*SDL_AChoreographer_frameCallback)(long frameTimeNanos, void *data);
typedef void (*SDL_AChoreographer_frameCallback64)(Sint64 frameTimeNanos, void *data);
typedef SDL_AChoreographer *(*PFN_AChoreographer_getInstance)(void);
typedef void (*PFN_AChoreographer_postFrameCallback)(SDL_AChoreographer *choreographer, SDL_AChoreographer_frameCallback callback, void *data);
typedef void (*PFN_AChoreographer_postFrameCallback64)(SDL_AChoreographer *choreographer, SDL_AChoreographer_frameCallback64 callback, void *data);

typedef enum AndroidCallbackRateMode
{
    ANDROID_CALLBACK_MODE_VSYNC = 0,
    ANDROID_CALLBACK_MODE_WAITEVENT = 1,
    ANDROID_CALLBACK_MODE_FIXED_RATE = 2
} AndroidCallbackRateMode;

typedef struct AndroidChoreographerAPI
{
    void *lib_handle;
    PFN_AChoreographer_getInstance getInstance;
    PFN_AChoreographer_postFrameCallback postFrameCallback;
    PFN_AChoreographer_postFrameCallback64 postFrameCallback64;
} AndroidChoreographerAPI;

static SDL_SpinLock g_looper_lock = 0;
static ALooper *g_looper = NULL;
static SDL_ThreadID g_looper_thread_id = 0;

static SDL_SpinLock g_rate_lock = 0;
static AndroidCallbackRateMode g_rate_mode = ANDROID_CALLBACK_MODE_VSYNC;
static int g_waitevent_timeout_ms = -1;
static Uint64 g_callback_rate_increment_ns = 0;
static bool g_rate_changed = false;

static SDL_AtomicInt g_session_gen = { 0 };
static SDL_AtomicInt g_frame_due = { 0 };
static SDL_AtomicInt g_choreographer_pending = { 0 };
static SDL_AtomicInt g_saw_terminating = { 0 };

#ifndef SDL_ANDROID_CHOREOGRAPHER_RESOLVER
static void *Android_ResolveChoreographerSym(void *handle, const char *name)
{
    void *sym = dlsym(RTLD_DEFAULT, name);
    if (!sym && handle) {
        sym = dlsym(handle, name);
    }
    return sym;
}
#define SDL_ANDROID_CHOREOGRAPHER_RESOLVER(handle, name) Android_ResolveChoreographerSym((handle), (name))
#endif

static void Android_LoadChoreographer(AndroidChoreographerAPI *api)
{
    SDL_zero(*api);
#ifndef SDL_ANDROID_CHOREOGRAPHER_NO_DLOPEN
    api->lib_handle = dlopen("libandroid.so", RTLD_LAZY | RTLD_LOCAL);
#endif
    api->getInstance = (PFN_AChoreographer_getInstance)SDL_ANDROID_CHOREOGRAPHER_RESOLVER(api->lib_handle, "AChoreographer_getInstance");
    api->postFrameCallback64 = (PFN_AChoreographer_postFrameCallback64)SDL_ANDROID_CHOREOGRAPHER_RESOLVER(api->lib_handle, "AChoreographer_postFrameCallback64");
    api->postFrameCallback = (PFN_AChoreographer_postFrameCallback)SDL_ANDROID_CHOREOGRAPHER_RESOLVER(api->lib_handle, "AChoreographer_postFrameCallback");
}

static void Android_UnloadChoreographer(AndroidChoreographerAPI *api)
{
#ifndef SDL_ANDROID_CHOREOGRAPHER_NO_DLOPEN
    if (api->lib_handle) {
        dlclose(api->lib_handle);
        api->lib_handle = NULL;
    }
#else
    (void)api;
#endif
}

void Android_Wake_SDLThread(void)
{
    ALooper *looper = NULL;

    SDL_LockSpinlock(&g_looper_lock);
    looper = g_looper;
    if (looper) {
        ALooper_acquire(looper);
    }
    SDL_UnlockSpinlock(&g_looper_lock);

    if (looper) {
        ALooper_wake(looper);
        ALooper_release(looper);
    }
}

static void Android_OnChoreographerFrame(void *data)
{
    const int callback_gen = (int)(uintptr_t)data;
    if (callback_gen != SDL_GetAtomicInt(&g_session_gen)) {
        return;
    }

    SDL_SetAtomicInt(&g_choreographer_pending, 0);

    SDL_LockSpinlock(&g_rate_lock);
    const bool in_vsync = (g_rate_mode == ANDROID_CALLBACK_MODE_VSYNC);
    SDL_UnlockSpinlock(&g_rate_lock);
    if (!in_vsync) {
        return;
    }

    SDL_SetAtomicInt(&g_frame_due, 1);

    SDL_LockSpinlock(&g_looper_lock);
    const bool on_looper_thread = (g_looper != NULL && g_looper_thread_id == SDL_GetCurrentThreadID());
    SDL_UnlockSpinlock(&g_looper_lock);
    if (!on_looper_thread) {
        Android_Wake_SDLThread();
    }
}

static void Android_ChoreographerFrameCallback64(Sint64 frameTimeNanos, void *data)
{
    (void)frameTimeNanos;
    Android_OnChoreographerFrame(data);
}

static void Android_ChoreographerFrameCallback32(long frameTimeNanos, void *data)
{
    (void)frameTimeNanos;
    Android_OnChoreographerFrame(data);
}

static bool Android_PostChoreographerFrame(const AndroidChoreographerAPI *api, SDL_AChoreographer *choreographer, int session_gen)
{
    if (!choreographer) {
        return false;
    }

    if (!SDL_CompareAndSwapAtomicInt(&g_choreographer_pending, 0, 1)) {
        return true; // Already armed for the next VSync
    }

    void *token = (void *)(uintptr_t)(unsigned int)session_gen;
    if (api->postFrameCallback64) {
        api->postFrameCallback64(choreographer, Android_ChoreographerFrameCallback64, token);
        return true;
    }
    if (api->postFrameCallback) {
        api->postFrameCallback(choreographer, Android_ChoreographerFrameCallback32, token);
        return true;
    }

    SDL_SetAtomicInt(&g_choreographer_pending, 0);
    return false;
}

static void SDLCALL MainCallbackRateHintChanged(void *userdata, const char *name, const char *oldValue, const char *newValue)
{
    AndroidCallbackRateMode mode = ANDROID_CALLBACK_MODE_VSYNC;
    int waitevent_timeout_ms = -1;
    Uint64 rate_increment_ns = 0;

    (void)userdata;
    (void)name;
    (void)oldValue;

    if (newValue && *newValue) {
        const bool has_waitevent_timeout = (SDL_strncmp(newValue, "waitevent:", 10) == 0);
        if (has_waitevent_timeout || (SDL_strcmp(newValue, "waitevent") == 0)) {
            mode = ANDROID_CALLBACK_MODE_WAITEVENT;
            if (has_waitevent_timeout) {
                const int parsed = SDL_atoi(newValue + 10);
                waitevent_timeout_ms = (parsed < 0) ? -1 : parsed;
            } else {
                waitevent_timeout_ms = -1;
            }
        } else if ((SDL_strcmp(newValue, "vsync") == 0) || (SDL_strcmp(newValue, "choreographer") == 0)) {
            mode = ANDROID_CALLBACK_MODE_VSYNC;
        } else {
            const double callback_rate = SDL_atof(newValue);
            if (!SDL_isnan(callback_rate) && !SDL_isinf(callback_rate) && callback_rate > 0.0) {
                const double period_ns = (double)SDL_NS_PER_SECOND / callback_rate;
                const double max_period_ns = (double)SDL_MS_TO_NS((Uint64)SDL_MAX_SINT32);
                mode = ANDROID_CALLBACK_MODE_FIXED_RATE;
                if (period_ns >= max_period_ns) {
                    rate_increment_ns = SDL_MS_TO_NS((Uint64)SDL_MAX_SINT32);
                } else if (period_ns < 1.0) {
                    rate_increment_ns = 1;
                } else {
                    rate_increment_ns = (Uint64)period_ns;
                }
            }
        }
    }

    SDL_LockSpinlock(&g_rate_lock);
    g_rate_mode = mode;
    g_waitevent_timeout_ms = waitevent_timeout_ms;
    g_callback_rate_increment_ns = rate_increment_ns;
    g_rate_changed = true;
    SDL_UnlockSpinlock(&g_rate_lock);

    if (mode != ANDROID_CALLBACK_MODE_VSYNC) {
        SDL_SetAtomicInt(&g_frame_due, 0);
    }

    Android_Wake_SDLThread();
}

void SDL_MainCallbacksSawEventTerminating(SDL_AtomicInt *apprc)
{
    // If the app hasn't explicitly set a termination result, call it a success and be done with it.
    SDL_CompareAndSwapAtomicInt(apprc, SDL_APP_CONTINUE, SDL_APP_SUCCESS);
    SDL_SetAtomicInt(&g_saw_terminating, 1);
    Android_Wake_SDLThread();
}

static int Android_ComputePollTimeoutMs(Uint64 remaining_ns)
{
    const Uint64 ms = remaining_ns / SDL_NS_PER_MS;
    if (ms >= (Uint64)SDL_MAX_SINT32) {
        return SDL_MAX_SINT32;
    }
    return (int)ms;
}

int SDL_EnterAppMainCallbacks(int argc, char *argv[], SDL_AppInit_func appinit, SDL_AppIterate_func appiter, SDL_AppEvent_func appevent, SDL_AppQuit_func appquit)
{
    SDL_AppResult rc = SDL_InitMainCallbacks(argc, argv, appinit, appiter, appevent, appquit);
    ALooper *looper = NULL;
    AndroidChoreographerAPI choreo_api;
    SDL_AChoreographer *choreographer = NULL;
    bool hint_registered = false;
    int session_gen = 0;

    SDL_zero(choreo_api);

    if (rc != SDL_APP_CONTINUE) {
        goto end;
    }

    if (SDL_GetHintBoolean(SDL_HINT_MAIN_CALLBACK_EXTERNAL_RUNLOOP, false)) {
        // Host runloop takes ownership of driving SDL_IterateMainCallbacks() and SDL_QuitMainCallbacks().
        return 0;
    }

    looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (!looper) {
        SDL_SetError("Failed to prepare Android ALooper");
        rc = SDL_APP_FAILURE;
        goto end;
    }

    session_gen = SDL_AddAtomicInt(&g_session_gen, 1) + 1;
    if (session_gen == 0) {
        session_gen = SDL_AddAtomicInt(&g_session_gen, 1) + 1;
    }
    SDL_SetAtomicInt(&g_frame_due, 0);
    SDL_SetAtomicInt(&g_choreographer_pending, 0);
    SDL_SetAtomicInt(&g_saw_terminating, 0);

    ALooper_acquire(looper);
    SDL_LockSpinlock(&g_looper_lock);
    g_looper = looper;
    g_looper_thread_id = SDL_GetCurrentThreadID();
    SDL_UnlockSpinlock(&g_looper_lock);

    Android_SetMainCallbackWakeup(Android_Wake_SDLThread);

    Android_LoadChoreographer(&choreo_api);
    if (choreo_api.getInstance && (choreo_api.postFrameCallback64 || choreo_api.postFrameCallback)) {
        choreographer = choreo_api.getInstance();
    }

    SDL_AddHintCallback(SDL_HINT_MAIN_CALLBACK_RATE, MainCallbackRateHintChanged, NULL);
    hint_registered = true;

    Uint64 next_iteration = 0;
    bool first_iteration = true;

    while (rc == SDL_APP_CONTINUE) {
        AndroidCallbackRateMode mode;
        int waitevent_timeout_ms;
        Uint64 rate_increment_ns;
        bool rate_changed;

        SDL_LockSpinlock(&g_rate_lock);
        mode = g_rate_mode;
        waitevent_timeout_ms = g_waitevent_timeout_ms;
        rate_increment_ns = g_callback_rate_increment_ns;
        rate_changed = g_rate_changed;
        g_rate_changed = false;
        SDL_UnlockSpinlock(&g_rate_lock);

        if (mode == ANDROID_CALLBACK_MODE_WAITEVENT) {
            next_iteration = 0;
            if (!rate_changed && !first_iteration) {
                const int ret = ALooper_pollOnce(waitevent_timeout_ms, NULL, NULL, NULL);
                if (ret == ALOOPER_POLL_ERROR) {
                    SDL_SetError("ALooper_pollOnce failed");
                    rc = SDL_APP_FAILURE;
                    break;
                }
            }
            first_iteration = false;
            rc = SDL_IterateMainCallbacks(true);
            continue;
        }

        if (mode == ANDROID_CALLBACK_MODE_VSYNC && choreographer != NULL) {
            next_iteration = 0;
            if (first_iteration) {
                first_iteration = false;
                rc = SDL_IterateMainCallbacks(true);
                continue;
            }

            if (!Android_PostChoreographerFrame(&choreo_api, choreographer, session_gen)) {
                choreographer = NULL;
                continue;
            }

            if (!SDL_GetAtomicInt(&g_frame_due)) {
                const int ret = ALooper_pollOnce(-1, NULL, NULL, NULL);
                if (ret == ALOOPER_POLL_ERROR) {
                    SDL_SetError("ALooper_pollOnce failed");
                    rc = SDL_APP_FAILURE;
                    break;
                }
            }

            if (SDL_CompareAndSwapAtomicInt(&g_frame_due, 1, 0)) {
                rc = SDL_IterateMainCallbacks(true);
            } else {
                // Woken early by lifecycle event, SDL_PushEvent, or rate hint change.
                SDL_PumpEvents();
                if (SDL_GetAtomicInt(&g_saw_terminating) || SDL_GetMainCallbacksResult() != SDL_APP_CONTINUE) {
                    rc = SDL_IterateMainCallbacks(false);
                }
            }
            continue;
        }

        // Legacy fallback (API < 24 without AChoreographer) or explicit fixed Hz rate.
        first_iteration = false;
        rc = SDL_IterateMainCallbacks(true);
        if (rc != SDL_APP_CONTINUE) {
            break;
        }

        if (rate_increment_ns == 0) {
            next_iteration = 0;
            const int ret = ALooper_pollOnce(0, NULL, NULL, NULL);
            if (ret == ALOOPER_POLL_ERROR) {
                SDL_SetError("ALooper_pollOnce failed");
                rc = SDL_APP_FAILURE;
                break;
            }
        } else {
            const Uint64 now = SDL_GetTicksNS();
            if (next_iteration == 0 || next_iteration <= now) {
                next_iteration = now + rate_increment_ns;
            } else {
                next_iteration += rate_increment_ns;
            }

            for (;;) {
                const Uint64 cur = SDL_GetTicksNS();
                if (cur >= next_iteration) {
                    break;
                }
                const Uint64 remaining_ns = next_iteration - cur;
                const int poll_ms = Android_ComputePollTimeoutMs(remaining_ns);
                if (poll_ms > 0) {
                    const int ret = ALooper_pollOnce(poll_ms, NULL, NULL, NULL);
                    if (ret == ALOOPER_POLL_ERROR) {
                        SDL_SetError("ALooper_pollOnce failed");
                        rc = SDL_APP_FAILURE;
                        break;
                    }
                    SDL_LockSpinlock(&g_rate_lock);
                    const bool changed = g_rate_changed;
                    SDL_UnlockSpinlock(&g_rate_lock);
                    if (changed || SDL_GetAtomicInt(&g_saw_terminating) || SDL_GetMainCallbacksResult() != SDL_APP_CONTINUE) {
                        break;
                    }
                    if (ret == ALOOPER_POLL_WAKE) {
                        SDL_PumpEvents();
                        if (SDL_GetAtomicInt(&g_saw_terminating) || SDL_GetMainCallbacksResult() != SDL_APP_CONTINUE) {
                            break;
                        }
                    }
                } else {
                    SDL_DelayPrecise(remaining_ns);
                    break;
                }
            }
        }
    }

end:
    // Invalidate any in-flight choreographer callbacks before releasing ALooper.
    SDL_AddAtomicInt(&g_session_gen, 1);
    SDL_SetAtomicInt(&g_choreographer_pending, 0);
    SDL_SetAtomicInt(&g_frame_due, 0);

    Android_SetMainCallbackWakeup(NULL);

    if (hint_registered) {
        SDL_RemoveHintCallback(SDL_HINT_MAIN_CALLBACK_RATE, MainCallbackRateHintChanged, NULL);
    }

    ALooper *old_looper = NULL;
    SDL_LockSpinlock(&g_looper_lock);
    old_looper = g_looper;
    g_looper = NULL;
    g_looper_thread_id = 0;
    SDL_UnlockSpinlock(&g_looper_lock);
    if (old_looper) {
        ALooper_release(old_looper);
    }

    Android_UnloadChoreographer(&choreo_api);

    SDL_QuitMainCallbacks(rc);

    return (rc == SDL_APP_FAILURE) ? 1 : 0;
}
