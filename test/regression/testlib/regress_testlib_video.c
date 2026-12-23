/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Checks that tests in testautomation_video.c notice wrong results of the functions that they are about.
 * The functions are fakes, because the dummy video driver has no fullscreen modes and can't maximize windows.
 */

#include "SDL_internal.h"

#include <SDL3/SDL_test.h>

static enum
{
    DEFECT_NONE,
    DEFECT_MODE_WIDTH,
    DEFECT_MODE_HEIGHT,
    DEFECT_APPLY_X,         /* A request made while the window is maximized is applied when it's restored */
    DEFECT_APPLY_Y,
    DEFECT_APPLY_WIDTH,
    DEFECT_APPLY_HEIGHT,
    DEFECT_KEEP_POSITION,   /* After such a request, the window keeps the maximized geometry when it's restored */
    DEFECT_KEEP_SIZE
} defect;

/* A display with one fullscreen mode */

static SDL_DisplayMode **SDLCALL FakeGetFullscreenDisplayModes(SDL_DisplayID displayID, int *count)
{
    SDL_DisplayMode **modes = (SDL_DisplayMode **)SDL_calloc(1, 2 * sizeof(*modes) + sizeof(**modes));
    if (modes) {
        modes[0] = (SDL_DisplayMode *)(modes + 2);
        modes[0]->displayID = displayID;
        modes[0]->format = SDL_PIXELFORMAT_XRGB8888;
        modes[0]->w = 640;
        modes[0]->h = 480;
        modes[0]->pixel_density = 1.0f;
        modes[0]->refresh_rate = 60.0f;
        *count = 1;
    }
    return modes;
}

static bool SDLCALL FakeGetClosestFullscreenDisplayMode(SDL_DisplayID displayID, int w, int h, float refresh_rate, bool include_high_density_modes, SDL_DisplayMode *closest)
{
    int count;
    SDL_DisplayMode **modes = FakeGetFullscreenDisplayModes(displayID, &count);
    if (!modes) {
        return false;
    }
    *closest = *modes[0];
    SDL_free(modes);
    if (defect == DEFECT_MODE_WIDTH) {
        closest->w /= 2;
    } else if (defect == DEFECT_MODE_HEIGHT) {
        closest->h /= 2;
    }
    return true;
}

/* A window manager that does everything at once. It has one window. */

static const SDL_Rect desktop_rect = { 0, 0, 1920, 1080 };
static SDL_Rect floating_rect = { 100, 90, 640, 480 };
static SDL_Rect requested_rect;
static bool position_requested, size_requested;
static bool maximized, minimized, fullscreen;

static bool SDLCALL FakeMaximizeWindow(SDL_Window *window)
{
    maximized = true;
    position_requested = size_requested = false;
    return true;
}

static bool SDLCALL FakeMinimizeWindow(SDL_Window *window)
{
    minimized = true;
    return true;
}

static bool SDLCALL FakeRestoreWindow(SDL_Window *window)
{
    if (maximized && position_requested) {
        if (defect == DEFECT_APPLY_X) {
            floating_rect.x = requested_rect.x;
        } else if (defect == DEFECT_APPLY_Y) {
            floating_rect.y = requested_rect.y;
        } else if (defect == DEFECT_KEEP_POSITION) {
            floating_rect.x = desktop_rect.x;
            floating_rect.y = desktop_rect.y;
        }
    }
    if (maximized && size_requested) {
        if (defect == DEFECT_APPLY_WIDTH) {
            floating_rect.w = requested_rect.w;
        } else if (defect == DEFECT_APPLY_HEIGHT) {
            floating_rect.h = requested_rect.h;
        } else if (defect == DEFECT_KEEP_SIZE) {
            floating_rect.w = desktop_rect.w;
            floating_rect.h = desktop_rect.h;
        }
    }
    maximized = false;
    return true;
}

static bool SDLCALL FakeSetWindowFullscreen(SDL_Window *window, bool enable)
{
    fullscreen = enable;
    return true;
}

static bool SDLCALL FakeSyncWindow(SDL_Window *window)
{
    return true;
}

static bool SDLCALL FakeSetWindowPosition(SDL_Window *window, int x, int y)
{
    SDL_Rect *rect = maximized ? &requested_rect : &floating_rect;
    rect->x = x;
    rect->y = y;
    position_requested = maximized;
    return true;
}

static bool SDLCALL FakeSetWindowSize(SDL_Window *window, int w, int h)
{
    SDL_Rect *rect = maximized ? &requested_rect : &floating_rect;
    rect->w = w;
    rect->h = h;
    size_requested = maximized;
    return true;
}

static bool SDLCALL FakeGetWindowPosition(SDL_Window *window, int *x, int *y)
{
    const SDL_Rect *rect = (maximized || fullscreen) ? &desktop_rect : &floating_rect;
    *x = rect->x;
    *y = rect->y;
    return true;
}

static bool SDLCALL FakeGetWindowSize(SDL_Window *window, int *w, int *h)
{
    const SDL_Rect *rect = (maximized || fullscreen) ? &desktop_rect : &floating_rect;
    *w = rect->w;
    *h = rect->h;
    return true;
}

static SDL_WindowFlags SDLCALL FakeGetWindowFlags(SDL_Window *window)
{
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    if (fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN;
    } else if (maximized) {
        flags |= SDL_WINDOW_MAXIMIZED;
    }
    if (minimized) {
        flags |= SDL_WINDOW_MINIMIZED;
    }
    return flags;
}

static bool SDLCALL FakeGetDisplayBounds(SDL_DisplayID displayID, SDL_Rect *rect)
{
    *rect = desktop_rect;
    return true;
}

#undef SDL_GetFullscreenDisplayModes
#undef SDL_GetClosestFullscreenDisplayMode
#undef SDL_MaximizeWindow
#undef SDL_MinimizeWindow
#undef SDL_RestoreWindow
#undef SDL_SetWindowFullscreen
#undef SDL_SyncWindow
#undef SDL_SetWindowPosition
#undef SDL_SetWindowSize
#undef SDL_GetWindowPosition
#undef SDL_GetWindowSize
#undef SDL_GetWindowFlags
#undef SDL_GetDisplayBounds
#undef SDL_GetDisplayUsableBounds
#define SDL_GetFullscreenDisplayModes       FakeGetFullscreenDisplayModes
#define SDL_GetClosestFullscreenDisplayMode FakeGetClosestFullscreenDisplayMode
#define SDL_MaximizeWindow                  FakeMaximizeWindow
#define SDL_MinimizeWindow                  FakeMinimizeWindow
#define SDL_RestoreWindow                   FakeRestoreWindow
#define SDL_SetWindowFullscreen             FakeSetWindowFullscreen
#define SDL_SyncWindow                      FakeSyncWindow
#define SDL_SetWindowPosition               FakeSetWindowPosition
#define SDL_SetWindowSize                   FakeSetWindowSize
#define SDL_GetWindowPosition               FakeGetWindowPosition
#define SDL_GetWindowSize                   FakeGetWindowSize
#define SDL_GetWindowFlags                  FakeGetWindowFlags
#define SDL_GetDisplayBounds                FakeGetDisplayBounds
#define SDL_GetDisplayUsableBounds          FakeGetDisplayBounds

#include "../../testautomation_video.c"

#include "regression.h"

/* Runs a test and returns its result */
static int RunTest(SDLTest_TestCaseFp test)
{
    int completed;

    SDLTest_FuzzerInit(1);
    SDLTest_ResetAssertSummary();
    completed = test(NULL);
    CHECK_INT(completed, TEST_COMPLETED);
    return SDLTest_AssertSummaryToTestResult();
}

static void closest_display_mode(void)
{
    defect = DEFECT_NONE;
    CHECK_INT(RunTest(video_getClosestDisplayModeCurrentResolution), TEST_RESULT_PASSED);
    defect = DEFECT_MODE_WIDTH;
    CHECK_INT(RunTest(video_getClosestDisplayModeCurrentResolution), TEST_RESULT_FAILED);
    defect = DEFECT_MODE_HEIGHT;
    CHECK_INT(RunTest(video_getClosestDisplayModeCurrentResolution), TEST_RESULT_FAILED);
}

static void change_window_while_maximized(void)
{
    int i;

    defect = DEFECT_NONE;
    CHECK_INT(RunTest(video_getSetWindowState), TEST_RESULT_PASSED);
    for (i = DEFECT_APPLY_X; i <= DEFECT_KEEP_SIZE; ++i) {
        printf("defect %d\n", i);
        defect = i;
        minimized = false;
        CHECK_INT(RunTest(video_getSetWindowState), TEST_RESULT_FAILED);
    }
}

static const RegressionCase cases[] = {
    { "closest_display_mode", closest_display_mode },
    { "change_window_while_maximized", change_window_while_maximized },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    int result;

    /* The failures are expected */
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SKIP(SDL_GetError());
    }
    result = RunRegressionCases(argc, argv, cases);
    SDL_Quit();
    return result;
}
