/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Runs the code of the "windows" video driver that waits for events, with a hidden window and a
   MsgWaitForMultipleObjects() that never waits and only remembers for how long it should have. */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"

static DWORD WINAPI FakeMsgWaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL wait_all, DWORD timeout, DWORD wake_mask);
#define MsgWaitForMultipleObjects FakeMsgWaitForMultipleObjects
#include "video/windows/SDL_windowsevents.c"

#include "regression.h"

static int num_waits;
static DWORD last_timeout;

static DWORD WINAPI FakeMsgWaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL wait_all, DWORD timeout, DWORD wake_mask)
{
    (void)count;
    (void)handles;
    (void)wait_all;
    (void)wake_mask;
    ++num_waits;
    last_timeout = timeout;
    return WAIT_TIMEOUT;
}

static void timeout_not_shortened(void)
{
    static const struct
    {
        Sint64 timeoutNS;
        DWORD expected;
    } tests[] = {
        { 0, 0 },
        { 1, 1 },
        { 400000, 1 },
        { 999999, 1 },
        { 1000000, 1 },
        { 1000001, 2 },
        { 19999000, 20 },
        { 20000000, 20 },
        { SDL_SINT64_C(2147483647000000), 2147483647 }, /* the longest one for SDL_WaitEventTimeout() */
        { -1, INFINITE }
    };
    SDL_Window *window;
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        num_waits = 0;
        CHECK_INT(WIN_WaitEventTimeout(NULL, tests[i].timeoutNS), 0);
        CHECK_INT(num_waits, 1);
        if (last_timeout != tests[i].expected) {
            printf("Timeout of %lld ns\n", (long long)tests[i].timeoutNS);
        }
        CHECK_INT(last_timeout, tests[i].expected);
    }

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "windows", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP("No video device");
    }
    window = SDL_CreateWindow("win_events_wait", 320, 240, SDL_WINDOW_HIDDEN);
    REQUIRE(window != NULL);

    /* A part of the millisecond is over when SDL starts to wait. It doesn't wait if there is an event
       after all, or if this was the whole millisecond. */
    num_waits = 0;
    for (i = 0; i < 1000 && num_waits == 0; ++i) {
        SDL_WaitEventTimeout(NULL, 1);
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }
    CHECK_INT(num_waits, 1);
    CHECK_INT(last_timeout, 1);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "timeout_not_shortened", timeout_not_shortened },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
