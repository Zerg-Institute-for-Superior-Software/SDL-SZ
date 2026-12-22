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
#define CreateEvent       CreateEventW
#define GetModuleHandle   GetModuleHandleW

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
typedef const char *LPCWSTR;
typedef SDL_FunctionPointer FARPROC;
typedef union { LONGLONG QuadPart; } LARGE_INTEGER;

/* Time is measured in 100 ns, like in the real functions */
#define UNITS_PER_MS 10000
#define FOREVER      SDL_MAX_UINT64

static LONGLONG system_time = 134000000000000000;  /* since 1601 */
static Uint64 waited;
static Uint64 timer_remaining;
static int timer_object;
static int event_object;
static bool fail_set_timer;

static BOOL QueryPerformanceCounter(LARGE_INTEGER *counter)
{
    static LONGLONG calls = 0;
    counter->QuadPart = ++calls;
    return TRUE;
}

static BOOL QueryPerformanceFrequency(LARGE_INTEGER *frequency)
{
    frequency->QuadPart = 10000000;
    return TRUE;
}

static void Wait(Uint64 time)
{
    waited = (time > FOREVER - waited) ? FOREVER : (waited + time);
}

static void Sleep(DWORD ms)
{
    Wait((ms == INFINITE) ? FOREVER : ((Uint64)ms * UNITS_PER_MS));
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

static HANDLE CreateEventW(LPSECURITY_ATTRIBUTES attributes, BOOL manual_reset, BOOL initial_state, LPCWSTR name)
{
    return &event_object;
}

static BOOL CloseHandle(HANDLE handle)
{
    return TRUE;
}

static HANDLE CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES attributes, LPCWSTR name, DWORD flags, DWORD access)
{
    return &timer_object;
}

/* The due time is relative if it's negative, otherwise it's a point in time */
static BOOL SetWaitableTimerEx(HANDLE timer, const LARGE_INTEGER *due_time, LONG period, PTIMERAPCROUTINE routine, LPVOID arg, void *context, ULONG tolerable_delay)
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

static HMODULE GetModuleHandleW(LPCWSTR name)
{
    return &system_time;
}

static FARPROC GetProcAddress(HMODULE module, const char *name)
{
    if (SDL_strcmp(name, "CreateWaitableTimerExW") == 0) {
        return (FARPROC)CreateWaitableTimerExW;
    } else if (SDL_strcmp(name, "SetWaitableTimerEx") == 0) {
        return (FARPROC)SetWaitableTimerEx;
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

static const RegressionCase cases[] = {
    { "delays", delays },
    { "timer_cannot_be_set", timer_cannot_be_set },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
