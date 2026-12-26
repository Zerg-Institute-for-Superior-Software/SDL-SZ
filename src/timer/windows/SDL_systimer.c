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
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_TIMER_WINDOWS

#include "../SDL_timer_c.h"
#include "../../core/windows/SDL_windows.h"

Uint64 SDL_SYS_GetPerformanceCounter(void)
{
    LARGE_INTEGER counter;
    const BOOL rc = QueryPerformanceCounter(&counter);
    SDL_assert(rc != 0); // this should _never_ fail if you're on XP or later.
    return (Uint64)counter.QuadPart;
}

Uint64 SDL_SYS_GetPerformanceFrequency(void)
{
    LARGE_INTEGER frequency;
    const BOOL rc = QueryPerformanceFrequency(&frequency);
    SDL_assert(rc != 0); // this should _never_ fail if you're on XP or later.
    return (Uint64)frequency.QuadPart;
}

static void SDL_CleanupWaitableHandle(void *handle)
{
    CloseHandle(handle);
}

static HANDLE SDL_GetWaitableEvent(void)
{
    static SDL_TLSID TLS_event_handle;
    HANDLE event;

    event = SDL_GetTLS(&TLS_event_handle);
    if (!event) {
        event = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (event) {
            if (!SDL_SetTLS(&TLS_event_handle, event, SDL_CleanupWaitableHandle)) {
                CloseHandle(event);
                return NULL;
            }
        }
    }
    return event;
}

#ifndef CREATE_WAITABLE_TIMER_MANUAL_RESET
#define CREATE_WAITABLE_TIMER_MANUAL_RESET 0x1
#endif
/* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION flag was added in Windows 10 version 1803. */
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#endif

typedef HANDLE (WINAPI *pfnCreateWaitableTimerExW)(LPSECURITY_ATTRIBUTES lpTimerAttributes, LPCWSTR lpTimerName, DWORD dwFlags, DWORD dwDesiredAccess);
static pfnCreateWaitableTimerExW pCreateWaitableTimerExW;

#if WINVER < _WIN32_WINNT_WIN7
typedef struct _REASON_CONTEXT REASON_CONTEXT;
typedef REASON_CONTEXT * PREASON_CONTEXT;
#endif
typedef BOOL (WINAPI *pfnSetWaitableTimerEx)(HANDLE hTimer, const LARGE_INTEGER *lpDueTime, LONG lPeriod, PTIMERAPCROUTINE pfnCompletionRoutine, LPVOID lpArgToCompletionRoutine, PREASON_CONTEXT WakeContext, ULONG TolerableDelay);
static pfnSetWaitableTimerEx pSetWaitableTimerEx;

typedef HANDLE (WINAPI *pfnCreateWaitableTimerW)(LPSECURITY_ATTRIBUTES lpTimerAttributes, BOOL bManualReset, LPCWSTR lpTimerName);
static pfnCreateWaitableTimerW pCreateWaitableTimerW;

typedef BOOL (WINAPI *pfnSetWaitableTimer)(HANDLE hTimer, const LARGE_INTEGER *lpDueTime, LONG lPeriod, PTIMERAPCROUTINE pfnCompletionRoutine, LPVOID lpArgToCompletionRoutine, BOOL fResume);
static pfnSetWaitableTimer pSetWaitableTimer;

static HANDLE SDL_GetWaitableTimer(void)
{
    static SDL_TLSID TLS_timer_handle;
    HANDLE timer;
    static SDL_AtomicInt init_state; // 0 = uninit, 1 = initializing, 2 = ready, -1 = unavailable
    static SDL_AtomicInt high_res_supported; // 0 = unknown, 1 = yes, -1 = no

    int state = SDL_GetAtomicInt(&init_state);
    if (state != 2) {
        if (state == -1) {
            return NULL;
        }
        if (SDL_CompareAndSwapAtomicInt(&init_state, 0, 1)) {
            bool ok = false;
            HMODULE module = GetModuleHandle(TEXT("kernel32.dll"));
            if (module) {
                pCreateWaitableTimerExW = (pfnCreateWaitableTimerExW)GetProcAddress(module, "CreateWaitableTimerExW"); // Windows 7 and up
                if (!pCreateWaitableTimerExW) {
                    pCreateWaitableTimerW = (pfnCreateWaitableTimerW)GetProcAddress(module, "CreateWaitableTimerW");
                }
                pSetWaitableTimerEx = (pfnSetWaitableTimerEx)GetProcAddress(module, "SetWaitableTimerEx"); // Windows Vista and up
                if (!pSetWaitableTimerEx) {
                    pSetWaitableTimer = (pfnSetWaitableTimer)GetProcAddress(module, "SetWaitableTimer");
                }
                ok = (pCreateWaitableTimerExW || pCreateWaitableTimerW) &&
                     (pSetWaitableTimerEx || pSetWaitableTimer);
            }
            SDL_SetAtomicInt(&init_state, ok ? 2 : -1);
            if (!ok) {
                return NULL;
            }
        } else {
            while ((state = SDL_GetAtomicInt(&init_state)) == 1) {
                SwitchToThread();
            }
            if (state != 2) {
                return NULL;
            }
        }
    }

    timer = SDL_GetTLS(&TLS_timer_handle);
    if (!timer) {
        if (pCreateWaitableTimerExW) {
            if (SDL_GetAtomicInt(&high_res_supported) != -1) {
                timer = pCreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                if (timer) {
                    SDL_SetAtomicInt(&high_res_supported, 1);
                } else {
                    SDL_SetAtomicInt(&high_res_supported, -1);
                }
            }
            if (!timer) {
                timer = pCreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_MANUAL_RESET, TIMER_ALL_ACCESS);
            }
        } else {
            timer = pCreateWaitableTimerW(NULL, TRUE, NULL);
        }
        if (timer) {
            if (!SDL_SetTLS(&TLS_timer_handle, timer, SDL_CleanupWaitableHandle)) {
                CloseHandle(timer);
                return NULL;
            }
        }
    }
    return timer;
}

void SDL_SYS_DelayNS(Uint64 ns)
{
    HANDLE timer = SDL_GetWaitableTimer();
    if (timer) {
        LARGE_INTEGER due_time;
        due_time.QuadPart = -(LONGLONG)(ns / 100);
        if ((pSetWaitableTimerEx && pSetWaitableTimerEx(timer, &due_time, 0, NULL, NULL, NULL, 0)) ||
            (pSetWaitableTimer && pSetWaitableTimer(timer, &due_time, 0, NULL, NULL, 0))) {
            WaitForSingleObject(timer, INFINITE);
            return;
        }
    }

    // These waits only take whole milliseconds, and can also end a bit early. Spin for the rest,
    // because SDL_DelayPrecise() needs short delays that aren't rounded up.
    HANDLE event = SDL_GetWaitableEvent();
    const Uint64 start = SDL_GetTicksNS_Raw();
    Uint64 elapsed = 0;
    do {
        const DWORD delay = (DWORD)SDL_min(SDL_NS_TO_MS(ns - elapsed), INFINITE - 1);
        if (event) {
            WaitForSingleObjectEx(event, delay, FALSE);
        } else {
            Sleep(delay);
        }
        elapsed = SDL_GetTicksNS_Raw() - start;
    } while (elapsed < ns);
}

#endif // SDL_TIMER_WINDOWS
