/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* SDL_DelayNS() on Windows, with a fake kernel32.dll in which waiting takes no time */

#include "SDL_internal.h"

#ifdef SDL_PLATFORM_WINDOWS

#include "core/windows/SDL_windows.h"

#undef CreateEvent
#undef GetModuleHandle

#else

#undef SDL_TIMER_UNIX
#define SDL_TIMER_WINDOWS 1

/* The parts of windows.h that SDL_systimer.c needs */

#define SDL_windows_h_
#define _WIN32_WINNT_WIN7 0x0601
#define WINVER            0x0501
#define WINAPI
#define TRUE              1
#define FALSE             0
#define INFINITE          0xFFFFFFFF
#define TIMER_ALL_ACCESS  0x1F0003
#define TEXT(string)      string

typedef int BOOL;
typedef Uint32 DWORD;
typedef Sint32 LONG;
typedef Uint32 ULONG;
typedef Sint64 LONGLONG;
typedef void *HANDLE;
typedef void *HMODULE;
typedef void *LPVOID;
typedef void *LPSECURITY_ATTRIBUTES;
typedef void *PTIMERAPCROUTINE;
struct _REASON_CONTEXT;
typedef const char *LPCWSTR;
typedef SDL_FunctionPointer FARPROC;
typedef union { LONGLONG QuadPart; } LARGE_INTEGER;

#endif

#define QueryPerformanceCounter   FakeQueryPerformanceCounter
#define QueryPerformanceFrequency FakeQueryPerformanceFrequency
#define Sleep                     FakeSleep
#define SwitchToThread            FakeSwitchToThread
#define WaitForSingleObject       FakeWaitForSingleObject
#define WaitForSingleObjectEx     FakeWaitForSingleObjectEx
#define CreateEvent               FakeCreateEvent
#define CloseHandle               FakeCloseHandle
#define GetModuleHandle           FakeGetModuleHandle
#define GetProcAddress            FakeGetProcAddress

/* Time is measured in 100 ns, like in the real functions */
#define UNITS_PER_MS 10000
#define FOREVER      SDL_MAX_UINT64

static LONGLONG system_time = 134000000000000000;  /* since 1601 */
static Uint64 waited;
static Uint64 clock_time;
static Uint64 wait_ends_early;
static Uint64 timer_remaining;
static int timer_object;
static int event_object;
static bool fail_create_timer;
static bool fail_set_timer;
static bool fail_create_event;

/* Every call takes some time */
static BOOL QueryPerformanceCounter(LARGE_INTEGER *counter)
{
    counter->QuadPart = (LONGLONG)++clock_time;
    return TRUE;
}

static BOOL QueryPerformanceFrequency(LARGE_INTEGER *frequency)
{
    frequency->QuadPart = 10000000;
    return TRUE;
}

static BOOL SwitchToThread(void)
{
    return TRUE;
}

static void Wait(Uint64 time)
{
    waited = (time > FOREVER - waited) ? FOREVER : (waited + time);
    clock_time += time;
}

/* The system only looks at the timeouts now and then, and a part of the current interval is over already */
static void Sleep(DWORD ms)
{
    const Uint64 time = (Uint64)ms * UNITS_PER_MS;
    Wait((ms == INFINITE) ? FOREVER : (time - SDL_min(time, wait_ends_early)));
}

static DWORD WaitForSingleObject(HANDLE handle, DWORD ms)
{
    if (handle == &timer_object && ms == INFINITE) {
        Wait(timer_remaining);
    } else {
        Sleep(ms);
    }
    return 0;
}

static DWORD WaitForSingleObjectEx(HANDLE handle, DWORD ms, BOOL alertable)
{
    return WaitForSingleObject(handle, ms);
}

static HANDLE CreateEvent(LPSECURITY_ATTRIBUTES attributes, BOOL manual_reset, BOOL initial_state, LPCWSTR name)
{
    return fail_create_event ? NULL : &event_object;
}

static BOOL CloseHandle(HANDLE handle)
{
    return TRUE;
}

static HANDLE WINAPI FakeCreateWaitableTimerExW(LPSECURITY_ATTRIBUTES attributes, LPCWSTR name, DWORD flags, DWORD access)
{
    return fail_create_timer ? NULL : &timer_object;
}

/* The due time is relative if it's negative, otherwise it's a point in time */
static BOOL WINAPI FakeSetWaitableTimerEx(HANDLE timer, const LARGE_INTEGER *due_time, LONG period, PTIMERAPCROUTINE routine, LPVOID arg, struct _REASON_CONTEXT *context, ULONG tolerable_delay)
{
    if (fail_set_timer) {
        return FALSE;
    }

    if (due_time->QuadPart < 0) {
        timer_remaining = (Uint64)-due_time->QuadPart;
    } else if (due_time->QuadPart > system_time) {
        timer_remaining = (Uint64)(due_time->QuadPart - system_time);
    } else {
        timer_remaining = 0;
    }
    return TRUE;
}

static HMODULE GetModuleHandle(LPCWSTR name)
{
    return (HMODULE)&system_time;
}

static FARPROC GetProcAddress(HMODULE module, const char *name)
{
    if (SDL_strcmp(name, "CreateWaitableTimerExW") == 0) {
        return (FARPROC)FakeCreateWaitableTimerExW;
    } else if (SDL_strcmp(name, "SetWaitableTimerEx") == 0) {
        return (FARPROC)FakeSetWaitableTimerEx;
    }
    return NULL;
}

#include "../../../src/timer/windows/SDL_systimer.c"

#include "../regression.h"

static void delays(void)
{
    static const Uint64 times[] = {
        0, 100, SDL_NS_PER_MS, SDL_NS_PER_SECOND, SDL_MAX_SINT64, (Uint64)SDL_MAX_SINT64 + 1, SDL_MAX_UINT64
    };
    int i;

    for (i = 0; i < SDL_arraysize(times); ++i) {
        waited = 0;
        SDL_DelayNS(times[i]);
        CHECK_INT(waited, times[i] / 100);
    }
    SDL_Quit();
}

static void timer_cannot_be_set(void)
{
    SDL_DelayNS(5 * SDL_NS_PER_MS);
    CHECK_INT(waited, 5 * UNITS_PER_MS);

    waited = 0;
    fail_set_timer = true;
    SDL_DelayNS(5 * SDL_NS_PER_MS);
    CHECK_INT(waited, 5 * UNITS_PER_MS);
    SDL_Quit();
}

static void CheckDelay(void (SDLCALL *delay)(Uint64 ns), Uint64 ns, Uint64 tolerance)
{
    const Uint64 start = SDL_GetTicksNS();
    Uint64 elapsed;

    waited = 0;
    delay(ns);
    elapsed = SDL_GetTicksNS() - start;
    printf("%s(%llu) took %llu ns\n", (delay == SDL_DelayNS) ? "SDL_DelayNS" : "SDL_DelayPrecise", (unsigned long long)ns, (unsigned long long)elapsed);
    CHECK(waited != FOREVER);
    CHECK(elapsed >= ns);
    CHECK(elapsed <= ns + tolerance);
}

/* Before Windows 10, version 1803, there are no timers of the kind that SDL wants */
static void delays_without_timer(void)
{
    static const Uint64 times[] = {
        1, SDL_US_TO_NS(100), SDL_US_TO_NS(500), SDL_NS_PER_MS - 1, SDL_NS_PER_MS, SDL_NS_PER_MS + 1, SDL_US_TO_NS(16700), SDL_NS_PER_SECOND
    };
    const Uint64 longest = SDL_MS_TO_NS((Uint64)INFINITE);
    int i, j;

    fail_create_timer = true;
    wait_ends_early = 4 * UNITS_PER_MS / 10;
    for (i = 0; i < 2; ++i) {
        fail_create_event = (i == 0);  /* it's only created once */
        for (j = 0; j < SDL_arraysize(times); ++j) {
            CheckDelay(SDL_DelayNS, times[j], 2 * SDL_NS_PER_MS);
            CheckDelay(SDL_DelayPrecise, times[j], SDL_US_TO_NS(10));
        }
        CheckDelay(SDL_DelayNS, longest - SDL_NS_PER_MS, 2 * SDL_NS_PER_MS);
        CheckDelay(SDL_DelayNS, longest, 2 * SDL_NS_PER_MS);
        CheckDelay(SDL_DelayNS, longest + SDL_US_TO_NS(2500), 2 * SDL_NS_PER_MS);
    }
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "delays", delays },
    { "timer_cannot_be_set", timer_cannot_be_set },
    { "delays_without_timer", delays_without_timer },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
