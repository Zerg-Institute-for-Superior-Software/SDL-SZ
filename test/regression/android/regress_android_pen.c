/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Host-compiled regression tests for Android pen proximity/cancel semantics (libsdl-org/SDL#16233). */

#include "SDL_internal.h"

#undef SDL_PLATFORM_LINUX
#define SDL_PLATFORM_ANDROID 1
#define SDL_VIDEO_DRIVER_ANDROID 1

#include "../../../src/video/android/SDL_androidpen.c"

#include "../regression.h"

static void CountPenEvents(int *prox_in, int *prox_out, int *pen_down, int *pen_up)
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_PEN_PROXIMITY_IN:
            if (prox_in) {
                ++(*prox_in);
            }
            break;
        case SDL_EVENT_PEN_PROXIMITY_OUT:
            if (prox_out) {
                ++(*prox_out);
            }
            break;
        case SDL_EVENT_PEN_DOWN:
            if (pen_down) {
                ++(*pen_down);
            }
            break;
        case SDL_EVENT_PEN_UP:
            if (pen_up) {
                ++(*pen_up);
            }
            break;
        default:
            break;
        }
    }
}

static void test_pen_proximity_out_on_lift_and_cancel(void)
{
    SDL_Window *window;
    int prox_in = 0, prox_out = 0, pen_down = 0, pen_up = 0;
    const int ACTION_HOVER_MOVE = 7;

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("android_pen", 320, 240, 0);
    REQUIRE(window != NULL);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    /* Case 1: Hover -> Down -> Up with no subsequent hover must emit PROXIMITY_OUT on pump */
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_HOVER_ENTER, 10.0f, 10.0f, 0.0f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_HOVER_EXIT, 10.0f, 10.0f, 0.0f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_DOWN, 12.0f, 14.0f, 0.75f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_UP, 15.0f, 18.0f, 0.0f);
    SDL_SendPendingPenProximity();

    CountPenEvents(&prox_in, &prox_out, &pen_down, &pen_up);
    CHECK_INT(prox_in, 1);
    CHECK_INT(pen_down, 1);
    CHECK_INT(pen_up, 1);
    CHECK_INT(prox_out, 1);

    /* Case 2: Hover -> Down -> Up followed immediately by hover move cancels deferred PROXIMITY_OUT */
    prox_in = prox_out = pen_down = pen_up = 0;
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_HOVER_ENTER, 20.0f, 20.0f, 0.0f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_DOWN, 22.0f, 24.0f, 0.5f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_UP, 25.0f, 28.0f, 0.0f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_HOVER_MOVE, 26.0f, 29.0f, 0.0f);
    SDL_SendPendingPenProximity();

    CountPenEvents(&prox_in, &prox_out, &pen_down, &pen_up);
    CHECK_INT(prox_in, 1);
    CHECK_INT(pen_down, 1);
    CHECK_INT(pen_up, 1);
    CHECK_INT(prox_out, 0);

    /* Case 3: ACTION_CANCEL while touching must immediately release touch and emit PROXIMITY_OUT */
    prox_in = prox_out = pen_down = pen_up = 0;
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_DOWN, 30.0f, 30.0f, 0.8f);
    Android_OnPen(window, 0, SDL_PEN_DEVICE_TYPE_DIRECT, SDL_PEN_INPUT_DOWN, ACTION_CANCEL, 31.0f, 31.0f, 0.0f);

    CountPenEvents(&prox_in, &prox_out, &pen_down, &pen_up);
    CHECK_INT(pen_down, 1);
    CHECK_INT(pen_up, 1);
    CHECK_INT(prox_out, 1);

    SDL_DestroyWindow(window);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "pen_proximity_out_on_lift_and_cancel", test_pen_proximity_out_on_lift_and_cancel },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
