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
 * The functions are fakes, because the dummy video driver has no fullscreen modes.
 */

#include "SDL_internal.h"

#include <SDL3/SDL_test.h>

static enum
{
    DEFECT_NONE,
    DEFECT_MODE_WIDTH,
    DEFECT_MODE_HEIGHT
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

#undef SDL_GetFullscreenDisplayModes
#undef SDL_GetClosestFullscreenDisplayMode
#define SDL_GetFullscreenDisplayModes       FakeGetFullscreenDisplayModes
#define SDL_GetClosestFullscreenDisplayMode FakeGetClosestFullscreenDisplayMode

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

static const RegressionCase cases[] = {
    { "closest_display_mode", closest_display_mode },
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
